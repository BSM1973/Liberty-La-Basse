# SUB-10 ABSOLUTE PRECISION — qualification protocol

Controlled reference: commit 62c3585a2aa9328e6cb8e1749a0891e3d434d9c3, run 47975203097. Both macOS ARM64 and Windows x64 reported 747/747 at 10/20/35/50 ms over 236 controlled cases, with zero unmatched notes and octave errors. This measures exact pitch plus onset tolerance, not absolute offset accuracy or live latency.

## Real performed DI (pending)
Use local, authorized unprocessed bass DI takes, without quantization. Obtain independent manual onset/end/pitch annotations and annotation uncertainty; do not generate truth from the candidate. Include different players, instruments (4/5 strings), fingerstyle, pick, slap, repeated notes, slides, legato, vibrato, ghost/dead notes and silence. Include 44.1/48/96/192 kHz recordings when available. Keep a held-out set separate from tuning and report all takes including failures. Prefer uncertainty <=5 ms for the 10 ms comparison; separately report any ambiguous onset. Do not upload audio or names without consent. Manifest fields and usage in tests/di_performed_local.py; SHA-256 binds each local recording.

Run from the repo root after building StyleUIQA: python tests/di_performed_local.py --exe /path/to/StyleUIQA --candidate-sha FULL_40_CHAR_GIT_SHA --manifest /path/to/local-manifest.json --report /path/to/performed-report.json

Compare recovery and absolute candidate at 10/20/35/50 ms; review false positives, false negatives, octave errors, durations, unpitched onsets and uncertainty. Record sample-rate/instrument/technique metadata in the independent qualification log. Self-test in CI is NOT measurement of performed audio. No integration into default AUDIO TRACKER or main until real corpus is evaluated and reviewed.

## F2–F4: performed DI intake and error reporting (schema 2)
Use `tests/di-performed-manifest.template.json` as a local template, not as evidence.
The evaluator requires explicit operator-declared commercial evaluation permission, pseudonymous
performer/session/instrument identifiers, independent annotation, exact audio SHA-256, unique takes,
and disjoint performers and sessions across development and held-out splits. Keep original
authorization records outside Git. Only authorized, independently annotated, genuine unprocessed DI
takes count; metadata declarations do not authenticate permissions or performance provenance.

Capture original-rate mono PCM WAV takes (44.1/48/96/192 kHz), no effects, no quantization;
record short phrases within supported tracker limits. Mark pitch, onset, offset, and unpitched
intervals. Use an independent human annotator; document uncertainty and resolve disagreements.
Do not tune against held-out players. Freeze the candidate SHA before each held-out evaluation.
Report development and held-out separately; do not aggregate overlapping technique tags as unique
clips. Technique tags describe entire clips, not per-note articulation accuracy.
Report signed onset and offset errors for exact-pitch matches within 50 ms, missed notes and extras
separately, and conservative 10-ms uncertainty bounds. A missing group is NOT_TESTED, not a pass.
Report JSON is local, not printed wholesale or uploaded in CI. The CI self-test exercises evaluator
logic only. No performed recordings are included and F3–F6 remain open until actual measurements.

## F4/F6 consolidation
Combines independent uncertainty-aware matching with mono integer PCM 16/24/32-bit verification, exact source duration and source integrity checks. Controlled gates are unchanged. Real performed DI remains pending.

## Local corpus intake before native build
Run `python tests/di_performed_local.py --validate-only --manifest /path/to/local-manifest.json` to check audio integrity, annotations and coverage by split without a native executable. Output is intake coverage only, not a recognition score or rights verification. Missing rates or techniques remain untested.

## F7 final tools consolidation
Retains the green intake fixture correction and all independent uncertainty bounds. This branch is QA only. No performed DI audio or certification is implied.

## F7 cross-platform evidence identity
For a real evaluation, add `--candidate-sha FULL_40_CHAR_GIT_SHA` to the documented command. Reports record the operator-declared commit, exact manifest and executable hashes, platform and architecture. The declared SHA does not prove that the binary came from that commit: independently check the build provenance. Manifest bytes must be identical across platforms for direct comparison; executable hashes normally differ. No performed DI recordings are supplied by CI.

## F7.4 consolidated tooling
All previous intake, timing and evidence self-tests are retained. The validate-only command does not require a binary or candidate SHA; actual evaluation requires both. No performed DI audio is supplied or certified.

## F8 cross-platform local diagnostic
Use the same byte-identical annotated manifest and original WAVs on both platforms. Build the same commit, independently verify each executable's origin, and run the local evaluator on each machine. Then run:
`python tests/di_performed_compare.py --macos /path/mac.json --windows /path/win.json --report /path/comparison.json`
The comparator checks declared candidate and manifest identity, clip metadata, counts and signed onset/offset differences on common pair indices. It keeps development and held-out results separate. Agreement is not a recognition score or proof of real audio provenance. CI uses synthetic report fixtures only.

