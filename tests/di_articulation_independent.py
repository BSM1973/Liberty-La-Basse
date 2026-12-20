"""G4.1 independent performed-DI admission and local-only evaluation.

No network, no corpus generation, no automatic performance certification.
CI tests the admission protocol, never pretends that fixture audio is performed.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import tempfile
import wave

import di_articulation_performed as performed
from di_articulation_qualification import require, sha256

CLASSES = {"ghost_like", "dead_like", "percussive_candidate"}
NEGATIVE = {"finger_noise", "string_noise", "stable_notes", "silence"}
ROLES = NEGATIVE | {"continuous_phrase"}
BASE = "a90ad1b1da8620892784447fbec956010560e5b1"


def canonical(data):
    return json.dumps(data, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()


def digest(data):
    return hashlib.sha256(canonical(data)).hexdigest()


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def pcm_digest(path):
    # Ignore container metadata: rewrapping the same PCM cannot create
    # another independent recording. This is not a near-duplicate detector.
    h = hashlib.sha256()
    with wave.open(str(path), "rb") as wav:
        h.update(canonical([wav.getframerate(), wav.getsampwidth(), wav.getnchannels()]))
        while True:
            data = wav.readframes(65536)
            if not data:
                break
            h.update(data)
    return h.hexdigest()


def admission(manifest, entries):
    data = read(manifest)
    meta = data.get("independent_protocol")
    require(isinstance(meta, dict) and meta.get("version") == 1
            and meta.get("development_cutoff") == BASE, "independent protocol metadata required")
    require(meta.get("heldout_not_used_for_tuning") is True
            and meta.get("reviewed_before_predictions") is True,
            "blind heldout declarations required")
    raw = data["clips"]
    players = {c["performer"] for c in raw}
    review = meta.get("reviewer")
    require(performed.identifier(review) and review not in players
            and review not in {c["annotator"] for c in raw}, "independent corpus reviewer required")
    known = set()
    sessions = {}
    evidence = []
    for c, (path, checked) in zip(raw, entries):
        require(c["id"] == checked["id"], "intake order changed")
        p = c.get("provenance")
        require(isinstance(p, dict) and p.get("continuous_unedited_di") is True
                and p.get("no_processing") is True and p.get("no_isolated_sample_assembly") is True
                and p.get("not_previous_development_audio") is True, "unprocessed new DI declaration required")
        for field in ("capture_evidence_sha256", "authorization_evidence_sha256", "annotation_evidence_sha256"):
            require(performed.hash_ok(p.get(field)), "missing evidence fingerprint: " + field)
        require(c["annotator"] not in players, "annotator is also a corpus player")
        require(p.get("role") in ROLES, "invalid clip role")
        role = p["role"]
        if role == "continuous_phrase":
            require(checked["frames"] >= 4 * c["sample_rate"], "phrase shorter than 4 seconds")
            require(bool(c["annotations"]), "phrase has no articulation labels")
        else:
            require(not c["annotations"], "negative contains positive articulation labels")
        identity = pcm_digest(path)
        require(identity not in known, "duplicate PCM despite different container")
        known.add(identity)
        # One session cannot silently be assigned to different musicians.
        require(sessions.setdefault(c["session"], c["performer"]) == c["performer"],
                "session shared across performers")
        evidence.append(dict(id=c["id"], performer=c["performer"], session=c["session"],
                             instrument=c["instrument"], split=c["split"], role=role,
                             pcm_sha256=identity, annotations=c["annotations"]))
    held = [c for c in evidence if c["split"] == "heldout"]
    phrases = [c for c in held if c["role"] == "continuous_phrase"]
    performers = {c["performer"] for c in held}
    instruments = {c["instrument"] for c in held}
    counts = {k: sum(a["kind"] == k for c in phrases for a in c["annotations"]) for k in sorted(CLASSES)}
    spread = {k: len({c["performer"] for c in phrases if any(a["kind"] == k for a in c["annotations"])})
              for k in sorted(CLASSES)}
    negatives = Counter(c["role"] for c in held if c["role"] in NEGATIVE)
    coverage = dict(performers=len(performers), instruments=len(instruments),
                    continuous_phrases=len(phrases), phrase_performers=len({c["performer"] for c in phrases}),
                    unpitched_references=counts, unpitched_performers=spread,
                    negative_roles={k: negatives[k] for k in sorted(NEGATIVE)})
    sufficient = (len(performers) >= 3 and len(instruments) >= 2
                  and len(phrases) >= 6 and coverage["phrase_performers"] >= 3
                  and all(n >= 10 for n in counts.values()) and all(n >= 2 for n in spread.values())
                  and all(negatives[k] >= 3 for k in NEGATIVE))
    return dict(schema=1, manifest_sha256=sha256(manifest), development_cutoff=BASE,
                coverage=coverage, sufficient_unpitched_coverage=sufficient,
                provenance_manually_verified=False, human_performance_certified=False,
                production_enabled=False, evidence_digest=digest(evidence))


def freeze(manifest):
    before = sha256(manifest)
    result = admission(manifest, performed.intake(manifest))
    require(before == result["manifest_sha256"], "manifest changed during admission")
    return result


def evaluated(manifest, frozen, exe, platform):
    require(freeze(manifest) == frozen, "manifest/PCM differs from frozen intake")
    require(frozen["sufficient_unpitched_coverage"], "insufficient independent unpitched coverage")
    result = performed.evaluate(manifest, exe, platform)
    require(freeze(manifest) == frozen, "corpus changed during evaluation")
    return dict(schema=1, frozen=frozen, native=result, human_performance_certified=False,
                production_enabled=False)


def compare(manifest, frozen, mac, win):
    require(freeze(manifest) == frozen, "corpus differs from frozen intake")
    for result in (mac, win):
        require(result.get("schema") == 1 and result.get("frozen") == frozen
                and result.get("human_performance_certified") is False
                and result.get("production_enabled") is False, "invalid independent report")
        # Bind report references to the original local manifest, not merely
        # two reports that agree with each other.
        entries = performed.intake(manifest)
        native = result["native"]
        require(native["manifest_sha256"] == frozen["manifest_sha256"]
                and len(native["clips"]) == len(entries), "report corpus mismatch")
        for actual, (_, expected) in zip(native["clips"], entries):
            require(all(actual.get(k) == v for k, v in expected.items()), "report reference changed")
    result = performed.compare(mac["native"], win["native"])
    result["candidate_for_manual_review"] &= frozen["sufficient_unpitched_coverage"]
    return dict(schema=1, frozen=frozen, concordance=result, human_performance_certified=False,
                production_enabled=False)


def self_test():
    # Generated silence is strictly a unit-test input, never a performed result.
    # Fabricated metadata is confined to this temporary unit test.
    # No generated recordings or positive qualification reports are exported.
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for name in ("a.wav", "b.wav"):
            with wave.open(str(root/name), "wb") as w:
                w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
                w.writeframes(bytes(96000))
        a, b = root/"a.wav", root/"b.wav"
        # Add unused RIFF trailing metadata: byte digest changes but PCM does not.
        with b.open("ab") as f:
            f.write(b"unit-test metadata")
        assert sha256(a) != sha256(b) and pcm_digest(a) == pcm_digest(b)
        prov = dict(continuous_unedited_di=True, no_processing=True, no_isolated_sample_assembly=True,
                    not_previous_development_audio=True, capture_evidence_sha256="a"*64,
                    authorization_evidence_sha256="b"*64, annotation_evidence_sha256="c"*64, role="silence")
        item = dict(id="a", performer="p1", session="s1", instrument="b1", annotator="a1",
                    source_type="performed_di", permission="commercial_evaluation_authorized",
                    annotation_independent=True, complete_annotations=True, annotation_method="fabricated unit test only",
                    split="heldout", strings=4, sample_rate=48000, file=a.name, sha256=sha256(a),
                    annotations=[], provenance=prov)
        data = dict(schema=1, corpus_kind="performed_di", engine_baseline=performed.BASE_COMMIT,
                    reference_frozen_before_analysis=True, clips=[item],
                    independent_protocol=dict(version=1, development_cutoff=BASE, reviewer="r1",
                                              heldout_not_used_for_tuning=True, reviewed_before_predictions=True))
        manifest = root/"manifest.json"
        def write():
            manifest.write_text(json.dumps(data), encoding="utf-8")
        def rejected():
            write()
            try:
                freeze(manifest)
            except ValueError:
                return
            raise AssertionError("invalid intake accepted")
        write()
        frozen = freeze(manifest)
        assert not frozen["sufficient_unpitched_coverage"] and not frozen["human_performance_certified"]
        # A report cannot qualify by agreeing with a second forged report.
        fake = dict(schema=1, frozen=frozen, human_performance_certified=False,
                    production_enabled=False, native=dict(manifest_sha256=frozen["manifest_sha256"],
                                                           clips=[dict(id="forged")]))
        try:
            compare(manifest, frozen, fake, fake)
        except ValueError as exc:
            assert "reference changed" in str(exc)
        else:
            raise AssertionError("forged references accepted")
        # A valid-but-insufficient corpus must not reach the native executable.
        try:
            evaluated(manifest, frozen, root/"nonexistent", "macOS-ARM64")
        except ValueError as exc:
            assert "insufficient" in str(exc)
        else:
            raise AssertionError("coverage bypass")
        item["provenance"]["no_processing"] = False
        rejected()
        item["provenance"]["no_processing"] = True
        item["provenance"]["role"] = "continuous_phrase"
        rejected()
        item["provenance"]["role"] = "silence"
        item["annotator"] = "p1"
        rejected()
        item["annotator"] = "a1"
        data["clips"].append(dict(item, id="b", file=b.name, sha256=sha256(b), performer="p2", session="s2"))
        rejected()
        data["clips"].pop()
        data["independent_protocol"]["reviewed_before_predictions"] = False
        rejected()
        data["independent_protocol"]["reviewed_before_predictions"] = True
        data["clips"] = []
        rejected()
    print("G4.1 independent admission self-test PASS; generated logic only; no performed qualification")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--self-test", action="store_true")
    action.add_argument("--freeze", action="store_true")
    action.add_argument("--evaluate", action="store_true")
    action.add_argument("--compare", nargs=2, type=Path)
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--frozen", type=Path)
    parser.add_argument("--exe", type=Path)
    parser.add_argument("--platform", choices=("macOS-ARM64", "Windows-x64"))
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    require(args.manifest and args.report, "--manifest and --report required")
    inputs = [p for p in (args.manifest, args.frozen, args.exe, *(args.compare or [])) if p]
    require(args.report.resolve() not in {p.resolve() for p in inputs}, "output cannot overwrite inputs")
    require(not args.report.exists(), "choose a new report path; existing report preserved")
    if args.freeze:
        result = freeze(args.manifest)
        passed = result["sufficient_unpitched_coverage"]
    elif args.evaluate:
        require(args.frozen and args.exe and args.platform, "frozen intake, executable and platform required")
        result = evaluated(args.manifest, read(args.frozen), args.exe, args.platform)
        passed = result["native"]["splits"]["heldout"]["status"] == "criteria_met_on_this_corpus"
    else:
        require(args.frozen, "frozen intake required")
        result = compare(args.manifest, read(args.frozen), *(read(p) for p in args.compare))
        passed = result["concordance"]["candidate_for_manual_review"]
    args.report.parent.mkdir(parents=True, exist_ok=True)
    with args.report.open("x", encoding="utf-8") as handle:
        json.dump(result, handle, indent=2, allow_nan=False)
        handle.write("\n")
    print("Candidate for manual review only" if passed else "Qualification blocked")
    if not passed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
