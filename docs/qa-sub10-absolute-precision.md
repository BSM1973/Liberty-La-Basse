# SUB-10 ABSOLUTE PRECISION — qualification protocol

Controlled reference: commit 62c3585a2aa9328e6cb8e1749a0891e3d434d9c3, run 47975203097. Both macOS ARM64 and Windows x64 reported 747/747 at 10/20/35/50 ms over 236 controlled cases, with zero unmatched notes and octave errors. This measures exact pitch plus onset tolerance, not absolute offset accuracy or live latency.

## Real performed DI (pending)
Use local, authorized unprocessed bass DI takes, without quantization. Obtain independent manual onset/end/pitch annotations and annotation uncertainty; do not generate truth from the candidate. Include different players, instruments (4/5 strings), fingerstyle, pick, slap, repeated notes, slides, legato, vibrato, ghost/dead notes and silence. Include 44.1/48/96/192 kHz recordings when available. Keep a held-out set separate from tuning and report all takes including failures. Prefer uncertainty <=5 ms for the 10 ms comparison; separately report any ambiguous onset. Do not upload audio or names without consent. Manifest fields and usage in tests/di_performed_local.py; SHA-256 binds each local recording.

Run from the repo root after building StyleUIQA: python tests/di_performed_local.py --exe /path/to/StyleUIQA --manifest /path/to/local-manifest.json --report /path/to/performed-report.json

Compare recovery and absolute candidate at 10/20/35/50 ms; review false positives, false negatives, octave errors, durations, unpitched onsets and uncertainty. Record sample-rate/instrument/technique metadata in the independent qualification log. Self-test in CI is NOT measurement of performed audio. No integration into default AUDIO TRACKER or main until real corpus is evaluated and reviewed.
