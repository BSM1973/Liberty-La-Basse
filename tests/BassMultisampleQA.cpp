#include "../Source/BassSoundEngine.h"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
using namespace liberty::bass;
static double corr(const Sample& s,int lag){
    double xy=0,xx=0,yy=0;
    for(int i=4000;i<20000;++i){
        double x=s.at(std::size_t(i)),y=s.at(std::size_t(i+lag));
        xy+=x*y;xx+=x*x;yy+=y*y;
    }
    return xx>0&&yy>0?xy/std::sqrt(xx*yy):0;
}
static bool matches(Engine& e,const Sample& s,int velocity,int note,int root,double rate){
    double diff=0,power=0;const double step=double(s.rate)/rate*std::exp2((note-root)/12.);
    for(int i=0;i<8000;++i){
        const float actual=e.next();
        if(i>int(rate*.004)){
            const double pos=i*step;const auto j=std::size_t(pos);
            const double x=s.at(j)+(s.at(j+1)-s.at(j))*(pos-j);
            const double expected=x*(.65f+.35f*float(velocity)/127.f)*.22f;
            diff+=std::abs(actual-expected);power+=std::abs(expected);
        }
    }
    return power>0.01&&diff/power<0.0001;
}
int main(int argc,char** argv){
    if(argc!=2)return 1;
    const auto dir=std::filesystem::path(argv[1]);
    std::array<std::vector<std::uint8_t>,96> storage;
    Bank bank;bool ok=true;std::size_t n=0;int checks=0;
    auto check=[&](const std::string& tag,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<tag<<"\n";};
    check("incomplete bank refused",!bank.sealMulti());
    for(unsigned t=0;t<2;++t){
        auto touch=Touch(t);
        for(int root:Bank::roots)for(int l=0;l<Bank::layers(touch);++l)for(int rr=0;rr<2;++rr){
            auto name="ms_"+std::to_string(t)+"_"+std::to_string(root)+"_"+std::to_string(l)+"_"+std::to_string(rr)+".wav";
            auto& bytes=storage[n++];std::ifstream in(dir/name,std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(in),{});
            auto s=Sample::wav(bytes.data(),bytes.size());
            bool valid=s.pcm&&s.rate==44100&&s.frames>44100;
            check(name+" format",valid&&bank.putMulti(touch,root,l,rr,s));
            if(valid){
                const double hz=440.*std::exp2((root-69)/12.);
                const int lag=int(std::lround(s.rate/hz));
                check(name+" acoustic root",corr(s,lag)>.75&&corr(s,lag)>corr(s,lag/2)+.04);
            }
        }
    }
    check("all 96 slots",n==96&&bank.sealMulti());
    if(!ok)return 2;
    for(unsigned t=0;t<2;++t){
        auto touch=Touch(t);
        for(int root:Bank::roots){
            Engine e(bank);e.reset(44100);e.setTouch(touch);
            for(int l=0;l<Bank::layers(touch);++l){
                const int v=t? (l?127:63) : (l==3?127:31+32*l);
                int r=0;const auto& a=bank.select(touch,root,v,0,r);
                const auto& b=bank.select(touch,root,v,1,r);
                check("distinct recordings",a.pcm!=b.pcm&&std::memcmp(a.pcm,b.pcm,3*std::min(a.frames,b.frames))!=0);
                for(unsigned seq=0;seq<3;++seq){
                    e.event(0xb0,120,0);e.noteOn(0,root,v);
                    check("RR playback identity",matches(e,seq%2?b:a,v,root,root,44100));
                }
                e.event(0xb0,120,0);e.noteOn(1,root,v);
                check("independent MIDI channel",matches(e,a,v,root,root,44100));
                e.event(0xb1,120,0);
            }
            e.reset(48000);
            const int v=100, note=root+1;int selected=0;
            const auto& a=bank.select(touch,note,v,0,selected);
            e.noteOn(0,24,v);e.noteOn(0,note,0);e.noteOn(0,note,v);
            check("nearest root and rate conversion",selected==root&&matches(e,a,v,note,root,48000));
        }
    }
    // Fail closed to the legacy bank when even one multisample slot is absent.
    { Bank incomplete;
      int r=0;const auto& source=bank.select(Touch::finger,28,127,0,r);
      check("legacy slot",incomplete.put(Touch::finger,28,source));
      check("partial multisample insertion",incomplete.putMulti(Touch::finger,28,0,0,source));
      check("partial matrix fallback",!incomplete.sealMulti()&&incomplete.select(Touch::finger,28,1,1,r).pcm==source.pcm);
    }
    { Engine a(bank),b(bank);a.reset(44100);b.reset(44100);int r=0;
      const auto& source=bank.select(Touch::finger,28,127,0,r);
      a.noteOn(0,28,127);check("instance A initial take",matches(a,source,127,28,28,44100));
      b.noteOn(0,28,127);check("instance B independent take",matches(b,source,127,28,28,44100));
      a.reset(44100);a.noteOn(0,28,127);check("reset deterministic take",matches(a,source,127,28,28,44100));
    }
    for(int v:{1,31,32,63,64,95,96,127}){
        check("velocity split finger",Bank::layerFor(Touch::finger,v)==(v<=31?0:v<=63?1:v<=95?2:3));
        check("velocity split pick",Bank::layerFor(Touch::pick,v)==(v<=63?0:1));
    }
    for(int note=28;note<=64;++note){int root=0;bank.select(Touch::finger,note,80,0,root);check("root distance",std::abs(root-note)<=3);}
    std::cout<<"G5.2 "<<checks<<" recorded multisample checks "<<(ok?"PASS":"FAIL")<<"\n";return ok?0:2;
}
