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
    for(int i=4000;i<18000;++i){
        double x=s.at(std::size_t(i)),y=s.at(std::size_t(i+lag));
        xy+=x*y;xx+=x*x;yy+=y*y;
    }
    return xx>0&&yy>0?xy/std::sqrt(xx*yy):0;
}
static bool match(Engine& e,const Sample& s,int velocity,int note,int root,double rate,bool single,int count=4000){
    double diff=0,power=0;const double step=double(s.rate)/rate*std::exp2((note-root)/12.);
    const float gain=single?float(velocity)/127.f:.65f+.35f*float(velocity)/127.f;
    for(int i=0;i<count;++i){
        const float actual=e.next();if(!std::isfinite(actual))return false;
        if(i>int(rate*.004)){
            double pos=i*step;auto j=std::size_t(pos);double x=s.at(j)+(s.at(j+1)-s.at(j))*(pos-j);
            double expected=x*gain*.22f;
            diff+=std::abs(actual-expected);power+=std::abs(expected);
        }
    }
    return power>0.001&&diff/power<0.0002;
}
int main(int argc,char** argv){
    if(argc!=2)return 1;
    auto dir=std::filesystem::path(argv[1]);Bank bank;
    std::array<std::vector<std::uint8_t>,68> storage;
    bool ok=true;int checks=0;std::size_t n=0;
    auto check=[&](const std::string& tag,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<tag<<"\n";};
    check("incomplete matrix",!bank.sealPerformance());
    for(int id:Bank::perfIds)for(int root=28;root<=64;++root)if(Bank::perfHasRoot(id,root))
      for(int l=0;l<Bank::perfLayers(id);++l)for(int rr=0;rr<Bank::perfTakes(id);++rr){
        auto name=id==19?("mute_"+std::to_string(root)+"_"+std::to_string(l)+"_"+std::to_string(rr)+".wav"):
            ("perf_"+std::to_string(id)+"_"+std::to_string(root)+".wav");
        auto& bytes=storage[n++];std::ifstream in(dir/name,std::ios::binary);bytes.assign(std::istreambuf_iterator<char>(in),{});
        auto s=Sample::wav(bytes.data(),bytes.size());
        bool valid=s.pcm&&s.width==2&&s.rate==44100&&s.frames>44100;
        check(name+" native 16-bit PCM",valid&&bank.putPerformance(id,root,l,rr,s));
        if(valid){
            const int lag=int(std::lround(s.rate/(440.*std::exp2((root-69)/12.))));
            double best=-1,half=-1;
            for(int d=-std::max(1,lag/50);d<=std::max(1,lag/50);++d){
                best=std::max(best,corr(s,lag+d));half=std::max(half,corr(s,lag/2+d));
            }
            check(name+" actual acoustic pitch",best>.7&&best>half+.03);
        }
    }
    check("68 samples",n==68&&bank.sealPerformance());
    if(!ok)return 2;
    for(int id:Bank::perfIds)for(int root=28;root<=64;++root)if(Bank::perfHasRoot(id,root)){
        Engine e(bank);e.reset(44100);
        const bool single=Bank::perfTakes(id)==1;
        for(int layer=0;layer<Bank::perfLayers(id);++layer){
            int velocity=id==19?(layer==0?42:layer==1?85:127):100,r=0;
            const auto* a=bank.selectPerformance(id,root,velocity,0,r);
            const auto* b=bank.selectPerformance(id,root,velocity,1,r);
            check("selected root and honest take count",a&&b&&r==root&&(single?a->pcm==b->pcm:a->pcm!=b->pcm));
            for(unsigned seq=0;seq<3;++seq){
                e.event(0xb0,120,0);e.noteOnArt(0,root,velocity,id);
                check("decoded recording identity",match(e,seq%2?*b:*a,velocity,root,root,44100,single));
            }
            e.event(0xb0,120,0);e.noteOnArt(1,root,velocity,id);
            check("independent MIDI channel",match(e,*a,velocity,root,root,44100,single));e.event(0xb1,120,0);
        }
        e.reset(48000);
        int selected=0;const auto* a=bank.selectPerformance(id,root,100,0,selected);
        e.setArticulation(id);e.event(0x90,root,100);
        check("48 kHz playback and host routing",selected==root&&match(e,*a,100,root,root,48000,single));
        e.event(0x80,root,0);for(int i=0;i<4800;++i)e.next();check("note-off release",!e.active());
    }
    for(int v:{1,42,43,85,86,127})check("mute velocity layers",Bank::perfLayer(19,v)==(v<=42?0:v<=85?1:2));
    for(int note=28;note<=64;++note){
        int root=0;const auto* mute=bank.selectPerformance(19,note,100,0,root);
        check("muted chromatic coverage",mute&&std::abs(note-root)<=3);
        check("palm mute shares source, not a counted additional recording",bank.selectPerformance(4,note,100,0,root)==mute);
    }
    int r=0;
    check("slap range limited",bank.selectPerformance(2,43,100,0,r)!=nullptr&&!bank.selectPerformance(2,44,100,0,r));
    check("pop range limited",bank.selectPerformance(3,32,100,0,r)!=nullptr&&!bank.selectPerformance(3,31,100,0,r)&&!bank.selectPerformance(3,60,100,0,r));
    check("no fake dead note recording",!bank.selectPerformance(6,40,100,0,r));
    const auto* mute=bank.selectPerformance(19,40,100,0,r);
    Bank partial;check("partial mute insert",partial.putPerformance(19,40,2,0,*mute));
    check("incomplete bank not usable",!partial.sealPerformance()&&!partial.selectPerformance(19,40,100,0,r));
    check("16-bit malformed alignment rejected",!Sample::wav(storage[0].data(),10).pcm);
    std::cout<<"G5.4 "<<checks<<" recorded performance checks "<<(ok?"PASS":"FAIL")<<"\n";return ok?0:2;
}
