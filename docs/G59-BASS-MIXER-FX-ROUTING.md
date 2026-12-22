# G5.9 — Professional Bass Mixer, FX Routing & Factory Sound Presets

G5.8 baseline: 809aabd63c7a68222341b361d1b2de94ae69c43a; build 51092006507 passed macOS ARM64, Windows x64, articulation cross-platform and MIDI gold-master jobs.

- Three actual generator buses (host MIDI, piano-roll clip, preview), each with independent gain, stereo balance, mute, solo and peak meter. Master gain and meter.
- Stereo short feed-forward room reflections, with off / before amp / after amp / parallel dry-reflection routing, adjustable amount and smoothed transitions. This is an original modeled effect, not a measured room response.
- Five factory sound configurations recall both mixer routing and the G5.8 amp/tone preset from the mixer; the Effects tab retains independent tone presets. Project state stores a validated mixer array; missing/invalid arrays default to neutral routing.
- Neutral gain, center, no FX and DI bypass reproduce the existing default mono-to-stereo signal; no generator or tracker algorithm changes. Mute/solo affects audio only, not MIDI events.
- Native local mixer QA includes five sample rates (44.1–384 kHz), codec, stereo balance, mix, mute/solo, master, routing, bounded output and tails. Full plugin builds and native UI/host/persistence tests run in CI.
- No physical listening, real DAW or hardware qualification claimed.

## CI recovery (0.1.6.23)

Run 51111153677: both platforms compiled and passed all 86 mixer checks; the existing real VST3 host smoke failed solely on the declared 1.6 s tail versus the locked 1.5 s deadline. Restore the original declaration, preserve the smoke test unchanged, and fade post-generator output over 90–115 ms of dry silence. The longest pinned release WAV is bounded by 1.358 s (file size / 132300 bytes/s) plus 25 ms trigger delay. The new conservative synthetic release test exercises all four routes, maximum FX, driven amp and exact silence at 1.5 s across five sample rates. No tracker or SUB-10 edits.
