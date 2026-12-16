"""G3.6 native unpitched candidate bridge; generated audio, not player certification."""
import argparse
import json
import math
import random
import struct
import subprocess
import tempfile
import wave
from pathlib import Path
from di_benchmark import require
from di_resolution_stress import dense_analyse


def make_fixture(path, rate, mode, channels=1):
    count = round(rate * .80)
    rng = random.Random(636)
    data = bytearray()
    filt, phase, held, last = 0., 0., 0., -1
    alpha = 1 - math.exp(-2 * math.pi * 1700 / rate)
    for i in range(count):
        t = i / rate
        d = t - .40
        k = int(t * 12000)
        if k != last:
            held, last = rng.uniform(-1, 1), k
        filt += alpha * (held - filt)
        env = (min(1., d / .0015) * math.exp(-d / .013) *
               min(1., (.065 - d) / .004)) if 0 <= d < .065 else 0.
        phase += 2 * math.pi * 110 / rate
        v = .00035 * held
        if mode == "ghost_like":
            v += .38 * .16 * filt * env
            if .05 <= t < .22:
                v += .34 * min(1., (t - .05) / .004, (.22 - t) / .004) * math.sin(phase)
        elif mode == "dead_like":
            v += .38 * filt * env
        elif mode == "percussive_candidate":
            v += .38 * held * env
        elif mode == "pitched":
            v += .35 * (math.sin(phase) + .25 * math.sin(2 * phase)) * env
        elif mode == "click" and 0 <= d < .001:
            v += .38 * held
        elif mode == "noise":
            v += .06 * held
        elif mode == "rub" and -.05 <= d < .09:
            v += .38 * filt * max(0., 1 - abs(d - .02) / .07)
        value = struct.pack("<h", round(max(-.98, min(.98, v)) * 32767))
        data.extend(value * channels)
    with wave.open(str(path), "wb") as stream:
        stream.setparams((channels, 2, rate, 0, "NONE", "not compressed"))
        stream.writeframes(data)


def inspect(exe, path, rate, mode, channels=1):
    baseline = dense_analyse(exe, path, 8)
    proc = subprocess.run([str(exe), "--analyse-di", str(path.resolve()), "densearticulation"],
                          capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(proc.returncode == 0, "native unpitched export failed: " + path.name + " " + proc.stderr)
    report = json.loads(proc.stdout)
    for key in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
                "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks",
                "timeline_midi_bridge_notes", "timeline_song_editor_verified"):
        require(baseline[key] == report[key], "G3.6 modified note recognition: " + key)
    status = report["unpitched_evidence_status"]
    candidates = report["unpitched_evidence"]
    scanned = report["unpitched_evidence_scanned_gaps"]
    unavailable = report["unpitched_evidence_unavailable_gaps"]
    require(report["sample_rate"] == rate and report["unpitched_evidence_truncated"] is False and
            type(scanned) is int and type(unavailable) is int and 0 <= unavailable <= scanned,
            "invalid scan accounting")
    if channels != 1 or rate < 44100:
        want = "unsupported_channels" if channels != 1 else "unsupported_rate"
        require(status == want and candidates == [] and scanned == unavailable == 0,
                "unsupported source must abstain")
        return
    require(status == "mono_offline", "source scan not completed")
    entries = report["articulation_evidence"]
    last_end = 0
    for c in candidates:
        a, b = c["previous_origin"], c["next_origin"]
        require(type(a) is int and type(b) is int and 0 <= a <= len(entries) and 0 <= b <= len(entries),
                "invalid gap identities")
        if a and b:
            require(b == a + 1, "nonadjacent source references")
        else:
            require((a == 0 and b == 1) or (b == 0 and a == len(entries)), "invalid edge gap")
        start, peak, end = (c[key] for key in ("start_tick", "peak_tick", "end_tick"))
        require(all(type(x) is int and x % 256 == 0 for x in (start, peak, end)) and
                last_end <= start < peak < end <= report["timeline_duration_ticks"],
                "invalid event geometry")
        require((not a or entries[a-1]["end_tick"] <= start) and
                (not b or end <= entries[b-1]["start_tick"]) and
                not any(n["start_tick"] < end and start < n["end_tick"] for n in entries),
                "candidate overlaps immutable note")
        last_end = end
        require("pitch" not in c and c["kind"] in ("ghost_like", "dead_like", "percussive_candidate"),
                "unpitched event must not invent a pitch")
        for key in ("peak_rms", "noise_rms", "roughness", "periodicity", "decay_ratio", "reference_rms"):
            v = c[key]
            require(type(v) in (float, int) and math.isfinite(v) and v >= 0, "invalid " + key)
        require(.012 <= (end-start)/(rate*256) <= .105 and c["peak_rms"] >= .005 and
                .12 <= c["roughness"] <= 3.9 and c["periodicity"] <= .76 and c["decay_ratio"] <= .65,
                "invalid detector evidence")
        if c["kind"] == "ghost_like":
            require(c["reference_rms"] >= .012 and c["peak_rms"] <= .5*c["reference_rms"],
                    "ghost-like candidate lacks relative level context")
    if mode in ("ghost_like", "dead_like", "percussive_candidate"):
        require(scanned > unavailable and len(candidates) == 1 and candidates[0]["kind"] == mode and
                abs(candidates[0]["peak_tick"] / (rate * 256) - .40) <= .026,
                "missing or extra unpitched candidate: " + str(candidates) +
                " notes=" + str(report["timing_experiment_notes"]))
    else:
        require(not candidates, "false unpitched candidate: " + mode + " " + str(candidates))
    print(f"G3.6 NATIVE_UNPITCHED_PASS {rate} {mode}: {len(candidates)} candidates")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        for rate in (44100, 48000, 96000, 192000):
            for mode in ("ghost_like", "dead_like", "percussive_candidate", "pitched", "click", "noise", "rub"):
                path = folder / f"{rate}-{mode}.wav"
                make_fixture(path, rate, mode)
                inspect(exe, path, rate, mode)
        for rate, channels in ((48000, 2), (32000, 1)):
            path = folder / f"unsupported-{rate}-{channels}.wav"
            make_fixture(path, rate, "percussive_candidate", channels)
            inspect(exe, path, rate, "percussive_candidate", channels)
    print("G3.6 NATIVE UNPITCHED BRIDGE PASS; GENERATED AUDIO ONLY")


if __name__ == "__main__":
    main()
