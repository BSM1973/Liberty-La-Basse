# GLOBAL SUB-10 master consolidation — PHASE plus fallback

Candidate implementation: 6c0b4552662993d99feb4fec1492a197c5be3a97

Run the validated phase-discontinuity pass before the existing acoustic-dip pass. The latter can only consider remaining eligible gaps. This is a separate comparison candidate.

## Acceptance

- Compare both platforms against COMBINED fec37752: 708/747 at 10 ms, 715 at 20 ms, 730 at 35 ms, 747 at 50 ms; no octave errors or unmatched events at 50 ms.
- Preserve 120/120 QUAD at 10 ms across four sample rates, 36/36 extended low register and descending low, >=56/60 articulation, >=35/36 low transition.
- Report all 236 case diagnostics; target 725/747 at 10 ms, with 734 as a case-level theoretical potential, not a measured result.
- Reject regressions; compare note timing, durations, negatives and baseline/default import invariants. No production enablement or main merge.
- Real performed DI recordings with independent annotations are required for later qualification. Controlled fixtures are not a certification.
