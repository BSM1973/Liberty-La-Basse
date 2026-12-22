#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace liberty::bass::tone {
enum Control : int { drive, bass, mid, treble, compression, blend, output, count };
struct Settings {
    bool enabled=false;
    int amp=0,cab=0;
    std::array<int,count> value{20,50,50,50,0,65,50};
    constexpr std::uint64_t pack()const noexcept{
        std::uint64_t p=(enabled?1u:0u)|(std::uint64_t(std::clamp(amp,0,2))<<1)|(std::uint64_t(std::clamp(cab,0,3))<<3);
        for(int i=0;i<count;++i)p|=std::uint64_t(std::clamp(value[std::size_t(i)],0,100))<<(5+7*i);
        return p;
    }
    static constexpr Settings unpack(std::uint64_t p)noexcept{
        Settings s;s.enabled=(p&1)!=0;s.amp=std::min(2,int((p>>1)&3));s.cab=int((p>>3)&3);
        for(int i=0;i<count;++i)s.value[std::size_t(i)]=std::min(100,int((p>>(5+7*i))&127));
        return s;
    }
    static constexpr Settings preset(int i)noexcept{
        switch(i){
        case 1:return {true,0,2,{24,56,55,59,25,70,50}};
        case 2:return {true,1,1,{42,65,44,40,38,78,50}};
        case 3:return {true,0,2,{15,58,43,72,48,55,50}};
        case 4:return {true,2,3,{74,52,67,61,35,83,45}};
        default:return {};
        }
    }
};
// Mono post-sampler channel strip. Original mathematical models, not measured
// cabinet IRs. All storage is fixed; parameters and modes are slewed.
class Engine {
    struct LP {double z=0;double next(double x,double a)noexcept{z+=(x-z)*a;if(std::abs(z)<1e-20)z=0;return z;}};
    struct Cabinet {LP high,low1,low2,body;};
    std::array<Cabinet,3> cabs{};
    std::array<double,3> aw{},ampTarget{};
    std::array<double,4> cw{},cabTarget{};
    std::array<double,count> current{},target{};
    LP eqLow,eqMid,dc;
    double rate=48000,slew=.001,envelope=0,wet=0,wetTarget=0,attack=0,release=0;
    double lowCoeff=0,midCoeff=0,dcCoeff=0;
    std::array<double,3> hp{},lp{},bodyCoeff{};
    unsigned silentFrames=0;
    std::uint64_t last=~std::uint64_t(0);
    static double coeff(double hz,double sr)noexcept{return 1.-std::exp(-6.283185307179586*std::min(hz,sr*.42)/sr);}
    static double db(double x)noexcept{return std::pow(10.,x/20.);}
    void clearFilters()noexcept{eqLow={};eqMid={};dc={};cabs={};envelope=0;}
public:
    void reset(double sr)noexcept{
        rate=std::isfinite(sr)&&sr>=8000&&sr<=384000?sr:48000;
        slew=1.-std::exp(-1./(.012*rate));attack=1.-std::exp(-1./(.008*rate));release=1.-std::exp(-1./(.115*rate));
        lowCoeff=coeff(160,rate);midCoeff=coeff(1450,rate);dcCoeff=coeff(22,rate);
        const double cut[3]={3100,5400,4300},high[3]={37,48,55},body[3]={125,210,165};
        for(int i=0;i<3;++i){hp[i]=coeff(high[i],rate);lp[i]=coeff(cut[i],rate);bodyCoeff[i]=coeff(body[i],rate);}
        clearFilters();silentFrames=0;last=~std::uint64_t(0);set(Settings{});current=target;aw=ampTarget;cw=cabTarget;wet=wetTarget;
    }
    void set(Settings s)noexcept{
        const auto key=s.pack();if(key==last)return;last=key;s=Settings::unpack(key);
        for(int i=0;i<count;++i)target[i]=double(s.value[i])/100.;
        // Smooth linear gains rather than calculating dB conversions per sample.
        for(int i:{bass,mid,treble})target[i]=db((target[i]-.5)*18.);
        target[output]=db((target[output]-.5)*24.);
        ampTarget={};ampTarget[std::size_t(s.amp)]=1.;
        cabTarget={};cabTarget[std::size_t(s.cab)]=1.;
        wetTarget=s.enabled?1.:0.;
    }
    float next(float input)noexcept{
        if(!std::isfinite(input))input=0;
        if(!wetTarget&&wet<1e-6){if(wet!=0){wet=0;clearFilters();}current=target;aw=ampTarget;cw=cabTarget;return input;}
        if(input==0.f){if(silentFrames<unsigned(rate*.12)+1)++silentFrames;}else silentFrames=0;
        wet+=(wetTarget-wet)*slew;
        for(int i=0;i<count;++i)current[i]+=(target[i]-current[i])*slew;
        for(int i=0;i<3;++i)aw[i]+=(ampTarget[i]-aw[i])*slew;
        for(int i=0;i<4;++i)cw[i]+=(cabTarget[i]-cw[i])*slew;
        if(silentFrames>=unsigned(rate*.12)){clearFilters();return 0.f;}
        const double x=input,absx=std::abs(x);
        envelope+=(absx-envelope)*(absx>envelope?attack:release);
        if(envelope<1e-20)envelope=0;
        const double amount=current[compression],threshold=.22-.15*amount;
        const double gain=1./(1.+amount*4.*std::max(0.,envelope/threshold-1.));
        const double compressed=x*gain;
        const double low=eqLow.next(compressed,lowCoeff),lowMid=eqMid.next(compressed,midCoeff);
        const double eq=low*current[bass]+(lowMid-low)*current[mid]+(compressed-lowMid)*current[treble];
        const double d=current[drive];
        const double clean=std::tanh(eq*(1.+d*1.5))/(1.+d*.75);
        const double tube=(std::tanh(eq*(1.4+d*3.2)+.18)-std::tanh(.18))*.76;
        const double grit=std::tanh(eq*(2.+d*6.))*.65;
        const double amp=aw[0]*clean+aw[1]*tube+aw[2]*grit;
        const double ac=amp-dc.next(amp,dcCoeff);
        double cabinet=cw[0]*ac;
        for(int i=0;i<3;++i){
            auto& c=cabs[std::size_t(i)];
            const double h=ac-c.high.next(ac,hp[i]);
            const double l=c.low2.next(c.low1.next(h,lp[i]),lp[i]);
            const double body=c.body.next(l,bodyCoeff[i]);
            cabinet+=cw[i+1]*(l+body*(i==0?.48:i==1?.12:.29));
        }
        const double mix=current[blend];
        const double processed=((1.-mix)*x+mix*cabinet)*current[output];
        const double tail=std::clamp((.12*rate-silentFrames)/(.03*rate),0.,1.);
        return float(std::clamp(x+(processed-x)*wet*tail,-.98,.98));
    }
};
}
