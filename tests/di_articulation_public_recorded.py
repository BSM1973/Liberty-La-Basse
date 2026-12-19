"""Exploratory native G4.1 check on immutable CC0 recorded bass samples.

Publisher labels are not timestamped independent acoustic annotations.
No scores, physical qualification, SUB-10 or production approval are inferred.
"""
import argparse
from collections import Counter
import hashlib
import copy
import json
from pathlib import Path
import tempfile
import wave

from di_articulation_qualification import (
    KINDS, extract_predictions, native_report, require, sha256,
)

ROOT = Path(__file__).resolve().parent
MANIFEST = ROOT / "fixtures/g41-public-cc0/manifest.json"


def inspect(manifest=MANIFEST):
    payload = manifest.read_bytes()
    require(b"\r" not in payload, "public recorded manifest must use LF; check .gitattributes")
    data = json.loads(payload.decode("utf-8"))
    require(data["schema"] == 1 and data["corpus_kind"] == "public_recorded_exploratory"
            and data["complete_annotations"] is False, "wrong corpus scope")
    clips = data["clips"]
    require(len(clips) == 6 and len({c["id"] for c in clips}) == 6
            and len({c["sha256"] for c in clips}) == 6, "incomplete/duplicate corpus")
    require(Counter(c["source_label"] for c in clips) ==
            {"sustained": 2, "scrape": 2, "ghost_note": 2}, "changed source-label coverage")
    for c in clips:
        require(c["license"] == "CC0-1.0" and type(c["confirmed_direct"]) is bool
                and Path(c["file"]).name == c["file"], "invalid recorded fixture metadata")
        path = manifest.parent / c["file"]
        payload = path.read_bytes()
        require(hashlib.sha256(payload).hexdigest() == c["sha256"] and
                hashlib.sha1(f"blob {len(payload)}\0".encode()+payload).hexdigest() ==
                c["git_blob_sha1"], "changed source audio: "+c["id"])
        with wave.open(str(path), "rb") as wav:
            require(wav.getnchannels() == 1 and wav.getsampwidth() == c["sample_width"] == 3
                    and wav.getframerate() == c["sample_rate"] == 44100
                    and wav.getnframes() == c["frames"] and 256 <= c["frames"] <= 30*44100,
                    "invalid PCM geometry")
            require(len(wav.readframes(c["frames"])) == c["frames"]*3, "truncated PCM")
    require(sum(c["confirmed_direct"] for c in clips) == 4, "changed DI provenance")
    return clips


def scope():
    return dict(schema=1, gate="G4.1-public-recorded-exploratory",
                corpus_kind="public_recorded_exploratory", complete_annotations=False,
                human_performance_certified=False, global_sub10_certified=False,
                production_enabled=False, candidate_for_manual_review=False)


def evaluate(exe):
    exe = exe.resolve()
    data = []
    exe_hash = sha256(exe)
    for c in inspect():
        path = MANIFEST.parent / c["file"]
        result = native_report(exe, path)
        preds, suppressed = extract_predictions(result, c["sample_rate"], c["frames"])
        require(sha256(path) == c["sha256"], "source changed during analysis")
        data.append(dict(source=c, origins=result["articulation_evidence"],
                         fusion_audit=result["fusion_evidence"],
                         retained_by_kind={k: sum(p["kind"] == k for p in preds) for k in KINDS},
                         suppressed=suppressed, native_note_count=len(result["articulation_evidence"]),
                         native_pitches=[o["pitch"] for o in result["articulation_evidence"]],
                         unavailable_origins=dict(Counter(o["reason"] for o in result["articulation_evidence"]
                                                          if o["kind"] == "unavailable"))))
    require(exe_hash == sha256(exe), "executable changed")
    return dict(**scope(), evaluated=True, executable_sha256=exe_hash, manifest_sha256=sha256(MANIFEST), clips=data)


