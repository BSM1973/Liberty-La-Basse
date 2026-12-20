# G4.5 — Professional Piano Roll Integration (native grid export)

Base: G4.4. This stage connects the native **ÉDITEUR** Piano Roll draft to a Standard MIDI File export, not to the real-time processor. It is not physical DI/human performance qualification.

- The existing editing, undo/redo, clip linkage, articulation lane and velocity lane remain the source of truth.
- **Exporter MIDI** exports a snapshot of the whole draft (not just the selection/visible viewport) with a native save dialog. It uses the linked clip tempo when valid, otherwise the global BPM, and the draft meter (4/4, 3/4, 6/8). Tempo is quarter-note BPM even in 6/8.
- Format 0, 9600 PPQ, channel 1, exact sixteenth-note grid, note-offs before note-ons at a shared tick, trailing silence through the clip boundary. Same-pitch overlaps are rejected rather than silently truncating notes. Different pitches may overlap.
- Each note has a marker `LIBERTY_ART=<native ID>;PITCH=<MIDI note>;LENGTH=<grid steps>;SOURCE_VEL=<velocity>`. IDs are the existing 0–21 native editor articulations. A receiving DAW may ignore markers; they are descriptive, not keyswitches or guaranteed sampler articulation playback.
- **Nuance MIDI** is off by default, session-local, and export-only. Explicit opt-in previews the deterministic output velocity in cyan in the velocity lane and varies finger/pick notes by at most ±6 MIDI units, bounded 1–127; all other articulations are unchanged. Existing source velocities, note positions, lengths and IDs are unchanged. Since the grid does not carry the full HD acoustic provenance, leave nuance disabled when fidelity to a transfer is required.
- The G4.2–G4.4 Python tools, their independent confidence/evidence/profile/humanization contracts and CI remain unchanged. This native export does not import their profile JSON, synthesize pitch-bend curves from labels, expose their HD timing, or create a live MIDI output. Those are separate remaining integration tasks. Physical DAW/file-chooser and independent performed DI validation remain pending.
- No changes to the DSP, tracker detectors, SUB-10, MAIN, or the project serialization schema.

## Tests

`PianoRollMidiExportRegression` checks the SMF bytes, note timing/order, tempo, meters, all 22 articulation IDs, bounded deterministic velocity variation, protected articulations, invalid note rejection and clip boundaries. `StyleNativeSnapshots` exercises the native controls at three existing viewport sizes, checks JUCE MIDI parsing, deterministic toggling and non-destructive restoration. Existing G4.x and SUB-10 tests stay in CI.
