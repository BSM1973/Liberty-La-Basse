# G5.5 — legato, hammer-on, pull-off and slide sample engine

Baseline G5.4 4a0ddcc2dde56c5ecf8e1651636ae2692097128a, run 51023791159: both native platforms, articulation comparator and MIDI gold-master successful.

## Recorded-source transitions
Articulation IDs 7–13 (existing UI/MIDI metadata) now perform monophonic phase-continuous sample playback when an eligible source is held or was released within 25 ms. No second recorded onset, no oscillator, no new sample assets; the existing 253 real recordings remain unchanged. The source finger/pick take, velocity gain, envelope and playback position are retained. The target note transfers note-off ownership, and pitch bend/expression remain active. 

- Hammer-on (ascending) and pull-off (descending): max 5 semitones, 12 ms interpolation.
- Legato: 22 ms interpolation, ascending or descending.
- Directed slides: 45–140 ms depending on interval.
- Long/short slides: 180/45 ms, either direction.
- All transitions limited to 12 semitones from prior note and original sample root; require sufficient sample tail and a developed envelope. Ambiguous polyphony, wrong direction, repeated pitch, excessive interval, expired source, unsupported start technique, or isolated target uses the regular sampled attack instead. No automatic return to an earlier held note. No separately performed hammer/pull/slide transitions or qualification of playing realism claimed.
- Source may be reused across a short note-off gap; stale note-off for prior pitch does not terminate target. Transport/panic/reset clear eligibility; sustain, pitch bend and automatic preview release are preserved.
- Host MIDI, clip metadata and virtual keyboard use the same fixed-size engine. The UI distinguishes reconstructed transitions from dedicated recorded articulations. A single isolated preview is an ordinary sample.

## QA
Native test directly loads the 96 original G5.2 multisample WAVs and verifies source PCM phase and pitch trajectory against independently integrated expected playback at 44.1/48/96/192 kHz; tests all seven articulation IDs, directional limits, fallback, gaps, channel/voice isolation, note-off, pedal, bend, preview expiry and panic. 242 checks local. CI runs this alongside the existing G5.1–G5.4 suites, SUB-10, MIDI export/scheduler and native plugin checks on both platforms. No physical DAW or human performance qualification, notarization or release authorization.
