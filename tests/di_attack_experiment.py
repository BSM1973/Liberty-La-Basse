"""QA-only hypothesis for a brief sub-octave attack in isolated-note samples.

This is conditional on an independently supported sustained register and an
isolated-note corpus. Not a general phrase correction; no production settings
or native analysis results are changed.
"""
import copy

def compare_isolated(notes, supported_midi, scope):
    baseline=copy.deepcopy(notes)
    candidate=copy.deepcopy(notes)
    result=dict(baseline_segments=len(baseline),candidate_segments=len(candidate),
                changed=False,reason="NO_CANDIDATE",candidate_notes=candidate)
    if scope not in ("four_string_direct_isolated","five_string_electric_bass_isolated",
                     "bass_vi_isolated_not_modern_six_string"):
        result["reason"]="NOT_ISOLATED_SCOPE"
        return result
    if supported_midi is None or len(candidate)!=2:
        return result
    a,b=candidate
    short=a["end_ms"]-a["start_ms"]
    long=b["end_ms"]-b["start_ms"]
    if not (a["start_ms"]<=1 and 0<short<=60 and long>=max(400,10*short)
            and abs(a["end_ms"]-b["start_ms"])<=0.01
            and a["pitch"]+12==b["pitch"]==supported_midi
            and a.get("hint")==0 and b.get("hint")==0
            and a.get("velocity")==b.get("velocity")):
        return result
    # Compare only; preserve sustained note's pitch and original descriptors.
    # The provisional merged start is not a measured physical onset.
    merged=copy.deepcopy(b)
    merged["start_ms"]=a["start_ms"]
    result.update(candidate_segments=1,changed=True,
                  reason="ISOLATED_SUBOCTAVE_ATTACK_HYPOTHESIS",
                  candidate_notes=[merged])
    return result

def self_test():
    def n(a,b,p,velocity=38,hint=0):
        return dict(start_ms=a,end_ms=b,pitch=p,velocity=velocity,hint=hint)
    scope="bass_vi_isolated_not_modern_six_string"
    pair=[n(0,51.27,28),n(51.27,6383.54,40)]
    before=copy.deepcopy(pair)
    expected=compare_isolated(pair,40,scope)
    assert expected["changed"] and expected["candidate_segments"]==1
    assert expected["candidate_notes"][0]["pitch"]==40 and pair==before
    cases=[
        (pair,40,"annotated_phrase"),
        (pair,None,scope),
        (pair,52,scope),
        ([n(0,90,28),n(90,1200,40)],40,scope),
        ([n(0,50,28),n(60,1200,40)],40,scope),
        ([n(0,50,28,hint=1),n(50,1200,40)],40,scope),
        ([n(0,50,28),n(50,1200,40,velocity=50)],40,scope),
        ([n(0,50,40),n(50,1200,40)],40,scope),
        ([n(0,50,28),n(50,200,40)],40,scope),
        ([n(20,70,28),n(70,1200,40)],40,scope),
        ([n(0,50,28),n(50,1200,40),n(1200,1500,43)],40,scope),
    ]
    for notes,pitch,domain in cases:
        out=compare_isolated(notes,pitch,domain)
        assert not out["changed"] and out["candidate_notes"]==notes
    return 12
