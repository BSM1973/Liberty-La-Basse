# G4.9 — Professional MIDI engine final lock & host qualification

Base G4.8: both platform jobs and cross-platform articulation comparison passed. This is an automated MIDI-engine lock candidate, not a physical DAW approval.

## Scheduling final hardening
- Strict decoding of the internal SMF plan: balanced note-on/off, nonzero note-on velocity, exact RPN 0,0 bend-range prefix, end-of-track at a grid boundary, and bounded event capacity. Invalid compilation leaves the previous plan unchanged. No external files are accepted by the live-plan compiler.
- Host PPQ rounding up to a quarter sample is normalized to the prior half-open callback boundary; larger jumps still trigger safe note release and chase. No timing changes to the immutable source notes.
- 75 deterministic matrix cases: sample rates 44.1/48/88.2/96/192 kHz, tempos 40/120/240 BPM, blocks 32/64/127/256/1024, with injected sub-sample PPQ jitter. Each event is compared in sequence with the shared MIDI plan and sample offset within one sample of the floor reference. Also tests negative preroll, tempo transition, loop, invalid PPQ/rate, zero-frame callback, malformed plan rejection, and 256-note dense automation.

## Binary qualification in CI
- The JUCE VST3 host harness loads the actual compiled plugin bundle on both platforms, checks identity, MIDI input/output and stereo output, disarmed audio/MIDI behavior at 44.1/48/96 kHz, and state retrieval/restore. This is a binary loading/contract smoke test, not a test of armed MIDI routing in a third-party host.
- Native processor tests from G4.7/G4.8 still exercise armed host-clock generated MIDI, profile and curve data, stop/restart, project recall, closed editor, and release behavior.
- Mac AU bundle test verifies component registration metadata and executable presence only. AU instantiation, third-party routing and Standalone device behavior require physical validation. All existing tracker/SUB-10 tests remain mandatory.

## Physical approval checklist (not yet executed)
Use standard build artifacts from the same commit, not the experimental hybrid preview:
1. Mac ARM64: Logic Pro AU and Bitwig VST3. Windows x64: Bitwig VST3 or another supported VST3 host. Confirm plugin scan/instantiation and observable MIDI-out routing to a separate instrument (host-dependent).
2. Open the Piano Roll, arm a known draft with notes, curve and explicit sampler-compatible keyswitch profile; verify output on a MIDI monitor, no events while disarmed, the expected pitches and velocities, and channel-wide bend/CC.
3. At 44.1, 48 and 96 kHz, try short/long buffers, tempo change, start, stop, seek, loop, open/close/reopen editor. Confirm no stuck notes and no unintended pitch or CC state.
4. Save/reopen the host project. Confirm profile and curves are recovered and playback remains disarmed until intentionally re-armed.
5. Record host/version, architecture, sample rate, buffer size, observed results and relevant MIDI captures. No acoustic/performed-DI or physical qualification claimed by CI.

G4.3 acoustic JSON profile import and real played DI corpus admission remain separate; no vendor compatibility claims. MAIN is unchanged.
