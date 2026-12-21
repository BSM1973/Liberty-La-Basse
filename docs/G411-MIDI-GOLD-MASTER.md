# G4.11 — Professional MIDI Engine Gold Master (automated candidate)

G4.10 run 50828920373, commit 8b496f02a568e286c80c74e1e6834dc6a0ecfcc4: macOS ARM64, Windows x64 and cross-platform articulation jobs succeeded. Native reference MIDI generated independently on both platforms is byte-identical (15 notes, SHA-256 in G411-MIDI-SOURCE-LOCK.json).

G4.11 locks the existing engine, processor and CMake configuration without modifying production sources. The new CI job runs only after both native builds and cross-platform articulation checks pass. It downloads the standard binary archives and native physical-test kits (never Hybrid Preview), validates commit/architecture provenance and unexecuted physical checklist, verifies the locked source and MIDI hashes, validates the Mach-O arm64 and PE x64 machine types, and records the SHA-256 and size of each of the five primary executables. The checks are not a notarization/signature check and do not certify every bundle resource.

Artifact: La-Basse-G411-MIDI-GOLD-MASTER-CANDIDATE. A successful report is an automated candidate, not physical DAW approval or authorization to commercially release. The compiled plugin code is unchanged from G4.10. Preserve MAIN, DSP, SUB-10 and G4.1 independent performed-DI admission. No new branch, release tag, notarization or public publication.

Physical gate: use the G4.10 checklist and captured MIDI from Logic/Bitwig on real hosts. The CI checklist remains NOT_TESTED; only observed human tests can supply physical evidence. If actual performance evidence is unavailable, the final physical Gold Master remains pending.
