#include "../Source/BassToneEngine.h"
#include "../Source/BassSoundEngine.h"
#include <iostream>
#include <fstream>
#include <filesystem>
#include <iterator>
#include <vector>
#include <limits>
using namespace liberty::bass;
using namespace liberty::bass::tone;
int main(int argc,char** argv){
    if(argc!=2)return 1;
    std::ifstream f(std::filesystem::path(argv[1])/"ms_0_28_0_0.wav",std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(f),{}};
    const auto sample=Sample::wav(bytes.data(),bytes.size());
    if(!sample.pcm)return 2;
    bool ok=true;int checks=0;
    auto check=[&](const char* n,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<n<<"\n";};
    for(int p=0;p<5;++p){auto s=Settings::preset(p);check("preset round-trip",Settings::unpack(s.pack()).pack()==s.pack());}
    auto malformed=Settings::unpack(~std::uint64_t(0));check("bounded corrupted state",malformed.amp==2&&malformed.cab==3&&malformed.value[output]==100);
    auto rms=[](double rate,Settings s,double hz,double level){
        tone::Engine e;e.reset(rate);e.set(s);double power=0;int n=int(rate*.45);
        for(int i=0;i<n;++i){double x=e.next(float(level*std::sin(6.283185307179586*hz*i/rate)));if(i>=n/2)power+=x*x;}
        return std::sqrt(power/(n-n/2));
    };
    for(double rate:{44100.,48000.,96000.,192000.}){
        tone::Engine e;e.reset(rate);
        bool exact=true;for(int i=0;i<10000;++i){float x=sample.at(i);exact&=e.next(x)==x;}
        check("DI bypass is bit-identical",exact);
        std::array<std::vector<float>,5> renders;
        for(int p=0;p<5;++p){
            e.reset(rate);e.set(Settings::preset(p));
            double power=0;bool finite=true;
            const int n=int(rate*.3);
            renders[p].reserve(n);
            for(int i=0;i<n;++i){double pos=i*double(sample.rate)/rate;auto ix=std::size_t(pos);float x=sample.at(ix)+(sample.at(ix+1)-sample.at(ix))*float(pos-ix);
                float y=e.next(x*.22f);finite&=std::isfinite(y)&&std::abs(y)<=.98f;power+=y*y;renders[p].push_back(y);}
            check("real bass preset audible and bounded",finite&&power>.00001);
            bool silent=true;for(int i=0;i<int(rate*.15);++i){float y=e.next(0);if(i>rate*.12)silent&=y==0;}
            check("finite filter tail",silent);
        }
        for(int i=0;i<5;++i)for(int j=0;j<i;++j){
            double difference=0;for(std::size_t k=0;k<renders[i].size();++k)difference+=std::abs(renders[i][k]-renders[j][k]);
            check("distinct preset response on real DI",difference>.001);
        }
        Settings s;s.enabled=true;s.value[blend]=100;s.value[drive]=0;
        auto raw=s;s.cab=1;check("cabinet attenuates high band",rms(rate,s,7000,.08)<rms(rate,raw,7000,.08)*.6);
        s=raw;s.value[compression]=100;check("compressor reduces sustained level",rms(rate,s,80,.5)<rms(rate,raw,80,.5)*.8);
        s=raw;s.value[bass]=100;check("bass control boosts low band",rms(rate,s,55,.05)>rms(rate,raw,55,.05)*1.5);
        s=raw;s.value[treble]=100;check("treble boosts high band",rms(rate,s,4000,.05)>rms(rate,raw,4000,.05)*1.5);
        s=raw;s.value[blend]=0;check("100 percent DI blend stays neutral",std::abs(rms(rate,s,110,.05)-.05/std::sqrt(2.))<.001);
        e.reset(rate);e.set(Settings::preset(4));for(int i=0;i<int(rate*.15);++i)e.next(.1f);
        e.set(Settings{});float prev=e.next(.1f);bool smooth=true;
        for(int i=0;i<int(rate*.22);++i){float y=e.next(.1f);smooth&=std::abs(y-prev)<.01f;prev=y;}
        check("smoothed bypass returns exact DI",smooth&&e.next(.1f)==.1f);
        e.reset(rate);e.set(Settings::preset(4));
        check("nonfinite input sanitized",std::isfinite(e.next(std::numeric_limits<float>::quiet_NaN())));
    }
    std::cout<<"G5.8 "<<checks<<" tone and recorded-source checks "<<(ok?"PASS":"FAIL")<<"\n";return ok?0:2;
}