def compare(mac, windows):
    sources = inspect()
    for r in (mac, windows):
        require(all(r.get(k) == v for k,v in scope().items()) and r["evaluated"] is True, "invalid report scope")
        require(r["manifest_sha256"] == sha256(MANIFEST), "manifest SHA-256 differs; exact LF checkout required")
        require([c["source"] for c in r["clips"]] == sources, "changed source inventory")
        for c in r["clips"]:
            rows = c["fusion_audit"]
            require(c["retained_by_kind"] == {k:sum(r["kind"] == k and r["retained"] is True for r in rows) for k in KINDS},
                    "inconsistent retained counts")
            require(c["suppressed"] == sum(r["retained"] is False for r in rows), "inconsistent suppression")
            require(c["native_note_count"] == len(c["origins"])
                    and c["native_pitches"] == [o["pitch"] for o in c["origins"]], "inconsistent source count")
    require(mac["executable_sha256"] != windows["executable_sha256"], "same executable identities")
    differences = []
    for a,b in zip(mac["clips"], windows["clips"]):
        ident, rate = a["source"]["id"],a["source"]["sample_rate"]
        if a["native_pitches"] != b["native_pitches"] or a["retained_by_kind"] != b["retained_by_kind"]:
            differences.append(ident+": pitch or candidate counts")
        for key in ("origins","fusion_audit"):
            if len(a[key]) != len(b[key]):
                differences.append(ident+": "+key+" count")
                continue
            for x,y in zip(a[key],b[key]):
                fields = ("origin","pitch","kind","reason","ambiguous") if key=="origins" else (
                    "kind","first_origin","last_origin","retained","detector","source_index","reason")
                if any(x[k] != y[k] for k in fields):
                    differences.append(ident+": "+key+" identity")
                    continue
                if key=="fusion_audit" and abs(x["strength"]-y["strength"])>1:
                    differences.append(ident+": strength")
                for edge,limit in (("start_tick",2),("end_tick",2),("event_tick",1)):
                    if edge in x and abs(x[edge]-y[edge])*1000/(256*rate)>limit:
                        differences.append(ident+": "+edge+" drift")
    return dict(**scope(), cross_platform_concordant=not differences, differences=differences,
                manifest_sha256=sha256(MANIFEST), mac_executable_sha256=mac["executable_sha256"],
                windows_executable_sha256=windows["executable_sha256"],
                mac_summary=[{k:c[k] for k in ("source","native_pitches","retained_by_kind","suppressed")} for c in mac["clips"]],
                windows_summary=[{k:c[k] for k in ("source","native_pitches","retained_by_kind","suppressed")} for c in windows["clips"]])


def self_test():
    clips = inspect()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for c in clips:
            (tmp/c["file"]).write_bytes((MANIFEST.parent/c["file"]).read_bytes())
        path = tmp/"manifest.json"
        path.write_bytes(MANIFEST.read_bytes())
        inspect(path)
        # Simulate the Windows checkout regression explicitly.
        path.write_bytes(MANIFEST.read_bytes().replace(b"\n", b"\r\n"))
        try:
            inspect(path)
        except ValueError as exc:
            require("must use LF" in str(exc), "unexpected CRLF rejection")
        else:
            raise AssertionError("CRLF manifest accepted")
        path.write_bytes(MANIFEST.read_bytes())
        inspect(path)
        # Reject a single-byte change rather than score corrupted input.
        p = tmp/clips[0]["file"]
        b = bytearray(p.read_bytes()); b[-1] ^= 1; p.write_bytes(b)
        try:
            inspect(path)
        except ValueError:
            pass
        else:
            raise AssertionError("corrupted audio accepted")
    # Synthetic report structures exercise comparison only, not detection.
    rows = [dict(source=c, origins=[], fusion_audit=[], retained_by_kind={k:0 for k in KINDS},
                 suppressed=0,native_note_count=0,native_pitches=[]) for c in clips]
    mac = dict(**scope(), evaluated=True, executable_sha256="a"*64,manifest_sha256=sha256(MANIFEST),clips=rows)
    win = copy.deepcopy(mac); win["executable_sha256"]="b"*64
    require(compare(mac,win)["cross_platform_concordant"], "comparison identity")
    # Incorrect raw manifest hash must remain a hard failure.
    incorrect = copy.deepcopy(win)
    incorrect["manifest_sha256"] = hashlib.sha256(MANIFEST.read_bytes().replace(b"\n", b"\r\n")).hexdigest()
    try:
        compare(mac, incorrect)
    except ValueError as exc:
        require("manifest SHA-256" in str(exc), "unexpected hash rejection")
    else:
        raise AssertionError("wrong manifest hash accepted")
    win["clips"][0]["source"]["sha256"]="f"*64
    try:
        compare(mac,win)
    except ValueError:
        pass
    else:
        raise AssertionError("changed reference accepted")
    print("G4.1 public recorded fixture integrity PASS (no native recognition measured here)")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--self-test", action="store_true")
    p.add_argument("--exe", type=Path)
    p.add_argument("--compare", nargs=2, type=Path)
    p.add_argument("--report", type=Path)
    args = p.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.report is not None, "report path required")
    args.report.unlink(missing_ok=True)
    require(bool(args.exe) != bool(args.compare), "choose native evaluation or comparison")
    result = evaluate(args.exe) if args.exe else compare(
        *(json.loads(path.read_text(encoding="utf-8")) for path in args.compare))
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(result, indent=2, allow_nan=False)+"\n", encoding="utf-8")
    print("G4.1 exploratory report saved; no human performance certification")


if __name__ == "__main__":
    main()
