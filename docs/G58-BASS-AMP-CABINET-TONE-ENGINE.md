# G5.8 — Professional Bass Amp, Cabinet & Tone Engine

Baseline: G5.7 commit eb46306d535122dd3c5de18958f9e4c586c3e467, workflow 51076553880 (four successful jobs).

- Post-sampler processing only: direct DI, clean, tube-style and driven amp responses, cabinet off / 1x15 / 4x10 / 8x10, three-band tone, compression, drive, output and parallel DI mix.
- Five factory tone presets; native mixer and effects panels share the persisted settings. Existing projects default to unmodified direct DI.
- Amp and cabinet responses are original analytic models, not captured hardware impulse responses or a claim of hardware equivalence.
- The sample library, tracker DSP, SUB-10 and MIDI reference remain unchanged. No new sample assets or branch.
- Local native tone QA: 118 checks including a repository G5.2 recorded DI WAV, output bounds, response differences, compression, controls, transition smoothing and direct DI identity.
- CI additionally exercises preset controls, host/preview/clip render agreement, state persistence and existing regressions on macOS and Windows. These plugin/CI results are pending at implementation time.
- Physical DAW, hardware and human listening qualification are not claimed.
