#include "../Source/BassSoundEngine.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
#include <string>
using namespace liberty::bass;
static std::vector<std::uint8_t> read(const std::filesystem::path& p){
    std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};
}
static double correlation(const Sample& s,int lag){
    double xy=0,xx=0,yy=0;
    for(int i=3000;i<20000;++i){double x=s.at(i),y=s.at(i+lag);xy+=x*y;xx+=x*x;yy+=y*y;}
    return xx>0&&yy>0?xy/std::sqrt(xx*yy):0;
}
int main(int argc,char** argv){
    if(argc!=3)return 1;
    auto normalBytes=read(std::filesystem::path(argv[1])/"ms_0_28_0_0.wav");
    auto harmBytes=read(std::filesystem::path(argv[2])/"harmonic_60.wav");
    auto normal=Sample::wav(normalBytes.data(),normalBytes.size());
    auto harmonic=Sample::wav(harmBytes.data(),harmBytes.size());
    Bank bank;bool ok=true;int checks=0;
    auto check=[&](const std::string& tag,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<tag<<"\n";};
    check("original recording",normal.pcm&&normal.rate==44100&&bank.put(Touch::finger,28,normal));
    check("harmonic PCM16 mono",harmonic.pcm&&harmonic.width==2&&harmonic.rate==44100&&harmonic.frames==150059&&bank.putHarmonic(harmonic));
    check("acoustic C4 independently measured",correlation(harmonic,169)>.95&&correlation(harmonic,84)<-.9);
    if(!ok)return 2;
    for(int n=28;n<=64;++n){int root=0;auto* sample=bank.selectHarmonic(n,root);
        check("bounded harmonic range",Bank::harmonicRange(n)?sample&&sample->pcm==harmonic.pcm&&root==60:!sample);}
    auto advance=[](Engine& e,int n){double energy=0;for(int i=0;i<n;++i){double x=e.next();if(!std::isfinite(x))return -1.;energy+=x*x;}return energy;};
    for(double rate:{44100.,48000.,96000.,192000.}){
      for(int art:{14,15,16}){
        Engine e(bank),host(bank),preview(bank);e.reset(rate);host.reset(rate);preview.reset(rate);
        const int pitch=art==14?60:28;
        e.noteOnArt(0,pitch,100,art);host.setArticulation(art);host.event(0x90,pitch,100);preview.audition(0,pitch,100,art,int(rate));
        const Sample& source=art==14?harmonic:normal;
        double pos=0,depth=0,phase=0,diff=0,power=0;bool same=true;
        for(int i=0;i<int(rate*.36);++i){
            const auto idx=std::size_t(pos);const double frac=pos-idx;
            const double expected=(source.at(idx)+(source.at(idx+1)-source.at(idx))*frac)*(100.f/127.f)*.22f;
            const double a=e.next(),b=host.next(),c=preview.next();same&=a==b&&a==c;
            if(i>int(rate*.004)){diff+=std::abs(a-expected);power+=std::abs(expected);}
            const double t=double(i+1)/rate;double offset=0;
            if(art==15){
                const double goal=.32*std::clamp((t-.08)/.16,0.,1.);
                depth+=std::clamp(goal-depth,-1./(rate*.020),1./(rate*.020));
                phase=std::fmod(phase+2.*3.141592653589793*5.2/rate,2.*3.141592653589793);
                offset=std::sin(phase)*depth;
            }else if(art==16){
                const double u=std::clamp((t-.04)/.18,0.,1.);offset=2.*u*u*(3.-2.*u);
            }
            pos+=double(source.rate)/rate*std::exp2(offset/12.);
        }
        check("actual sample waveform / expressive trajectory",power>.01&&diff/power<.0002);
        check("host clip preview exact",same);
        e.noteOff(0,pitch);advance(e,int(rate*.09));check("note-off release",!e.active());
      }
      for(int note:{54,64}){
        Engine e(bank);e.reset(rate);e.noteOnArt(0,note,100,14);
        double pos=0,diff=0,power=0;
        for(int i=0;i<int(rate*.08);++i){auto idx=std::size_t(pos);double frac=pos-idx;
            double x=(harmonic.at(idx)+(harmonic.at(idx+1)-harmonic.at(idx))*frac)*(100.f/127.f)*.22f;
            double y=e.next();if(i>int(rate*.004)){diff+=std::abs(x-y);power+=std::abs(x);}
            pos+=double(harmonic.rate)/rate*std::exp2((note-60)/12.);
        }check("harmonic boundary pitch",power>.01&&diff/power<.0002);
      }
    }
    auto compare=[&](int aArt,int bArt,int cc,int value,int ch=0){
        Engine a(bank),b(bank);a.reset(48000);b.reset(48000);
        if(cc>=0)a.event(0xb0|ch,cc,value);
        a.noteOnArt(0,28,100,aArt);b.noteOnArt(0,28,100,bArt);
        bool same=true;for(int i=0;i<18000;++i){auto x=a.next(),y=b.next();same&=x==y;}return same;
    };
    check("CC1 zero suppresses internal vibrato",compare(15,0,1,0));
    check("CC1 full vibrato differs",!compare(15,0,1,127));
    check("CC1 does not modulate normal playing",compare(0,0,1,127));
    check("other-channel CC1 does not suppress vibrato",!compare(15,0,1,0,1));
    check("harmonic outside range ordinary fallback",compare(14,0,-1,0));
    {
        Engine a(bank),b(bank);a.reset(48000);b.reset(48000);
        for(auto* e:{&a,&b})e->event(0xe0,0,96);
        a.noteOnArt(0,28,100,16);b.noteOnArt(0,28,100,0);
        bool same=true;for(int i=0;i<18000;++i){auto x=a.next(),y=b.next();same&=x==y;}
        check("non-centred wheel overrides auto bend from onset",same);
        a.event(0xb0,120,0);check("panic",!a.active()&&advance(a,64)==0);
    }
    {
        Engine a(bank),b(bank);a.reset(48000);b.reset(48000);
        a.noteOnArt(0,28,100,16);b.noteOnArt(0,28,100,0);
        // Same initial delay; wheel at centre is still explicit authority.
        advance(a,1000);advance(b,1000);a.event(0xe0,0,64);
        bool same=true;for(int i=0;i<18000;++i){auto x=a.next(),y=b.next();same&=x==y;}
        check("wheel takeover before automatic ramp",same);
        a.reset(48000);a.noteOnArt(0,28,100,16,4800);advance(a,10000);check("automatic audition release",!a.active());
    }
    {
        Engine e(bank);e.reset(48000);e.noteOnArt(0,28,100,16);
        double pos=0,automatic=0,diff=0,power=0;
        constexpr int takeover=7200;
        for(int i=0;i<16000;++i){
            if(i==takeover)e.event(0xe0,0,96); // +1 semitone explicit wheel
            auto idx=std::size_t(pos);double frac=pos-idx;
            double expected=(normal.at(idx)+(normal.at(idx+1)-normal.at(idx))*frac)*(100.f/127.f)*.22f;
            double actual=e.next();if(i>200){diff+=std::abs(actual-expected);power+=std::abs(expected);}
            if(i<takeover){double t=std::clamp(((i+1)/48000.-.04)/.18,0.,1.);automatic=2.*t*t*(3.-2.*t);}
            else automatic=std::max(0.,automatic-2./(48000.*.020));
            pos+=double(normal.rate)/48000.*std::exp2((automatic+(i>=takeover?1.:0.))/12.);
        }
        check("wheel takeover during gesture releases automatic component",power>.01&&diff/power<.0002);
    }
    {
        // G5.5 phase continuation on unchanged source, then release destination.
        Engine e(bank);e.reset(48000);e.noteOnArt(0,28,100,0);
        advance(e,4800);e.noteOnArt(0,31,100,7);e.noteOff(0,28);
        check("G5.5 continued sample",advance(e,4800)>.001&&e.active());
        e.noteOff(0,31);advance(e,4800);check("G5.5 target release",!e.active());
    }
    std::cout<<"G5.6 "<<checks<<" recorded-source expression checks "<<(ok?"PASS":"FAIL")<<"\n";
    return ok?0:2;
}
