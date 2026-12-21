# G4.6 — Advanced MIDI expression curves & automation engine

Base: G4.5, validated Mac ARM64 and Windows x64. Native editor, **Courbes MIDI** view. The existing note editor, articulation markers, exact grid timing and optional G4.5 velocity nuance are unchanged.

- Three manually editable, independent channel-1 automation lanes: 14-bit Pitch Bend, CC1 modulation and CC11 expression. Click the graph to insert a point, click near a point to select it, click at the same time with a different value to replace it, or use Supprimer point. Effacer les courbes clears all lanes.
- A full-clip timeline with measure divisions and a neutral reference. Linear interpolation at 120 SMF ticks (80 positions/quarter at 9600 PPQ, or 20 per sixteenth); no duplicate adjacent values are emitted. Neutral defaults are bend 8192, CC1 0, CC11 127. Non-empty lanes start at their defined value and return to neutral at the clip boundary. Empty lanes emit no messages.
- The pitch bend sensitivity button chooses ±2 or ±12 semitones. If a bend curve exists, channel 1 receives RPN 0,0 and data entry followed by RPN null before note-on. All bends are channel-wide, including polyphonic overlaps, not MPE. Instrument support for RPN/CC is host-dependent; no previous bend sensitivity is known or restored.
- Manual curves can shape slides and vibrato but do not claim acoustic recognition or reconstruct performed bends. Source notes, marker articulation IDs and the HD tracker are unmodified. At shared times note-off precedes automation, which precedes note-on.
- Curves are session-local, not serialized. They are guarded by exact draft notes, meter, capacity and linked clip identity. If the draft changes, MIDI export refuses while stale curves exist; clear them or restore the original draft. Project restore clears session-local curves. No curves transfer into the Song Track / clip state.
- G4.3 offline JSON profiles remain untouched; importing those profiles into the native editor, note-specific bend curves, curve persistence, real-time host MIDI output and physical DAW/sampler qualification are separate work. There is no auto-generated expressive data on acoustic notes.

## Tests

Existing PianoRollMidiExportRegression now verifies no-automation byte equivalence, deterministic RPN order, sampled bend/CC values, explicit neutral reset, note/marker preservation, invalid-point rejection, bounds and independent lanes. StyleNativeSnapshots checks the new view, pitch and CC point creation, JUCE MIDI parsing, stale draft refusal and clear-to-exact export at all three viewport widths. Mandatory interaction counts advanced by 18 to 1680 normal / 1926 hybrid. Existing G4.x and SUB-10 tests are preserved.
