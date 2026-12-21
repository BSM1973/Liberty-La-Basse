# G5.1 — Real recorded bass foundation (v0.1.6.15)

Baseline: G4.11 commit 51e7ccd716f4de02fb562a6485b33e26cd2b2969, run 50837377214. No MAIN changes. The G4.11 historical source lock is retained, and the two MIDI headers and the reference MIDI remain exactly unchanged. The processor now intentionally generates audio in addition to the pre-existing scheduler output; incoming MIDI is consumed as before rather than echoed to the host. The Audio Tracker / SUB-10 analysis code is unchanged.

## Factory recording rights and provenance

FreePats **Bass Guitar YR**, Andrea Biasior, Yamaha RBX electric bass, release 2019-09-30; original recordings and accompanying bank documentation identify CC0 1.0.
Source: https://freepats.zenvoid.org/ElectricGuitar/clean-electric-bass.html
Release: https://github.com/freepats/electric-bass-YR/releases/tag/2019-09-30
License: https://creativecommons.org/publicdomain/zero/1.0/

The two upstream archives are downloaded during configure (or reused from the build cache), validated against independently obtained SHA-256 digests, extracted and checked. Exactly 25 original 24-bit mono WAVs, 44.1 kHz: 12 finger roots (MIDI 28–39), 13 pick roots (28–40). A provenance manifest records original sample hashes; the upstream license/credits and recordings are embedded in all plugin executables, not fetched at runtime. CI archives the provenance manifest separately.

## Engine and limits

- Direct original PCM playback, fixed capacity 12 voices per independent host MIDI, scheduled clip, and short UI audition lane; no file reading or allocation in the new rendering path. Linear sample-rate/pitch interpolation, velocity gain, short attack and release, natural end fade, per-channel expression, sustain, pitch bend/RPN, all-notes/sound-off.
- Native host MIDI notes 28–64, virtual keyboard/fret clicks, and already-armed host-synchronized G4.11 clip output are rendered. MIDI keyswitches outside the playable range remain silent and MIDI output preserves the scheduler. The selected MIDI audio tone is finger or pick; other articulation selections currently fall back to finger. No claims of real slap/ghost/dead articulations.
- Upper notes are transposed from the nearest recorded roots. One original velocity layer, no round robin, no looped sustain. This is the first playable recorded factory bank, **not** a fully qualified premium multisample library. G5.2 expands mapping, velocity layers and round robin. Local playback of full grooves and Song Track without a host, FX/mixer/library/settings, and physical DAW/acoustic tests remain future work.

## Tests

Locally: run `python -m pip install py7zr==1.0.0`, then `python scripts/prepare_bass_factory.py --out /tmp/factory --cache /tmp/bass-cache`. Compile/run `g++ -std=c++20 -O2 tests/BassSoundEngineQA.cpp -o /tmp/bassqa && /tmp/bassqa /tmp/factory`. Verify original PCM identity after attack, all 25 recordings, malformed input, silence, real note energy, velocity, sustain, release, upper notes, pitch bend, panic and audition at 44.1, 48, 96, 192 kHz. Existing MIDI core tests remain, and the 75-scenario host matrix remains mandatory.

CI: both platform native builds; original recorded engine checks; VST3 binary host tests require audio after real MIDI input, sample-offset silence and release; native UI test requires complete embedded bank, audible G4.11 armed playback with unchanged MIDI, and an audible keyboard audition with no MIDI echo. Keep original G4.11 source lock in history and identical physical reference hash, with a separate G5.1 candidate artifact. Physical validation and commercial release remain unapproved.
