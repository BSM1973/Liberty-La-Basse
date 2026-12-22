# G5.3 — Advanced articulation sample engine

Baseline G5.2 commit 9eab0c63e97e24cb1ff9d7a0592bb8787be4b531, CI 50995391821: both platforms, cross-platform regression and MIDI gold-master jobs successful. Existing G5.1/G5.2 samples, G4.11 MIDI scheduler/export and tracker SUB-10 unchanged.

## Recorded sound
64 additional Karoryfer Black And Blue Basses original CC0 recordings, from pinned upstream commit 6e7d674cdb41be7a54dbccb15472401ad01099b9:
- ID 5, ghost: 8 roots × 2 real velocity layers (1–63, 64–127) × 2 real RR = 32.
- ID 18, staccato: 8 roots × 1 native layer × 2 RR = 16.
- ID 20, release noise: 8 roots × 1 native layer × 2 RR = 16.
- Acoustic MIDI roots 28,33,38,43,47,53,58,63 (upstream SFZ octave offset corrected as in G5.2). Ghost and release recordings are unpitched one-shot events at native playback rate (no bend); staccato follows pitch, bend, note-off and sustain. Explicit release-noise articulation plays on the corresponding MIDI note-on; automatic release-trigger overlays are not implemented.
- Original source Git blob and SHA-256, canonical WAV SHA-256 and exact PCM SHA-256 verified. Some original release WAV files include a zero padding byte within the data chunk length. Canonical RIFF serialization preserves the PCM frames exactly and fixes alignment. No synthesized, duplicated or processed mock recordings.
- 185 distinct source recordings across G5.1–G5.3, ~10.9 MB additional raw assets. Bank is embedded, immutable, no runtime downloads. All-or-nothing fallback to normal G5.2/G5.1 playback.
- Unsupported articulations (including slap, pop, dead note, palm mute, slides, hammer-on, pull-off) use regular playback, not mislabeled synthetic replacements. The main articulation panel reports when a dedicated recording is not yet available.

## Native routing
Host notes follow the selected instrument articulation. Virtual keyboard/fret preview encodes full 22-ID articulation selection. The Piano Roll publishes the per-note articulation ranges and existing MIDI Plan atomically in one fixed-size SPSC mailbox. Internal audio resolves the note range at the scheduled tick, including transport seek/chase; external MIDI bytes, event positions, custom keyswitch profile, export and scheduler remain unchanged. No new host keyswitch assignments are imposed. RR counters independent by channel/articulation/root/layer/engine instance; ghost/release one-shots naturally decay, panic/releaseAll reset or fade voices.

## QA
- Actual 64 recordings: format, completeness, layer selection, RR output identity, independent channels, unpitched noise ignores pitch bend, staccato playback, nearest root, 44.1/48 kHz, finite complete tails, fallback and atomic metadata routing with actual scheduler seek (286 local checks).
- G5.2 native 509-check real recording suite and three locked native MIDI tests rerun locally.
- CI additionally exercises the actual JUCE processor with host input, preview and live Piano Roll, comparing identical recorded audio outputs and MIDI routing; full builds and existing tests are required on macOS and Windows. No physical listening, human tracker qualification or release authorization.
