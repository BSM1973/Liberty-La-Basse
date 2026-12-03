"""Independent spectral octave diagnostic for known-pitch isolated PCM recordings.

This is not a ground-truth annotator. A lower odd harmonic supplies positive
evidence of the lower register; absent lower energy cannot exclude a missing
fundamental. Never change the native detector or timing labels from this alone.
"""
import cmath
import math
import statistics
import wave

def midi_hz(midi):
    return 440.0 * 2.0 ** ((midi - 69) / 12.0)

def spectrum(samples, rate):
    count = len(samples)
    if count < 128:
        return [], 0.0
    mean = sum(samples) / count
    values = [(v-mean)*(0.5-0.5*math.cos(2*math.pi*i/(count-1)))
              for i,v in enumerate(samples)]
    n = 1 << (2*count-1).bit_length()
    a = [complex(v) for v in values] + [0j]*(n-count)
    j = 0
    for i in range(1,n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j ^= bit
        if i < j:
            a[i],a[j] = a[j],a[i]
    length = 2
    while length <= n:
        step = cmath.exp(-2j*math.pi/length)
        half = length//2
        for start in range(0,n,length):
            w = 1+0j
            for k in range(start,start+half):
                x,y = a[k],a[k+half]*w
                a[k],a[k+half] = x+y,x-y
                w *= step
        length *= 2
    return [abs(v)**2 for v in a[:n//2+1]], rate/n

def window_evidence(samples, rate, nominal):
    powers, df = spectrum(samples, rate)
    if not powers:
        return {"status":"UNRESOLVED"}
    lo, hi = max(1,math.ceil(25/df)), min(len(powers)-2,math.floor(800/df))
    if hi <= lo:
        return {"status":"UNRESOLVED"}
    scale = max(powers[lo:hi+1])
    if scale <= 1e-12:
        return {"status":"UNRESOLVED"}
    low = midi_hz(nominal-12)
    high = midi_hz(nominal)
    def peak(freq):
        # Allow ±40 cents, plus spectral-bin resolution; require a local maximum.
        radius = max(1.5, freq*(2**(40/1200)-1))
        left = max(1,math.ceil((freq-radius)/df))
        right = min(len(powers)-2,math.floor((freq+radius)/df))
        if right < left:
            return None
        candidates = [i for i in range(left,right+1)
                      if powers[i] >= powers[i-1] and powers[i] >= powers[i+1]]
        if not candidates:
            return None
        i = max(candidates,key=lambda k:powers[k])
        relative = powers[i]/scale
        side = [powers[k] for k in range(max(1,i-20),min(len(powers)-1,i+21))
                if 8 <= abs(k-i) <= 20]
        noise = statistics.median(side) if side else 0
        if relative < 0.0004 or powers[i] < 8*max(noise,1e-15):
            return None
        # Interpolate log-power peak for reporting; not a tuning calibration.
        l,c,r = (math.log(max(powers[k],1e-30)) for k in (i-1,i,i+1))
        denom = l-2*c+r
        offset = max(-0.5,min(0.5,0.5*(l-r)/denom)) if denom < -1e-12 else 0.0
        return {"hz":(i+offset)*df,"relative_power":relative}
    odd = [{"harmonic":h,**p} for h in (1,3,5) if h*low < 800
           for p in [peak(h*low)] if p is not None]
    even = [{"harmonic":h,**p} for h in (1,2,3) if h*high < 800
            for p in [peak(h*high)] if p is not None]
    status = "LOWER_REGISTER_SUPPORTED" if odd else ("UPPER_ONLY_NOT_CONCLUSIVE" if even else "UNRESOLVED")
    return {"status":status,"odd_lower_harmonics":odd,"upper_harmonics":even,
            "lower_candidate_hz":low,"upper_candidate_hz":high}

def analyse_wave(path, nominal):
    with wave.open(str(path),"rb") as reader:
        channels,width,rate,frames = (reader.getnchannels(),reader.getsampwidth(),
                                      reader.getframerate(),reader.getnframes())
        if channels not in (1,2) or width not in (2,3,4) or rate < 8000:
            return {"status":"UNSUPPORTED_PCM","windows":[]}
        count = round(rate*0.65)
        step = max(1,round(rate/4000))
        result = []
        for start_seconds in (0.15,0.85,1.55):
            start = round(rate*start_seconds)
            if start+count > frames:
                continue
            reader.setpos(start)
            raw = reader.readframes(count)
            if len(raw) != count*width*channels:
                continue
            stride = width*channels
            data = [[int.from_bytes(raw[i+c*width:i+(c+1)*width],"little",signed=True)
                     for i in range(0,len(raw),stride)] for c in range(channels)]
            # Use highest-energy channel; no cancellation from stereo averaging.
            chosen = max(data,key=lambda d:sum(v*v for v in d))
            scale = float(1 << (width*8-1))
            down = [sum(chosen[i:i+step])/(step*scale)
                    for i in range(0,len(chosen)-step+1,step)]
            rms = math.sqrt(sum(v*v for v in down)/len(down))
            if rms < 0.0001:
                result.append({"start_ms":start_seconds*1000,"status":"UNRESOLVED"})
                continue
            result.append({"start_ms":start_seconds*1000,**window_evidence(down,rate/step,nominal)})
    lower = sum(w["status"]=="LOWER_REGISTER_SUPPORTED" for w in result)
    upper = sum(w["status"]=="UPPER_ONLY_NOT_CONCLUSIVE" for w in result)
    status = ("LOWER_REGISTER_SUPPORTED" if lower >= 2 else
              "UPPER_ONLY_NOT_CONCLUSIVE" if upper >= 2 and lower == 0 else "UNRESOLVED")
    return {"status":status,"windows":result,"lower_supported_windows":lower,
            "upper_only_windows":upper,"reference_midi_if_lower_supported":nominal-12 if status=="LOWER_REGISTER_SUPPORTED" else None}

def self_test():
    rate=4000
    def tone(parts):
        return [sum(a*math.sin(2*math.pi*f*i/rate) for f,a in parts) for i in range(2600)]
    f=midi_hz(28)
    cases=[(tone([(f,0.5)]),"LOWER_REGISTER_SUPPORTED"),
           (tone([(2*f,0.5)]),"UPPER_ONLY_NOT_CONCLUSIVE"),
           (tone([(2*f,0.5),(3*f,0.25)]),"LOWER_REGISTER_SUPPORTED"),
           ([0.0]*2600,"UNRESOLVED")]
    for signal,expected in cases:
        got=window_evidence(signal,rate,40)["status"]
        if got != expected:
            raise ValueError(f"spectral self-test: {got} != {expected}")