## Acquisition checklist (proposed first recording session)
Record mono, integer PCM 24-bit at 48 kHz initially, directly from a bass through an interface instrument input or DI, without amp simulation, gate, compression, time correction, or normalization. Keep original files and permissions locally. Use 4-bar phrases at 80–120 BPM with short rests and no backing track in the DI file. Record separate takes for fingerstyle, pick, slap/pop, slides/legato, repeated pitches, ghost/dead notes and silence. Include a second independent performer for held-out evaluation; do not reuse development performers or sessions. Expand to other original sample rates and instruments later. Obtain independent manual note/onset/offset annotations and uncertainty before evaluating. This proposed initial subset cannot certify full coverage.

## F8 native pipeline smoke
CI runs the actual evaluator CLI against the compiled StyleUIQA executable on four generated mono WAV files at 44.1/48/96/192 kHz. Synthetic input requires an explicit --synthetic-smoke flag, has a separate report status, and is rejected by the performed-report comparator. Temporary fixtures and reports are not published as performed evidence. Existing controlled precision gates are unchanged. Real human DI recordings and independent annotations are still required.

## Local DI qualification kit
The CI standard-build stage packages StyleUIQA and the local Python tools separately from plugins. The kit includes a manifest template, candidate SHA, workflow run and SHA-256 file inventory. Its tar.gz archive is extracted and the synthetic native smoke test is rerun before upload. This kit is for local QA only and is neither a notarized installer nor proof of performed accuracy. Use authorized, independently annotated original recordings outside the kit and retain them locally.

## G1 preparatory SUB-10 native timeline bridge (QA only)
A separate C++ test executable receives actual refined note output from the native engine for four generated WAVs. It tests the shared native timeline model, tick conversion from exported timestamps, edits, undo/redo, state restoration, zoom and grid MIDI eligibility. It does not activate the refined engine in production, test DAW MIDI export, or certify performed audio. Existing gates and main remain unchanged.

## G2 transactional note editor commands
The shared native timeline model now exposes transactional pitch, velocity and manual-articulation editing, note deletion, and conservative rejoining of split fragments from the same original detection. Invalid edits leave state and history intact. The SUB-10 native bridge checks these commands, provenance, undo/redo, persistence and articulation retention in the quantized model on generated audio at four sample rates. No graphical editor wiring or production activation is implied; performed DI qualification remains open.

## G2.2–G2.3 multi-selection and transactional group editing
The shared native timeline supports time/pitch-range selection, group movement at integer ticks, relative transposition and velocity edits, manual articulation assignment and deletion. Every successful group command is a single undo transaction. Empty, duplicate or invalid selections, collisions, out-of-range values and no-op edits are rejected without mutating state or history. Current indices must be refreshed after structural edits. Native bridge regression checks operate on refined generated-audio notes at all four sample rates; graphical wiring and performed-DI approval remain open.

## G2.4–G2.7 strength-adjustable timeline quantization
The native timeline now previews straight 1/4, 1/8, 1/16 and 1/32 onset quantization at 20–400 BPM, with integer strength 0–100%. The integer tick calculation rounds each target independently from time zero; duration, pitch, velocity, articulation and provenance are preserved. Preview never mutates the model. Apply is one undo transaction, invalid overlaps and boundary overruns are rejected, and explicit restore-original is undoable. Tests use independent off-grid timing fixtures at the four rates and zero-strength checks on actual generated-audio candidate notes. Repeated applications act on the current edits; a future UI must preview from a stable snapshot when moving a strength control. The separate legacy grid MIDI transfer is unchanged. No production activation or performed DI certification is implied.

## G2.8 experimental JUCE piano roll component
AudioTrackerPianoRoll.h adds a reusable offline graphical component backed by a timeline copy. It provides pitch/time display, straight grid, click/Shift-click selection, all/none, tempo, division and strength, preview outlines, apply, original read-only comparison, restoration and history. Strength changes are calculated from unchanged current notes until applied. Native bridge tests exercise component callbacks and hit testing with real candidate output from generated audio and a known off-grid fixture; 776/1034/1292 px PNG captures are saved in style-ui-qa. This is a separate QA component, not yet mounted in the commercial plugin, and CI does not substitute for manual visual review or performed-DI approval.

## G2.9 — native piano roll editing and visual checks

The offline component now moves a selection in time and pitch, trims either edge of a single note, changes pitch, velocity and manual articulation, deletes selected notes, splits one note at its midpoint and rejoins compatible fragments. Shift-click toggles membership. A drag previews from the unchanged timeline until release. Escape, a resize, loss of focus or a switch to the original view discards the gesture. Collisions and out-of-range values are rejected atomically. Undo and redo reflect available history. The ruler tracks beats and 4/4 bars at all four divisions, and French pitch labels use MIDI 60 = Do3.

The native bridge exercises editing and cancellation at 776, 1034 and 1292 px across 44.1, 48, 96 and 192 kHz. The 48 kHz fixture also renders the actual controls into software images. A closed PNG is decoded and checked for dimensions, opacity, title, grid and selected note fills. This detects the blank Windows PNGs observed in run 317. The live UI still requires review on physical machines.

This remains an experimental component in the native test target. The commercial editor, default file import, audio processing and controlled precision thresholds are unchanged. The controlled onset score does not measure live latency. Qualification with independently annotated performed DI phrases remains open.
