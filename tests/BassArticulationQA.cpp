#include "../Source/BassSoundEngine.h"
#include "../Source/BassArticulationPlan.h"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
using namespace liberty::bass;
static bool match(Engine& e,const Sample& s,int velocity,int note,int root,double rate,bool noise,int count=2400){
    double error=0,power=0;
    const auto step=double(s.rate)/rate*(noise?1.0:std::exp2((note-root)/12.));
    for(int i=0;i<count;++i){
        double actual=e.next(),pos=double(i)*step;
        if(!std::isfinite(actual))return false;
        if(i>int(rate*.004)){
            auto index=std::size_t(pos);double fraction=pos-index;
            double x=s.at(index)+(s.at(index+1)-s.at(index))*fraction;
            double end=std::clamp((double(s.frames-1)-pos)/std::max(1.0,step*rate*.010),0.,1.);
            double expected=x*(.65f+.35f*float(velocity)/127.f)*.22*end;
            error+=std::abs(actual-expected);power+=std::abs(expected);
        }
    }
    return power>0.00001&&error/power<0.0002;
}
int main(int argc,char** argv){
    if(argc!=2)return 1;
    const auto dir=std::filesystem::path(argv[1]);
    std::array<std::vector<std::uint8_t>,64> storage;
    bool ok=true;int checks=0;std::size_t n=0;Bank bank;
    auto check=[&](const std::string& tag,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<tag<<"\n";};
    check("incomplete matrix",!bank.sealArt());
    for(int id:Bank::artIds)for(int root:Bank::roots)for(int l=0;l<Bank::artLayers(id);++l)for(int rr=0;rr<2;++rr){
        auto name="art_"+std::to_string(id)+"_"+std::to_string(root)+"_"+std::to_string(l)+"_"+std::to_string(rr)+".wav";
        auto& bytes=storage[n++];std::ifstream in(dir/name,std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in),{});
        auto s=Sample::wav(bytes.data(),bytes.size());
        check(name+" format",s.pcm&&s.rate==44100&&s.frames>1000&&bank.putArt(id,root,l,rr,s));
    }
    check("all 64 recordings",n==64&&bank.sealArt());
    if(!ok)return 2;
    for(int id:Bank::artIds)for(int root:Bank::roots){
        Engine e(bank);e.reset(44100);
        for(int layer=0;layer<Bank::artLayers(id);++layer){
            int v=layer?100:40,r=0;
            const auto* a=bank.selectArt(id,root,v,0,r);
            const auto* b=bank.selectArt(id,root,v,1,r);
            check("distinct RR",a&&b&&r==root&&std::memcmp(a->pcm,b->pcm,3*std::min(a->frames,b->frames))!=0);
            for(unsigned seq=0;seq<3;++seq){
                e.event(0xb0,120,0);e.noteOnArt(0,root,v,id);
                check("actual sample RR "+std::to_string(id)+"/"+std::to_string(root),match(e,seq%2?*b:*a,v,root,root,44100,id!=18));
            }
            e.event(0xb0,120,0);e.noteOnArt(1,root,v,id);
            check("independent channel",match(e,*a,v,root,root,44100,id!=18));e.event(0xb1,120,0);
        }
        e.reset(48000);int r=0,v=96;
        const auto* a=bank.selectArt(id,root+1,v,0,r);
        e.setArticulation(id);e.event(0x90,24,64);e.event(0x90,root+1,v);
        if(id!=18){e.event(0xe0,127,127);e.event(0x80,root+1,0);}
        check("host selected sound and mapped root",r==root&&match(e,*a,v,root+1,root,48000,id!=18));
        for(int i=0;i<96000;++i)e.next();
        check("sample terminates naturally",!e.active());
    }
    int r=0;
    const auto* soft=bank.selectArt(5,28,63,0,r);
    const auto* loud=bank.selectArt(5,28,64,0,r);
    check("ghost layer boundary",soft&&loud&&soft->pcm!=loud->pcm);
    check("unsupported articulation has no fake sample",bank.selectArt(2,28,100,0,r)==nullptr&&bank.selectArt(6,28,100,0,r)==nullptr);
    Bank partial;check("partial insertion",partial.putArt(5,28,0,0,*soft));check("incomplete bank unavailable",!partial.sealArt()&&!partial.selectArt(5,28,40,0,r));
    ArtPlan p;
    check("invalid art rejected",!p.add(0,1,28,22));
    check("per-note overlapping pitches",p.add(0,4,28,5)&&p.add(0,4,33,18)&&p.add(4,4,28,20));
    const auto render=liberty::piano::render({{0,4,28,80,5},{0,4,33,90,18},{4,4,28,100,20}},{108,0,16,false});
    check("unchanged external MIDI plan",liberty::live::compile(render,p.midi,2,7));
    check("exact note articulation",p.resolve(28,0,0)==5&&p.resolve(33,0,0)==18&&p.resolve(28,4*liberty::piano::stepTicks,0)==20);
    check("chase metadata",p.resolve(28,0,5*liberty::piano::stepTicks)==20&&p.resolve(33,0,5*liberty::piano::stepTicks)==-1);
    ArtMailbox mailbox;mailbox.epoch.store(7);mailbox.publish(p);
    check("atomic metadata and MIDI publication",mailbox.consume()&&mailbox.current().midi.epoch==7&&mailbox.current().count==3&&!mailbox.consume());
    liberty::live::Scheduler scheduler;int on=0;bool correct=true;
    scheduler.process(mailbox.current().midi,true,true,1.25,120,48000,64,7,[&](const liberty::live::Event& e,int sample){
        if(e.status==0x90&&e.d2){++on;correct&=sample==0&&e.d1==28&&mailbox.current().resolve(e.d1,e.tick,1.25*liberty::piano::ppq)==20;}
    });
    check("actual scheduler chase resolves release articulation",on==1&&correct);
    mailbox.disarm();check("disarm clears metadata and MIDI",mailbox.consume()&&!mailbox.current().midi.enabled&&mailbox.current().count==0);
    std::cout<<"G5.3 "<<checks<<" recorded articulation checks "<<(ok?"PASS":"FAIL")<<"\n";return ok?0:2;
}
