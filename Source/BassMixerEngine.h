#pragma once
#include "BassToneEngine.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace liberty::bass::mixer {
enum Route : int { off, beforeAmp, afterAmp, parallel };
struct Settings {
    std::array<int,3> level{80,80,80},pan{50,50,50};
    unsigned mute=0,solo=0;
    int master=80,route=0,fx=0;
    constexpr std::uint64_t pack()const noexcept {
        std::uint64_t w=0;
        for(int i=0;i<3;++i){
            w|=std::uint64_t(std::clamp(level[i],0,100))<<(7*i);
            w|=std::uint64_t(std::clamp(pan[i],0,100))<<(21+7*i);
        }
        return w|(std::uint64_t(mute&7)<<42)|(std::uint64_t(solo&7)<<45)|
            (std::uint64_t(std::clamp(master,0,100))<<48)|(std::uint64_t(std::clamp(route,0,3))<<55)|
            (std::uint64_t(std::clamp(fx,0,100))<<57);
    }
    static constexpr Settings unpack(std::uint64_t w)noexcept{
        Settings s;
        for(int i=0;i<3;++i){s.level[i]=std::min(100,int((w>>(7*i))&127));s.pan[i]=std::min(100,int((w>>(21+7*i))&127));}
        s.mute=unsigned((w>>42)&7);s.solo=unsigned((w>>45)&7);
        s.master=std::min(100,int((w>>48)&127));s.route=int((w>>55)&3);s.fx=std::min(100,int((w>>57)&127));return s;
    }
    static constexpr Settings preset(int i)noexcept{
        Settings s;
        switch(i){
            case 1:s.route=afterAmp;s.fx=12;s.master=76;break;
            case 2:s.route=beforeAmp;s.fx=18;s.master=74;break;
            case 3:s.route=parallel;s.fx=10;s.master=77;break;
            case 4:s.route=afterAmp;s.fx=24;s.master=70;break;
            default:break;
        }
        return s;
    }
};
struct Stereo{float l=0,r=0;};
// Three independent generator buses, stereo balance and short feed-forward room reflections.
// No allocations or feedback in the audio path; route changes are smoothed.
class Engine {
    struct Gain {float l=1,r=1;};
    struct Reflections {
        static constexpr unsigned size=16384;
        std::array<float,size> l{},r{};
        unsigned pos=0,d1=576,d2=1104;
        void reset(double rate)noexcept{l.fill(0);r.fill(0);pos=0;d1=unsigned(rate*.012);d2=unsigned(rate*.023);}
        Stereo next(Stereo x)noexcept{
            const unsigned a=(pos+size-d1)%size,b=(pos+size-d2)%size;
            Stereo y{.58f*r[a]+.42f*l[b],.58f*l[b]+.42f*r[a]};
            l[pos]=x.l;r[pos]=x.r;pos=(pos+1)%size;return y;
        }
    };
    std::array<Gain,3> current{},target{};
    std::array<float,3> peak{};
    std::array<float,4> route{},routeTarget{};
    Reflections pre,post;
    tone::Engine ampL,ampR;
    float slew=.001f,master=1,masterTarget=1,fx=0,fxTarget=0;
    std::uint64_t key=~std::uint64_t(0);
    unsigned silent=0,tailStart=4320,tailEnd=5520;
    static void smooth(float& x,float y,float a)noexcept{const float next=x+(y-x)*a;x=(next==x||std::abs(next-y)<1e-6f)?y:next;}
public:
    void reset(double sr,Settings initial={})noexcept{
        const double rate=std::isfinite(sr)&&sr>=8000&&sr<=384000?sr:48000;
        slew=float(1.-std::exp(-1./(.012*rate)));pre.reset(rate);post.reset(rate);
        // Longest pinned release is <1.358 s, delayed by 25 ms. Leave
        // a 115 ms post-generator budget within the locked 1.5 s host tail.
        silent=0;tailStart=unsigned(rate*.090);tailEnd=unsigned(rate*.115);
        ampL.reset(rate);ampR.reset(rate);key=~std::uint64_t(0);set(initial,tone::Settings{});
        current=target;route=routeTarget;master=masterTarget;fx=fxTarget;peak={};
    }
    void set(Settings s,tone::Settings t)noexcept{
        ampL.set(t);ampR.set(t);
        const auto w=s.pack();if(w==key)return;key=w;s=Settings::unpack(w);
        for(int i=0;i<3;++i){
            const float g=(s.mute&(1u<<i))||(s.solo&&!(s.solo&(1u<<i)))?0.f:s.level[i]/80.f;
            const float p=(s.pan[i]-50)/50.f;
            target[i]={g*(1.f-std::max(0.f,p)),g*(1.f+std::min(0.f,p))};
        }
        masterTarget=s.master/80.f;fxTarget=s.fx/100.f;routeTarget={};routeTarget[s.route]=1.f;
    }
    void beginBlock()noexcept{peak={};}
    Stereo strip(int source,float sample)noexcept{
        if(source<0||source>=3)return {};
        if(!std::isfinite(sample))sample=0;
        auto& c=current[source];const auto& t=target[source];
        smooth(c.l,t.l,slew);smooth(c.r,t.r,slew);
        Stereo y{sample*c.l,sample*c.r};
        peak[source]=std::max(peak[source],std::max(std::abs(y.l),std::abs(y.r)));return y;
    }
    float meter(int i)const noexcept{return i>=0&&i<3?peak[i]:0.f;}
    Stereo finish(Stereo dry)noexcept{
        if(!std::isfinite(dry.l))dry.l=0;
        if(!std::isfinite(dry.r))dry.r=0;
        for(int i=0;i<4;++i)smooth(route[i],routeTarget[i],slew);
        smooth(fx,fxTarget,slew);smooth(master,masterTarget,slew);
        if(dry.l==0.f&&dry.r==0.f){if(silent<tailEnd)++silent;}else silent=0;
        const float tail=silent<=tailStart?1.f:float(tailEnd-silent)/float(tailEnd-tailStart);
        const auto room=pre.next(dry);
        const float a=fx*route[beforeAmp],b=fx*route[afterAmp],c=fx*route[parallel];
        Stereo signal{ampL.next(dry.l+a*room.l),ampR.next(dry.r+a*room.r)};
        const auto wet=post.next(signal);
        return {std::clamp((signal.l+b*wet.l+c*room.l)*master*tail,-.98f,.98f),
                std::clamp((signal.r+b*wet.r+c*room.r)*master*tail,-.98f,.98f)};
    }
};
}
