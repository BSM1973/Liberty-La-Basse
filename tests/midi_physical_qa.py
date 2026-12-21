"""G4.10: note-only DAW capture comparator. Never certifies physical approval."""
import argparse
import hashlib
import json
import pathlib
import shutil
import struct
from fractions import Fraction

MAX_FILE = 16 * 1024 * 1024
PPQ = 9600

def parse(data):
    if not 14 <= len(data) <= MAX_FILE or data[:4] != b"MThd":
        raise ValueError("Invalid MIDI header")
    size, fmt, count, division = struct.unpack_from(">IHHH", data, 4)
    if size != 6 or fmt not in (0, 1) or not 1 <= count <= 256 or (fmt == 0 and count != 1) or not 0 < division < 32768:
        raise ValueError("Require standard PPQ SMF format 0/1")
    cursor, notes = 14, []
    for track in range(count):
        if data[cursor:cursor + 4] != b"MTrk" or cursor + 8 > len(data):
            raise ValueError("Missing track")
        end = cursor + 8 + int.from_bytes(data[cursor + 4:cursor + 8], "big")
        cursor += 8
        if end > len(data):
            raise ValueError("Truncated track")
        tick, running, active, finished, events = 0, None, {}, False, 0
        def byte():
            nonlocal cursor
            if cursor >= end:
                raise ValueError("Truncated event")
            x = data[cursor]
            cursor += 1
            return x
        def vlq():
            x = 0
            for _ in range(4):
                b = byte()
                x = (x << 7) | (b & 127)
                if b < 128:
                    return x
            raise ValueError("Invalid variable length")
        while cursor < end:
            events += 1
            if events > 100000:
                raise ValueError("Event limit exceeded")
            tick += vlq()
            status = byte()
            first = None
            if status < 128:
                if running is None:
                    raise ValueError("Missing running status")
                first, status = status, running
            elif status < 240:
                running = status
            else:
                running = None
            if status in (0xF0, 0xF7, 0xFF):
                kind = byte() if status == 0xFF else None
                length = vlq()
                cursor += length
                if cursor > end:
                    raise ValueError("Truncated metadata")
                if kind == 0x2F:
                    if length or cursor != end:
                        raise ValueError("Invalid end of track")
                    finished = True
                    break
                continue
            if not 0x80 <= status <= 0xEF:
                raise ValueError("Unsupported status")
            kind, channel = status & 0xF0, (status & 15) + 1
            d1 = byte() if first is None else first
            d2 = None if kind in (0xC0, 0xD0) else byte()
            if d1 > 127 or (d2 is not None and d2 > 127):
                raise ValueError("Invalid channel event")
            if kind not in (0x80, 0x90):
                continue
            key = (channel, d1)
            if kind == 0x90 and d2:
                if key in active:
                    raise ValueError("Overlapping same-pitch note")
                active[key] = (tick, d2)
            else:
                if key not in active:
                    raise ValueError("Unmatched note-off")
                start, velocity = active.pop(key)
                if tick <= start:
                    raise ValueError("Zero/negative note duration")
                notes.append((channel, d1, velocity, Fraction(start * PPQ, division), Fraction(tick * PPQ, division)))
        if active or not finished:
            raise ValueError("Unterminated notes/track")
    if cursor != len(data):
        raise ValueError("Unexpected trailing bytes")
    return sorted(notes, key=lambda n: (n[3], n[0], n[1], n[4], n[2]))

def compare(expected, captured, tolerance=96, offset=0):
    a, b = parse(expected), parse(captured)
    mismatches = []
    if len(a) != len(b):
        mismatches.append(f"Note count: expected {len(a)}, captured {len(b)}")
    for i, (x, y) in enumerate(zip(a, b)):
        if x[:3] != y[:3] or abs(x[3] - y[3] + offset) > tolerance or abs(x[4] - y[4] + offset) > tolerance:
            mismatches.append(f"Note {i+1}: pitch/channel/velocity or start/end mismatch")
    return {"scope": "note_capture_only", "physical_approval": False,
            "result": "PASS" if a and not mismatches else "FAIL",
            "expected_notes": len(a), "captured_notes": len(b),
            "tolerance_ticks_at_9600_ppq": tolerance, "capture_offset_ticks": offset,
            "reference_sha256": hashlib.sha256(expected).hexdigest(),
            "capture_sha256": hashlib.sha256(captured).hexdigest(), "mismatches": mismatches}

def read(path):
    if path.stat().st_size > MAX_FILE:
        raise ValueError("File exceeds size limit")
    return path.read_bytes()

def prepare(folder, sha, arch):
    ref = folder / "reference-midi.mid"
    data = read(ref)
    notes = parse(data)
    if len(notes) != 15 or any(n[0] != 1 for n in notes):
        raise ValueError("Default native reference changed")
    assert compare(data, data)["result"] == "PASS"
    try:
        parse(data[:-1])
    except ValueError:
        pass
    else:
        raise AssertionError("Truncated MIDI accepted")
    assert compare(data, data, offset=PPQ)["result"] == "FAIL"
    shutil.copyfile(__file__, folder / "midi_physical_qa.py")
    shutil.copyfile(pathlib.Path(__file__).resolve().parents[1] / "docs" / "G410-PHYSICAL-MIDI-RC.md", folder / "LISEZ-MOI.md")
    (folder / "qualification.json").write_text(json.dumps({
        "schema": 1, "commit": sha, "architecture": arch, "physical_approval": False,
        "reference_sha256": hashlib.sha256(data).hexdigest(),
        "host": None, "host_version": None, "format": None,
        "sample_rate": None, "buffer": None, "operator": None,
        "checks": {x: "NOT_TESTED" for x in ("scan", "routing", "note_capture", "pitch_bend_cc", "keyswitches", "stop_seek_loop", "editor_close", "project_recall")},
    }, indent=2) + "\n", encoding="utf-8")
    print("G4.10 reference and pending qualification template: PASS")

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--prepare", type=pathlib.Path)
    p.add_argument("--sha")
    p.add_argument("--arch")
    p.add_argument("--reference", type=pathlib.Path)
    p.add_argument("--capture", type=pathlib.Path)
    p.add_argument("--tolerance-ticks", type=int, default=96)
    p.add_argument("--offset-ticks", type=int, default=0)
    args = p.parse_args()
    if args.prepare:
        if not args.sha or len(args.sha) != 40 or args.arch not in ("macOS-ARM64", "Windows-x64"):
            p.error("Commit SHA and target architecture required")
        prepare(args.prepare, args.sha, args.arch)
        return 0
    if not args.reference or not args.capture or not 0 <= args.tolerance_ticks <= 960 or abs(args.offset_ticks) > 9600000:
        p.error("Reference/capture and valid offset/tolerance required")
    result = compare(read(args.reference), read(args.capture), args.tolerance_ticks, args.offset_ticks)
    print(json.dumps(result, indent=2))
    return int(result["result"] != "PASS")

if __name__ == "__main__":
    raise SystemExit(main())
