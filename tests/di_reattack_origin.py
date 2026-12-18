"""G3.5 native same-pitch excitation evidence; generated audio only."""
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


def make_fixture(path, rate, mode, channels=1, base_pitch=40):
    count = round(rate * .85)
    pre = round(rate * .12)
    phase = 0.
    rng = random.Random(535)
    data = bytearray(pre * 2 * channels)
    for i in range(count):
        t = i / rate
        d = t - .40
        pitch = base_pitch + (4 if mode == "different_pitch" and d >= 0 else 0)
        if mode == "vibrato":
            pitch += .35 * math.sin(2 * math.pi * 5 * t)
        phase += 2 * math.pi * 440 * 2 ** ((pitch - 69) / 12) / rate
        gain = .20 * (1. - .15 * t / .85)
        if mode in ("repeat", "different_pitch") and d >= 0:
            gain *= 1. + 1.75 * math.exp(-d / .065)
        if mode == "swell":
            gain *= 1. + 1.8 * max(0., min(1., (d + .07) / .14))
        value = gain * (math.sin(phase) + .28 * math.sin(2 * phase))
        if mode in ("repeat", "different_pitch") and 0 <= d < .014:
            value += .14 * math.exp(-d / .004) * rng.uniform(-1, 1)
        if mode == "click" and 0 <= d < .002:
            value += .22 * rng.uniform(-1, 1)
        fade = min(1., (i + 1) / (rate * .004), (count - i) / (rate * .006))
        sample = struct.pack("<h", round(max(-.98, min(.98, fade * value)) * 32767))
        data.extend(sample * channels)
    data.extend(bytearray(pre * 2 * channels))
    with wave.open(str(path), "wb") as stream:
        stream.setparams((channels, 2, rate, 0, "NONE", "not compressed"))
        stream.writeframes(data)


def inspect(exe, path, rate, mode, channels=1):
    baseline = dense_analyse(exe, path, 8)
    proc = subprocess.run([str(exe), "--analyse-di", str(path.resolve()), "densearticulation"],
                          capture_output=True, text=True, encoding="utf-8", timeout=120)
    require(proc.returncode == 0, "native reattack export failed: " + path.name + " " + proc.stderr)
    report = json.loads(proc.stdout)
    for key in ("analysis_mode", "sample_rate", "duration_ms", "notes", "timeline_notes",
                "short_recovery_notes", "timing_experiment_notes", "timeline_duration_ticks"):
        require(baseline[key] == report[key], "G3.5 changed note recognition: " + key)
    require(report["sample_rate"] == rate, "wrong sample rate")
    status = report["reattack_evidence_status"]
    candidates = report["reattack_evidence"]
    scanned = report["reattack_evidence_scanned_regions"]
    unavailable = report["reattack_evidence_unavailable_regions"]
    require(report["reattack_evidence_truncated"] is False and
            type(scanned) is int and type(unavailable) is int and 0 <= unavailable <= scanned,
            "invalid scan accounting")
    if channels != 1 or rate < 44100:
        expected_status = "unsupported_channels" if channels != 1 else "unsupported_rate"
        require(status == expected_status and candidates == [] and scanned == unavailable == 0,
                "unsupported input must abstain")
        return
    require(status == "mono_offline", "source scan not completed")
    entries = report["articulation_evidence"]
    seen = set()
    for c in candidates:
        a, b = c["first_origin"], c["last_origin"]
        require(type(a) is int and type(b) is int and 1 <= a <= b <= len(entries) and b-a <= 1,
                "invalid original identities")
        require(c["scope"] == ("interior" if a == b else "boundary") and
                c["kind"] == "renewed_attack", "invalid candidate type")
        first, last = entries[a-1], entries[b-1]
        require(not first["ambiguous"] and not last["ambiguous"] and
                c["pitch"] == first["pitch"] == last["pitch"] and 23 <= c["pitch"] <= 71,
                "candidate source mismatch")
        start, event, end = (c[key] for key in ("start_tick", "event_tick", "end_tick"))
        require(all(type(x) is int and x % 256 == 0 for x in (start, event, end)) and
                first["start_tick"] <= start < event < end <= last["end_tick"],
                "candidate outside original PCM span")
        require((a, b, event) not in seen, "duplicate candidate")
        seen.add((a, b, event))
        for key in ("energy_ratio", "period_contrast", "roughness_ratio", "pre_residual", "post_residual"):
            val = c[key]
            require(type(val) in (float, int) and math.isfinite(val) and val >= 0, "invalid " + key)
        require(c["energy_ratio"] >= 1.38 and c["pre_residual"] <= .16 and
                c["post_residual"] <= .16, "invalid periodic evidence")
    if mode == "repeat":
        require(scanned > unavailable and len(candidates) == 1 and candidates[0]["pitch"] == 40 and
                abs(candidates[0]["event_tick"] / (rate * 256) - .52) <= .035,
                "missing or extra renewed attack: " + str(candidates) +
                " notes=" + str(report["timing_experiment_notes"]))
    else:
        require(not candidates, "false renewed attack in " + mode + ": " + str(candidates))
    print(f"G3.5 NATIVE_REATTACK_PASS {rate} {mode}: {len(candidates)} events; {scanned} regions")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    exe = parser.parse_args().exe.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        for rate in (44100, 48000, 96000, 192000):
            for mode in ("repeat", "steady", "swell", "vibrato", "click", "different_pitch"):
                path = folder / f"{rate}-{mode}.wav"
                make_fixture(path, rate, mode)
                inspect(exe, path, rate, mode)
        for rate, channels in ((48000, 2), (32000, 1)):
            path = folder / f"unsupported-{rate}-{channels}.wav"
            make_fixture(path, rate, "repeat", channels)
            inspect(exe, path, rate, "repeat", channels)
    print("G3.5 NATIVE REATTACK BRIDGE PASS; GENERATED AUDIO ONLY")


if __name__ == "__main__":
    main()
