#include "../Source/BassSoundEngine.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
#include <string>
using namespace liberty::bass;
int main(int argc,char** argv){
    if(argc!=2)return 1;
    Bank bank;std::array<std::vector<std::uint8_t>,96> data;
    int count=0,checks=0;bool ok=true;
    auto check=[&](const std::string& tag,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<tag<<"\n";};
    for(int t=0;t<2;++t)for(int root:Bank::roots)for(int l=0;l<Bank::layers(Touch(t));++l)for(int rr=0;rr<2;++rr){
        auto path=std::filesystem::path(argv[1])/("ms_"+std::to_string(t)+"_"+std::to_string(root)+"_"+std::to_string(l)+"_"+std::to_string(rr)+".wav");
        auto& b=data[std::size_t(count++)];std::ifstream f(path,std::ios::binary);b.assign(std::istreambuf_iterator<char>(f),{});
        auto s=Sample::wav(b.data(),b.size());check("real source "+path.filename().string(),bank.putMulti(Touch(t),root,l,rr,s));
    }
    check("96 real takes ready",bank.sealMulti()&&count==96);if(!ok)return 2;
    auto advance=[](Engine& e,int n){double energy=0;for(int i=0;i<n;++i){double x=e.next();if(!std::isfinite(x))return -1.;energy+=x*x;}return energy;};
    struct Case{int art,from,to;double duration;};
    for(double rate:{44100.,48000.,96000.,192000.})for(auto c:{Case{7,38,41,.012},Case{8,38,35,.012},Case{9,38,43,.022},Case{9,38,34,.022},Case{10,38,45,.098},Case{11,38,31,.098},Case{12,38,44,.18},Case{13,38,32,.045}}){
        Engine e(bank),host(bank),preview(bank);e.reset(rate);host.reset(rate);preview.reset(rate);
        e.noteOnArt(0,c.from,100,0);host.setArticulation(0);host.event(0x90,c.from,100);preview.audition(0,c.from,100,0,int(rate));
        const int lead=int(rate*.10);int root=0;const auto& source=bank.select(Touch::finger,c.from,100,0,root);
        double pos=lead*double(source.rate)/rate*std::exp2((c.from-root)/12.);
        bool same=true;
        for(int i=0;i<lead;++i){auto x=e.next();same&=x==host.next()&&x==preview.next();}
        check("host preview clip lead",same);
        e.noteOnArt(0,c.to,60,c.art);host.setArticulation(c.art);host.event(0x90,c.to,60);preview.audition(0,c.to,60,c.art,int(rate));
        // A delayed old note-off must not terminate the destination.
        e.noteOff(0,c.from);host.event(0x80,c.from,0);
        const int ramp=int(rate*c.duration);double diff=0,power=0;same=true;
        for(int i=0;i<ramp+int(rate*.04);++i){
            const auto idx=std::size_t(pos);const double frac=pos-idx;
            const double expected=(source.at(idx)+(source.at(idx+1)-source.at(idx))*frac)*(.65f+.35f*100.f/127.f)*.22f;
            const double actual=e.next();const auto h=host.next();const auto p=preview.next();same&=actual==h&&actual==p;
            diff+=std::abs(expected-actual);power+=std::abs(expected);
            const double pitch=c.from+(c.to-c.from)*std::min(1.,double(i+1)/ramp);
            pos+=double(source.rate)/rate*std::exp2((pitch-root)/12.);
        }
        check("source PCM phase and pitch ramp "+std::to_string(c.art),power>.01&&diff/power<.0002);
        check("host / preview / clip transition exact",same);
        e.noteOff(0,c.to);advance(e,int(rate*.09));check("destination note off",!e.active());
    }
    // Boundary cases compare against a real ordinary attack (not a silent failure).
    auto fallback=[&](int from,int to,int art,int gap,int otherChannel,bool chord,bool releaseAll){
        Engine a(bank),b(bank);a.reset(48000);b.reset(48000);
        for(auto* e:{&a,&b}){e->noteOnArt(0,from,100,0);if(chord)e->noteOnArt(0,40,90,0);advance(*e,4800);
            if(gap>=0){e->noteOff(0,from);advance(*e,gap);}if(releaseAll)e->releaseAll();}
        a.noteOnArt(otherChannel,to,100,art);b.noteOnArt(otherChannel,to,100,0);
        bool same=true;for(int i=0;i<2400;++i)same&=a.next()==b.next();return same;
    };
    check("wrong hammer direction",fallback(38,35,7,-1,0,false,false));
    check("wrong pull direction",fallback(38,41,8,-1,0,false,false));
    check("wrong ascending slide direction",fallback(38,35,10,-1,0,false,false));
    check("wrong descending slide direction",fallback(38,41,11,-1,0,false,false));
    check("hammer interval limit",fallback(38,44,7,-1,0,false,false));
    check("large interval",fallback(38,52,9,-1,0,false,false));
    check("same pitch reattack",fallback(38,38,9,-1,0,false,false));
    check("channel isolation",fallback(38,41,7,-1,1,false,false));
    check("polyphonic ambiguity",fallback(38,41,7,-1,0,true,false));
    check("gap expired",fallback(38,41,7,1300,0,false,false));
    check("transport release blocks reuse",fallback(38,41,7,-1,0,false,true));
    check("short gap reuses recording",!fallback(38,41,7,100,0,false,false));
    {
        Engine a(bank),b(bank);a.reset(48000);b.reset(48000);
        for(auto* e:{&a,&b}){e->noteOnArt(0,38,100,0);advance(*e,4800);e->noteOnArt(0,42,100,12);advance(*e,1000);}
        a.event(0xe0,127,127);check("pitch bend preserved during slide",a.next()==b.next()&&advance(a,2048)!=advance(b,2048));
        a.event(0xb0,64,127);a.noteOff(0,42);advance(a,4800);check("sustain destination",a.active());
        a.event(0xb0,64,0);advance(a,4800);check("pedal up",!a.active());
        b.event(0xb0,120,0);check("panic",!b.active()&&advance(b,64)==0);
        b.noteOnArt(0,38,100,0);advance(b,4800);b.noteOnArt(0,42,100,9,960);advance(b,6000);check("preview automatic release",!b.active());
    }
    std::cout<<"G5.5 "<<checks<<" recorded-source transition checks "<<(ok?"PASS":"FAIL")<<"\n";
    return ok?0:2;
}
