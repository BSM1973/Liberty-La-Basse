"""Private acquisition preflight: original WAV inventory, no detector or labels.

The output is deliberately NOT a qualification manifest; the separate blind
admission tool requires evidence and human annotation after capture.
"""
import argparse
import json
from pathlib import Path
import tempfile
import wave

from di_articulation_qualification import RATES, sha256, require
from di_articulation_independent import pcm_digest

MAX_BYTES = 64 * 1024 * 1024
MAX_FILES = 256


def inspect(path):
    result = {"bytes": path.stat().st_size,
              "native_candidate": False, "issues": []}
    if result["bytes"] > MAX_BYTES:
        result["issues"].append("file_too_large")
        return result
    result["sha256"] = sha256(path)
    try:
        with wave.open(str(path), "rb") as wav:
            channels, width, rate, frames = (wav.getnchannels(), wav.getsampwidth(),
                                             wav.getframerate(), wav.getnframes())
            result.update(channels=channels, pcm_bits=width*8, sample_rate=rate,
                          frames=frames, duration_seconds=frames/rate)
            if channels != 1:
                result["issues"].append("not_mono")
            if width not in (2, 3) or wav.getcomptype() != "NONE":
                result["issues"].append("not_pcm16_or_pcm24")
            if rate not in RATES:
                result["issues"].append("unsupported_rate")
            if not 256 <= frames <= 30 * rate:
                result["issues"].append("unsupported_duration")
            if result["issues"]:
                return result
            count = peak = rail = nonzero = 0
            limit = 1 << (width*8-1)
            while True:
                block = wav.readframes(65536)
                if not block:
                    break
                require(len(block) % width == 0, "partial sample")
                count += len(block)//width
                for offset in range(0, len(block), width):
                    sample = int.from_bytes(block[offset:offset+width], "little", signed=True)
                    peak = max(peak, abs(sample))
                    rail += sample in (-limit, limit-1)
                    nonzero += sample != 0
            require(count == frames, "truncated PCM")
        result.update(peak_fraction=peak/limit, rail_samples=rail, digital_zero=(nonzero==0),
                      pcm_sha256=pcm_digest(path))
        # A rail sample is a reason for review, not proof of analog clipping.
        if rail:
            result["issues"].append("digital_rail_review")
        if not nonzero:
            result["issues"].append("all_digital_zero_review")
        if frames < 4 * rate:
            result["issues"].append("too_short_for_continuous_phrase")
        result["native_candidate"] = not any(x != "too_short_for_continuous_phrase" for x in result["issues"])
    except (ValueError, wave.Error, EOFError, OSError, ZeroDivisionError):
        result["issues"].append("invalid_or_truncated_wav")
    require(result["sha256"] == sha256(path), "source changed during inspection")
    return result


def inventory(root):
    root = root.resolve()
    require(root.is_dir(), "capture folder required")
    files = sorted((p for p in root.rglob("*") if p.suffix.lower() == ".wav" and p.is_file()),
                   key=lambda p:p.relative_to(root).as_posix())
    require(len(files) <= MAX_FILES, "too many files; inventory one cohort at a time")
    rows = []
    hashes, pcm_hashes = {}, {}
    for p in files:
        require(p.resolve().is_relative_to(root) and not p.is_symlink(), "WAV symlink/outside capture folder")
        row = inspect(p)
        row["file"] = p.relative_to(root).as_posix()
        reasons = []
        for field, mapping in (("sha256", hashes),("pcm_sha256",pcm_hashes)):
            if row.get(field):
                first = mapping.setdefault(row[field], row["file"])
                if first != row["file"]:
                    reasons.append(first)
        if reasons:
            row["issues"].append("duplicate_original_or_pcm")
            row["duplicate_of"] = sorted(set(reasons))
            row["native_candidate"] = False
        # Never populate evidence, artist, labels or permissions automatically.
        row["provenance_review"] = "pending"
        row["annotation_review"] = "pending"
        rows.append(row)
    return dict(schema=1, mode="capture_inventory_only", physical_benchmark_performed=False,
                human_performance_certified=False, qualified_recordings=0,
                files=len(rows), format_candidates=sum(r["native_candidate"] for r in rows),
                rows=rows)


def self_test():
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp)
        assert not inventory(root)["files"]
        def make(name, channels=1, width=2, rate=48000, payload=None):
            path=root/name
            with wave.open(str(path), "wb") as w:
                w.setnchannels(channels); w.setsampwidth(width); w.setframerate(rate)
                w.writeframes(payload if payload is not None else bytes([1,0])*rate*channels)
            return path
        a=make("a.wav")
        b=root/"b.wav"
        b.write_bytes(a.read_bytes()+b"metadata")
        make("c.wav", channels=2)
        make("d.wav", payload=b"\xff\x7f"*48000)
        make("e.wav", payload=bytes(96000))
        f=make("f.wav")
        f.write_bytes(f.read_bytes()[:-2])
        (root/"g.wav").write_bytes(b"not wav")
        result=inventory(root)
        rows={r["file"]:r for r in result["rows"]}
        assert rows["a.wav"]["native_candidate"]
        assert rows["b.wav"]["duplicate_of"] == ["a.wav"] and not rows["b.wav"]["native_candidate"]
        assert "not_mono" in rows["c.wav"]["issues"]
        assert "digital_rail_review" in rows["d.wav"]["issues"]
        assert "all_digital_zero_review" in rows["e.wav"]["issues"]
        assert "invalid_or_truncated_wav" in rows["f.wav"]["issues"]
        assert "invalid_or_truncated_wav" in rows["g.wav"]["issues"]
        assert result["qualified_recordings"] == 0 and not result["physical_benchmark_performed"]
    print("G4.1 acquisition inventory self-test PASS; generated WAV logic only")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--capture-dir", type=Path)
    parser.add_argument("--report", type=Path)
    args=parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.capture_dir and args.report, "--capture-dir and --report required")
    require(args.report.suffix.lower()==".json" and not args.report.exists(), "new JSON report path required")
    result=inventory(args.capture_dir)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    with args.report.open("x", encoding="utf-8") as handle:
        json.dump(result,handle,indent=2,allow_nan=False)
        handle.write("\n")
    print("Acquisition only:",result["files"],"WAV,",result["format_candidates"],"format candidates; 0 qualified")
    if not result["format_candidates"]:
        raise SystemExit(1)


if __name__=="__main__":
    main()
