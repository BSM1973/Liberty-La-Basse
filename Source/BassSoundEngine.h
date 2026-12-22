#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace liberty::bass {
enum class Touch : unsigned { finger, pick };
struct Sample {
    const std::uint8_t* pcm=nullptr; std::size_t frames=0; unsigned rate=0; unsigned width=3;
    float at(std::size_t i) const noexcept {
        if(i>=frames)return 0;
        const auto* p=pcm+width*i;
        if(width==2){
            const auto u=unsigned(p[0])|(unsigned(p[1])<<8);
            return float(int(u&0x7fff)-int(u&0x8000))/32768.0f;
        }
        const auto u=std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16);
        return float(int(u&0x7fffff)-int(u&0x800000))/8388608.0f;
    }
    static Sample wav(const void* data,std::size_t size) noexcept {
        if(!data||size<12)return {};
        const auto* b=static_cast<const std::uint8_t*>(data);
        auto u16=[](const std::uint8_t* p){return unsigned(p[0])|(unsigned(p[1])<<8);};
        auto u32=[](const std::uint8_t* p){return std::uint32_t(p[0])|(std::uint32_t(p[1])<<8)|(std::uint32_t(p[2])<<16)|(std::uint32_t(p[3])<<24);};
        if(std::memcmp(b,"RIFF",4)||std::memcmp(b+8,"WAVE",4)||u32(b+4)>size-8)return {};
        size=std::size_t(u32(b+4))+8;
        unsigned rate=0,width=0; const std::uint8_t* pcm=nullptr;std::size_t bytes=0;
        for(std::size_t i=12;i+8<=size;){
            auto n=std::size_t(u32(b+i+4));auto body=i+8;
            if(n>size-body)return {};
            if(!std::memcmp(b+i,"fmt ",4)){
                if(n<16||u16(b+body+2)!=1)return {};
                const auto bits=u16(b+body+14);
                if((bits!=16&&bits!=24)||u16(b+body+12)!=bits/8)return {};
                width=bits/8;
                const auto format=u16(b+body);
                static constexpr std::uint8_t pcmGuid[]={1,0,0,0,0,0,16,0,128,0,0,170,0,56,155,113};
                if(format!=1&&(format!=65534||n<40||u16(b+body+16)<22||u16(b+body+18)!=bits||std::memcmp(b+body+24,pcmGuid,16)))return {};
                rate=u32(b+body+4);
            }else if(!std::memcmp(b+i,"data",4)){pcm=b+body;bytes=n;}
            i=body+n+(n&1);
        }
        if(!pcm||!width||bytes%width||bytes/width<2||rate<8000||rate>192000)return {};
        return {pcm,bytes/width,rate,width};
    }
};
class Bank {
    std::array<std::array<Sample,13>,2> samples{};
    using Takes=std::array<Sample,2>;
    using Layers=std::array<Takes,4>;
    std::array<std::array<Layers,8>,2> multi{};
    bool multiReady=false;
    using ArtLayers=std::array<Takes,2>;
    std::array<std::array<ArtLayers,8>,3> articulation{};
    bool artReady=false;
    using PerfLayers=std::array<Takes,3>;
    std::array<std::array<PerfLayers,37>,3> performance{};
    bool perfReady=false;
    Sample harmonic{};
    std::array<std::array<Sample,5>,2> noises{};
    bool noisesReady=false;
public:
    inline static constexpr std::array<int,8> roots{28,33,38,43,47,53,58,63};
    // Native piano articulation IDs. Unsupported articulations use the normal bank.
    inline static constexpr std::array<int,3> artIds{5,18,20};
    static constexpr int artIndex(int id)noexcept{return id==5?0:id==18?1:id==20?2:-1;}
    static constexpr int artLayers(int id)noexcept{return id==5?2:(artIndex(id)>=0?1:0);}
    static constexpr int artLayer(int id,int velocity)noexcept{return id==5&&velocity>=64?1:0;}
    bool putArt(int id,int root,int layer,int rr,Sample s)noexcept{
        int a=artIndex(id),r=rootIndex(root);
        if(a<0||roots[std::size_t(r)]!=root||layer<0||layer>=artLayers(id)||rr<0||rr>=2||!s.pcm||s.frames<2)return false;
        articulation[std::size_t(a)][std::size_t(r)][std::size_t(layer)][std::size_t(rr)]=s;
        artReady=false;return true;
    }
    bool sealArt()noexcept{
        for(auto id:artIds)for(const auto& r:articulation[std::size_t(artIndex(id))])
            for(int l=0;l<artLayers(id);++l)for(const auto& sample:r[std::size_t(l)])
                if(!sample.pcm){artReady=false;return false;}
        artReady=true;return true;
    }
    bool articulationReady()const noexcept{return artReady;}
    const Sample* selectArt(int id,int note,int velocity,unsigned rr,int& root)const noexcept{
        int a=artIndex(id);if(!artReady||a<0)return nullptr;
        int r=rootIndex(note);root=roots[std::size_t(r)];
        return &articulation[std::size_t(a)][std::size_t(r)][std::size_t(artLayer(id,velocity))][rr%2];
    }
    // Contextual releases use the same authentic takes, with their own RR.
    // Require both takes for this root; explicit articulations still seal the full matrix.
    const Sample* selectRelease(int note,unsigned rr)const noexcept{
        const auto& takes=articulation[std::size_t(artIndex(20))][std::size_t(rootIndex(note))][0];
        return takes[0].pcm&&takes[1].pcm?&takes[rr%2]:nullptr;
    }
    // Distinct recorded techniques. Slap/pop have only one original take
    // per note; muted playing has three velocity layers and two takes.
    inline static constexpr std::array<int,3> perfIds{2,3,19};
    static constexpr int perfIndex(int id)noexcept{return id==2?0:id==3?1:(id==4||id==19)?2:-1;}
    static constexpr int perfLayers(int id)noexcept{return perfIndex(id)==2?3:perfIndex(id)>=0?1:0;}
    static constexpr int perfTakes(int id)noexcept{return perfIndex(id)==2?2:perfIndex(id)>=0?1:0;}
    static constexpr int perfLayer(int id,int v)noexcept{return perfIndex(id)==2?(v<=42?0:v<=85?1:2):0;}
    static constexpr bool perfHasRoot(int id,int root)noexcept{
        return id==2?(root>=28&&root<=37):id==3?(root>=38&&root<=53):
            (id==4||id==19)&&(root>=28&&root<=64&&(root-28)%6==0);
    }
    static int perfRoot(int id,int note)noexcept{
        if(perfIndex(id)<0||note<28||note>64)return -1;
        int best=-1;
        for(int r=28;r<=64;++r)if(perfHasRoot(id,r)&&(best<0||std::abs(note-r)<std::abs(note-best)))best=r;
        // Don't radically transpose the naturally limited thumb/pop range.
        return best>=0&&std::abs(note-best)<=6?best:-1;
    }
    bool putPerformance(int id,int root,int layer,int rr,Sample sample)noexcept{
        int a=perfIndex(id);
        if(a<0||!perfHasRoot(id,root)||layer<0||layer>=perfLayers(id)||rr<0||rr>=perfTakes(id)||!sample.pcm||sample.frames<2)return false;
        performance[std::size_t(a)][std::size_t(root-28)][std::size_t(layer)][std::size_t(rr)]=sample;
        perfReady=false;return true;
    }
    bool sealPerformance()noexcept{
        for(auto id:perfIds)for(int r=28;r<=64;++r)if(perfHasRoot(id,r))
            for(int l=0;l<perfLayers(id);++l)for(int rr=0;rr<perfTakes(id);++rr)
                if(!performance[std::size_t(perfIndex(id))][std::size_t(r-28)][std::size_t(l)][std::size_t(rr)].pcm){perfReady=false;return false;}
        perfReady=true;return true;
    }
    bool performanceReady()const noexcept{return perfReady;}
    const Sample* selectPerformance(int id,int note,int velocity,unsigned rr,int& root)const noexcept{
        int a=perfIndex(id),r=perfRoot(id,note);
        if(!perfReady||a<0||r<0)return nullptr;
        root=r;return &performance[std::size_t(a)][std::size_t(r-28)][std::size_t(perfLayer(id,velocity))][rr%unsigned(perfTakes(id))];
    }
    static constexpr bool harmonicRange(int note)noexcept{return note>=54&&note<=64;}
    bool putHarmonic(Sample sample)noexcept{
        if(!sample.pcm||sample.frames<2)return false;
        harmonic=sample;return true;
    }
    bool harmonicReady()const noexcept{return harmonic.pcm!=nullptr;}
    const Sample* selectHarmonic(int note,int& root)const noexcept{
        if(!harmonicReady()||!harmonicRange(note))return nullptr;
        root=60;return &harmonic;
    }
    // 0: muted string contact, 1: finger movement (source labels).
    bool putNoise(int kind,int rr,Sample sample)noexcept{
        if(kind<0||kind>1||rr<0||rr>=5||!sample.pcm||sample.frames<2)return false;
        noises[std::size_t(kind)][std::size_t(rr)]=sample;noisesReady=false;return true;
    }
    bool sealNoise()noexcept{
        for(auto& group:noises)for(auto& sample:group)if(!sample.pcm){noisesReady=false;return false;}
        noisesReady=true;return true;
    }
    bool noiseReady()const noexcept{return noisesReady;}
    const Sample* selectNoise(int kind,unsigned rr)const noexcept{
        if(!noisesReady||kind<0||kind>1)return nullptr;
        return &noises[std::size_t(kind)][rr%5];
    }
    static constexpr int layers(Touch t)noexcept{return t==Touch::finger?4:2;}
    static constexpr int layerFor(Touch t,int v)noexcept{
        return t==Touch::finger?(v<=31?0:v<=63?1:v<=95?2:3):(v<=63?0:1);
    }
    static int rootIndex(int note)noexcept{
        int best=0;
        for(int i=1;i<int(roots.size());++i)
            if(std::abs(note-roots[std::size_t(i)])<std::abs(note-roots[std::size_t(best)]))best=i;
        return best;
    }
    bool putMulti(Touch t,int root,int layer,int rr,Sample s)noexcept{
        const int i=rootIndex(root);
        if(roots[std::size_t(i)]!=root||layer<0||layer>=layers(t)||rr<0||rr>=2||!s.pcm||s.frames<2)return false;
        multi[unsigned(t)][std::size_t(i)][std::size_t(layer)][std::size_t(rr)]=s;
        multiReady=false;
        return true;
    }
    bool sealMulti()noexcept{
        for(unsigned t=0;t<2;++t)for(const auto& r:multi[t])
            for(int l=0;l<(t?2:4);++l)for(const auto& s:r[std::size_t(l)])
                if(!s.pcm){multiReady=false;return false;}
        multiReady=true;return true;
    }
    bool multisampleReady()const noexcept{return multiReady;}
    const Sample& select(Touch t,int note,int velocity,unsigned rr,int& root)const noexcept{
        if(!multiReady)return get(t,note,root);
        const int i=rootIndex(note);root=roots[std::size_t(i)];
        return multi[unsigned(t)][std::size_t(i)][std::size_t(layerFor(t,velocity))][rr%2];
    }
    bool put(Touch touch,int root,Sample s) noexcept {
        if(root<28||root>(touch==Touch::pick?40:39)||!s.pcm||s.frames<2)return false;
        samples[unsigned(touch)][std::size_t(root-28)]=s;return true;
    }
    bool complete()const noexcept {
        for(unsigned t=0;t<2;++t)for(unsigned i=0;i<12+t;++i)
            if(!samples[t][i].pcm)return false;
        return true;
    }
    const Sample& get(Touch touch,int note,int& root)const noexcept {
        root=std::clamp(note,28,touch==Touch::pick?40:39);
        return samples[unsigned(touch)][std::size_t(root-28)];
    }
};
// Each instance has independent fixed-size voices. Sample memory is immutable
// and is owned by the embedded factory data; no loading, allocation or locking
// occurs inside note dispatch or rendering.
class Engine {
    struct Voice { const Sample* sample=nullptr; int note=0,channel=0,root=0;
        double pos=0,step=0;float level=0,velocity=0;bool release=false,held=false;
        int autoOff=0;std::uint64_t age=0;bool noise=false;
        bool transitionSource=false; int gap=-1;
        double glidePitch=0,glideFrom=0;int glideLength=0,glideElapsed=0;
        int expressiveArt=-1;unsigned expressionAge=0;
        double autoPitch=0,vibratoPhase=0,vibratoDepth=0;
        bool autoBendDisabled=false;
        bool releaseEligible=false;int pendingRelease=-1;unsigned playedFrames=0;
    };
    struct Channel { int bend=8192,range=2,rpnMsb=127,rpnLsb=127,modulation=-1;float expression=1;bool sustain=false; };
    const Bank& bank; std::array<Voice,12> voices{};std::array<Channel,16> channels{};
    std::array<std::array<std::array<std::array<unsigned,4>,8>,2>,16> roundRobin{};
    std::array<std::array<std::array<std::array<unsigned,2>,8>,3>,16> articulationRR{};
    std::array<std::array<std::array<unsigned,3>,37>,16> mutedRR{};
    struct NoiseVoice {const Sample* sample=nullptr; int channel=0;double pos=0,step=0;float gain=0;std::uint64_t age=0;};
    std::array<NoiseVoice,8> noiseVoices{};
    std::array<std::array<unsigned,2>,16> noiseRR{};
    std::array<std::array<unsigned,8>,16> releaseRR{};
    std::array<int,16> recentNote{},recentGap{};
    float stringMix=0,fretMix=0;
    double rate=48000;std::uint64_t clock=0; Touch touch=Touch::finger;int selectedArt=-1;
    double step(const Voice& v)const noexcept {
        auto& c=channels[std::size_t(v.channel)];
        if(v.noise)return double(v.sample->rate)/rate;
        return (double(v.sample->rate)/rate)*std::exp2((v.glidePitch-v.root+v.autoPitch+(c.bend-8192)*c.range/8192.0)/12.0);
    }
    void bend(int ch)noexcept{for(auto& v:voices)if(v.sample&&v.channel==ch)v.step=step(v);}
    // Expressive replay of recorded samples. Explicit MIDI pitch-wheel input
    // takes priority over the automatic bend gesture; CC1 controls vibrato.
    void advanceExpression(Voice& v)noexcept{
        if(v.expressiveArt!=15&&v.expressiveArt!=16)return;
        auto& c=channels[std::size_t(v.channel)];
        if(v.expressionAge<400000000u)++v.expressionAge;
        const double seconds=double(v.expressionAge)/rate;
        if(v.expressiveArt==15){
            const double fade=std::clamp((seconds-.08)/.16,0.,1.);
            const double target=(c.modulation<0?.32:.60*c.modulation/127.)*fade;
            const double slew=1./(rate*.020);
            v.vibratoDepth+=std::clamp(target-v.vibratoDepth,-slew,slew);
            v.vibratoPhase+=6.283185307179586*5.2/rate;
            if(v.vibratoPhase>=6.283185307179586)v.vibratoPhase-=6.283185307179586;
            v.autoPitch=std::sin(v.vibratoPhase)*v.vibratoDepth;
        }else if(v.autoBendDisabled){
            v.autoPitch=std::max(0.,v.autoPitch-2./(rate*.020));
        }else{
            const double t=std::clamp((seconds-.04)/.18,0.,1.);
            v.autoPitch=2.*t*t*(3.-2.*t);
        }
        v.step=step(v);
    }
    void startNoise(const Sample* s,int ch,float gain)noexcept{
        if(!s||!s->pcm||gain<=0)return;
        auto* v=&noiseVoices[0];
        for(auto& candidate:noiseVoices){if(!candidate.sample){v=&candidate;break;}if(candidate.age<v->age)v=&candidate;}
        *v={s,ch,0,double(s->rate)/rate,gain,++clock};
    }
    void contact(int ch,int kind,float gain)noexcept{
        if(gain<=0||!bank.noiseReady())return;
        auto& rr=noiseRR[std::size_t(ch)][std::size_t(kind)];
        startNoise(bank.selectNoise(kind,rr),ch,gain);rr=(rr+1)%5;
    }
    void beginRelease(Voice& v)noexcept{
        if(v.release)return;
        v.release=true;
        if(!v.releaseEligible||v.playedFrames<unsigned(rate*.020))return;
        if(stringMix>0&&bank.selectRelease(v.note,0))v.pendingRelease=std::max(1,int(rate*.025));
        const auto ch=std::size_t(v.channel);
        for(const auto& other:voices)if(&other!=&v&&other.sample&&other.channel==v.channel&&
            (other.held||(other.gap>=0&&other.gap<=int(rate*.025)))){
            recentGap[ch]=-1;return;
        }
        recentNote[ch]=v.note;recentGap[ch]=0;
    }
    void contextAttack(int ch,int note,int id,int velocity)noexcept{
        if(id==5||id==6||id==20||id==21)return;
        int previous=-1,heldCount=0;
        for(auto& v:voices)if(v.sample&&v.channel==ch&&v.held){
            ++heldCount;if(v.releaseEligible&&v.playedFrames>=unsigned(rate*.020))previous=v.note;
        }
        const auto c=std::size_t(ch);
        if(heldCount==0&&recentGap[c]>=0&&recentGap[c]<=int(rate*.120))previous=recentNote[c];
        const float strength=.5f+.5f*float(velocity)/127.f;
        if(heldCount<=1&&previous>=0){
            if(previous==note)contact(ch,0,.25f*stringMix*strength);
            else if(!heldCount&&std::abs(note-previous)>=5)contact(ch,1,1.3f*fretMix*strength);
        }
        recentGap[c]=-1;
    }
    // Explicit monophonic transitions only: preserve the recorded waveform
    // and envelope, with a bounded pitch ramp instead of a new attack.
    bool tryTransition(int ch,int note,int id,int autoOff)noexcept{
        if(!isTransition(id))return false;
        Voice* source=nullptr; int heldCount=0;
        for(auto& v:voices)if(v.sample&&v.channel==ch&&v.held){
            ++heldCount;source=&v;
        }
        if(heldCount>1)return false;
        if(!source){
            for(auto& v:voices)if(v.sample&&v.channel==ch&&v.transitionSource&&v.gap>=0&&v.gap<=int(rate*.025)){
                if(source)return false;
                source=&v;
            }
        }
        if(!source||!source->transitionSource||source->level<.20f)return false;
        auto& v=*source;
        const int interval=note-v.note;
        if(!interval||std::abs(interval)>12||std::abs(note-v.root)>12)return false;
        if((id==7||id==10)&&interval<0)return false;
        if((id==8||id==11)&&interval>0)return false;
        if((id==7||id==8)&&std::abs(interval)>5)return false;
        const double seconds=id==7||id==8?.012:id==9?.022:id==12?.18:id==13?.045:
            std::clamp(.035+.009*std::abs(interval),.045,.14);
        const int samples=std::max(1,int(rate*seconds));
        // Ensure enough actual sampled tail for the entire ramp and a short
        // destination sustain, taking current bend into account.
        const auto& c=channels[std::size_t(ch)];
        const double maxStep=double(v.sample->rate)/rate*std::exp2(
            (std::max(v.glidePitch,double(note))-v.root+(c.bend-8192)*c.range/8192.)/12.);
        if(double(v.sample->frames-1)-v.pos<maxStep*(samples+rate*.04))return false;
        if(id>=10&&std::abs(interval)>=3)contact(ch,1,1.3f*fretMix*v.velocity);
        v.pendingRelease=-1;recentGap[std::size_t(ch)]=-1;
        v.glideFrom=v.glidePitch;v.glideLength=samples;v.glideElapsed=0;
        v.note=note;v.held=true;v.release=false;v.gap=-1;
        v.autoOff=autoOff;v.age=++clock;
        return true;
    }
public:
    static constexpr bool isTransition(int id)noexcept{return id>=7&&id<=13;}
    explicit Engine(const Bank& b):bank(b){}
    void reset(double sr)noexcept{
        rate=std::isfinite(sr)&&sr>=8000&&sr<=384000?sr:48000;
        voices={};channels={};roundRobin={};articulationRR={};mutedRR={};
        noiseVoices={};noiseRR={};releaseRR={};recentNote.fill(-1);recentGap.fill(-1);clock=0;selectedArt=-1;
    }
    void setNoiseMix(float strings,float frets)noexcept{
        stringMix=std::isfinite(strings)?std::clamp(strings,0.f,1.f):0.f;
        fretMix=std::isfinite(frets)?std::clamp(frets,0.f,1.f):0.f;
    }
    void clearNoise()noexcept{
        noiseVoices={};recentGap.fill(-1);
        for(auto& v:voices)v.pendingRelease=-1;
    }
    void setTouch(Touch t)noexcept{touch=t;selectedArt=-1;}
    void setArticulation(int id)noexcept{selectedArt=id;}
    void noteOn(int ch,int note,int velocity,int autoOff=0)noexcept{
        if(ch<0||ch>=16||note<28||note>64||velocity<1||velocity>127)return;
        noteOnArt(ch,note,velocity,selectedArt,autoOff);
    }
    void noteOnArt(int ch,int note,int velocity,int id,int autoOff=0)noexcept{
        if(ch<0||ch>=16||note<28||note>64||velocity<1||velocity>127)return;
        if(tryTransition(ch,note,id,autoOff))return;
        contextAttack(ch,note,id,velocity);
        int root=note;const Sample* sample=nullptr;bool noise=false;
        bool recordedPerformance=false, singleTake=false;
        const auto r=std::size_t(Bank::rootIndex(note));
        const int pr=Bank::perfRoot(id,note);
        if(id==21&&bank.noiseReady()){
            auto& rr=noiseRR[std::size_t(ch)][1];
            sample=bank.selectNoise(1,rr);rr=(rr+1)%5;noise=true;singleTake=true;
        }
        if(id==14){
            sample=bank.selectHarmonic(note,root);
            singleTake=sample!=nullptr;
        }
        if(!sample&&bank.performanceReady()&&pr>=0){
            unsigned rr=0;
            if(Bank::perfIndex(id)==2){
                auto& counter=mutedRR[std::size_t(ch)][std::size_t(pr-28)][std::size_t(Bank::perfLayer(id,velocity))];
                rr=counter;counter=(counter+1)%2;
            }
            sample=bank.selectPerformance(id,note,velocity,rr,root);
            recordedPerformance=sample!=nullptr;singleTake=Bank::perfTakes(id)==1;
        }
        if(!sample&&bank.articulationReady()&&Bank::artIndex(id)>=0){
            auto& rr=articulationRR[std::size_t(ch)][std::size_t(Bank::artIndex(id))][r][std::size_t(Bank::artLayer(id,velocity))];
            sample=bank.selectArt(id,note,velocity,rr,root);rr=(rr+1)%2;noise=id==5||id==20;
        }else if(!sample){
            const Touch effective=id==1?Touch::pick:id==0?Touch::finger:touch;
            auto& rr=roundRobin[std::size_t(ch)][unsigned(effective)][r][std::size_t(Bank::layerFor(effective,velocity))];
            sample=&bank.select(effective,note,velocity,rr,root);if(!sample->pcm)return;rr=(rr+1)%2;
        }
        if(!sample||!sample->pcm)return;
        // A reattack releases the previous voice instead of resetting its tail.
        for(auto& v:voices)if(v.sample&&v.channel==ch&&v.note==note){v.release=true;v.held=false;v.transitionSource=false;v.gap=-1;v.pendingRelease=-1;}
        auto* v=&voices[0];
        for(auto& candidate:voices){
            if(!candidate.sample){v=&candidate;break;}
            if((candidate.release&&!v->release)||(candidate.release==v->release&&candidate.age<v->age))v=&candidate;
        }
        *v={sample,note,ch,root,0,0,0,((!singleTake&&(recordedPerformance||bank.multisampleReady()||(bank.articulationReady()&&Bank::artIndex(id)>=0)))?0.65f+0.35f*float(velocity)/127.0f:float(velocity)/127.0f),false,true,autoOff,++clock,noise};
        v->glidePitch=note;
        v->releaseEligible=!noise&&id!=6&&id!=21;
        if(id==21&&noise)v->velocity*=3.f; // quiet original finger-movement take

        v->expressiveArt=(id==15||id==16)?id:-1;
        v->autoBendDisabled=channels[std::size_t(ch)].bend!=8192;
        v->transitionSource=(id==-1||id==0||id==1||isTransition(id));
        v->step=step(*v);
    }
    void audition(int ch,int note,int velocity,int id,int autoOff)noexcept{
        if(ch<0||ch>=16||note<28||note>64||velocity<1||velocity>127)return;
        if(tryTransition(ch,note,id,autoOff))return;
        contextAttack(ch,note,id,velocity);
        for(auto& v:voices)if(v.sample){v.held=false;v.release=true;v.transitionSource=false;v.gap=-1;v.pendingRelease=-1;}
        recentGap.fill(-1);noteOnArt(ch,note,velocity,id,autoOff);
    }
    void noteOff(int ch,int note)noexcept{
        if(ch<0||ch>=16)return;
        for(auto& v:voices)if(v.sample&&v.channel==ch&&v.note==note&&v.held){v.held=false;v.gap=0;if(!v.noise&&!channels[std::size_t(ch)].sustain)beginRelease(v);}
    }
    void event(unsigned status,unsigned a,unsigned b)noexcept{
        if(a>127||b>127)return;
        int ch=int(status&15);auto& c=channels[std::size_t(ch)];
        switch(status&0xf0){
        case 0x90: if(b)noteOn(ch,int(a),int(b));else noteOff(ch,int(a));break;
        case 0x80: noteOff(ch,int(a));break;
        case 0xe0:
            c.bend=int(a+128*b);
            for(auto& v:voices)if(v.sample&&v.channel==ch&&v.expressiveArt==16)v.autoBendDisabled=true;
            bend(ch);break;
        case 0xb0:
            if(a==1)c.modulation=int(b);
            else if(a==11)c.expression=float(b)/127.0f;
            else if(a==101)c.rpnMsb=int(b);
            else if(a==100)c.rpnLsb=int(b);
            else if(a==6&&c.rpnMsb==0&&c.rpnLsb==0){c.range=std::clamp(int(b),0,24);bend(ch);}
            else if(a==64){c.sustain=b>=64;if(!c.sustain)for(auto& v:voices)if(v.sample&&v.channel==ch&&!v.held&&!v.noise)beginRelease(v);}
            else if(a==120){for(auto& v:voices)if(v.channel==ch)v={};for(auto& v:noiseVoices)if(v.channel==ch)v={};recentGap[std::size_t(ch)]=-1;}
            else if(a==123){c.sustain=false;for(auto& v:voices)if(v.sample&&v.channel==ch){v.held=false;v.release=true;v.transitionSource=false;v.gap=-1;v.pendingRelease=-1;}for(auto& v:noiseVoices)if(v.channel==ch)v={};recentGap[std::size_t(ch)]=-1;}
            break;
        default: break;
        }
    }
    float next()noexcept{
        float output=0;
        const float attack=float(1.0/(rate*0.003)),release=float(1.0/(rate*0.080));
        for(auto& gap:recentGap)if(gap>=0){if(gap>=int(rate*.120))gap=-1;else ++gap;}
        for(auto& v:voices)if(v.sample){
            if(v.playedFrames<400000000u)++v.playedFrames;
            if(v.autoOff>0&&--v.autoOff==0){beginRelease(v);v.held=false;v.gap=0;}
            if(v.pendingRelease>0&&--v.pendingRelease==0){
                if(stringMix>0){
                    auto& rr=releaseRR[std::size_t(v.channel)][std::size_t(Bank::rootIndex(v.note))];
                    const auto* sample=bank.selectRelease(v.note,rr);
                    startNoise(sample,v.channel,.60f*stringMix*v.velocity);rr=(rr+1)%2;
                }
                v.pendingRelease=-1;
            }
            if(v.gap>=0){if(v.gap>int(rate*.025))v.gap=-1;else ++v.gap;}
            if(v.glideElapsed<v.glideLength){
                ++v.glideElapsed;
                v.glidePitch=v.glideFrom+(v.note-v.glideFrom)*double(v.glideElapsed)/v.glideLength;
                v.step=step(v);
            }
            advanceExpression(v);
            if(v.release)v.level=std::max(0.0f,v.level-release);else v.level=std::min(1.0f,v.level+attack);
            if((v.release&&v.level<=0)||v.pos>=double(v.sample->frames-1)){v={};continue;}
            const auto idx=std::size_t(v.pos);const float f=float(v.pos-double(idx));
            const float x=v.sample->at(idx)+(v.sample->at(idx+1)-v.sample->at(idx))*f;
            // Small end fade avoids clicks if a sustained recording ends.
            const float end=std::clamp(float((double(v.sample->frames-1)-v.pos)/std::max(1.0,v.step*rate*.010)),0.0f,1.0f);
            output+=x*v.level*v.velocity*channels[std::size_t(v.channel)].expression*end*.22f;
            v.pos+=v.step;
        }
        for(auto& v:noiseVoices)if(v.sample){
            if(v.pos>=double(v.sample->frames-1)){v={};continue;}
            const auto idx=std::size_t(v.pos);const float f=float(v.pos-double(idx));
            const float x=v.sample->at(idx)+(v.sample->at(idx+1)-v.sample->at(idx))*f;
            const float fade=std::clamp(float(v.pos/(v.sample->rate*.002)),0.f,1.f)*
                std::clamp(float((double(v.sample->frames-1)-v.pos)/(v.sample->rate*.010)),0.f,1.f);
            output+=x*fade*v.gain*channels[std::size_t(v.channel)].expression*.22f;
            v.pos+=v.step;
        }
        return output;
    }
    void releaseAll()noexcept{clearNoise();for(auto& v:voices)if(v.sample){v.held=false;v.release=true;v.transitionSource=false;v.gap=-1;}}
    bool active()const noexcept{return std::any_of(voices.begin(),voices.end(),[](auto& v){return v.sample!=nullptr;})||std::any_of(noiseVoices.begin(),noiseVoices.end(),[](auto& v){return v.sample!=nullptr;});}
};
}
