# G5.2 — Professional multisample, velocity layers & round robin

Baseline: G5.1 a3a321cfa680c6d767fc56fd2e6c5d5c5cd3e478 (Actions 50854269804, Mac ARM64 and Windows x64 successful). G4.11 MIDI scheduler/export contract and SUB-10 remain unchanged. No physical listening, DAW, or recognition qualification is claimed.

## Original factory recordings
- Karoryfer Black And Blue Basses, CC0 1.0, immutable upstream commit 6e7d674cdb41be7a54dbccb15472401ad01099b9.
- https://github.com/sfzinstruments/karoryfer.black-and-blue-basses
- Selected center regular plucks, not synthesized copies: 8 acoustic MIDI roots (28, 33, 38, 43, 47, 53, 58, 63), four finger layers (1–31, 32–63, 64–95, 96–127), two pick layers (1–63, 64–127), two distinct takes per layer. Total 96 new recordings; original 25 Yamaha RBX recordings retained as an all-or-nothing fallback. This is a curated subset, not the complete upstream instrument.
- Upstream SFZ key centers are one octave above physical sounding MIDI pitches; native tests check acoustic pitch of each selected WAV. Nearest root pitch interpolation spans notes 28–64 with max three semitones transposition.
- Original 24-bit mono 44.1 kHz PCM, no normalization, no manufactured velocity layers. Slight MIDI gain scaling on top of the recorded variations. Provenance pins every Git blob and verifies unique SHA-256 PCM per take at build time.
- Fixed-size layer/round-robin map; counters per engine instance, MIDI channel, technique, sample root and velocity layer. Reset deterministically; note-offs and invalid notes do not advance. No allocation, I/O or locks on the audio thread. Distinct host, clip and preview engines retained. If the new bank is incomplete, no partial switching of samples: use G5.1 fallback. CI requires the full bank.
- Builds fetch the pinned recordings and embed them; installed plugin does not fetch at runtime. Expected increase ~63.5 MB raw per binary, before package compression.

## Automated qualification
- Real recorded engine test: integrity, pitches, layer boundaries, RR1→RR2→RR1, audio output identity, independent lanes/channels, reset, nearest roots, 44.1/48 kHz, incomplete bank fallback.
- Original G5.1 recorded test, G4.x native MIDI/host tests and source lock all retained. Provenance and candidate reports generated per platform.
- No physical listening or host installation tests executed for this phase. Mixer functionality, further articulations and production mastering are not certified by this change.
