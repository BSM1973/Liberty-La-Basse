#include "../Source/RealtimeMidi.h"
#include <iostream>
#include <tuple>
using namespace liberty;
using Row=std::tuple<int,int,int,int>;
int fails=0;
void check(bool yes,const char* name){if(!yes){std::cerr<<name<<"\n";++fails;}}
int main(){
    std::vector<piano::Note> notes{{0,1,40,90,0},{1,1,40,80,0},{2,2,43,70,5},{8,1,45,95,0}};
    piano::Automation a;
    piano::setPoint(a,piano::bend,0,8192,32);
    piano::setPoint(a,piano::bend,20,12288,32);
    piano::setPoint(a,piano::modulation,5,45,32);
    piano::setPoint(a,piano::expression,0,90,32);
    live::Plan plan;
    auto smf=piano::render(notes,{120,0,32,false},a);
    check(live::compile(smf,plan,2,0)&&plan.enabled&&plan.end==32*piano::stepTicks&&plan.bend&&plan.cc1&&plan.cc11,"compile shared SMF");
    live::Mailbox mail;check(!mail.consume()&&!mail.current().enabled,"default disarmed");
    mail.publish(plan);check(mail.consume()&&mail.current().count==plan.count&&!mail.consume(),"publish and consume");
    live::Scheduler seq;std::vector<Row> events;int base=0;
    auto emit=[&](const live::Event& e,int sample){events.emplace_back(base+sample,e.status,e.d1,e.d2);};
    auto play=[&](double ppq,int n,bool changed=false,bool playing=true,unsigned epoch=0){seq.process(mail.current(),changed,playing,ppq,120,48000,n,epoch,emit);};
    // At 120 BPM, a quarter is 24000 samples, step is 6000.
    for(base=0;base<25000;){int n=std::min(257,25000-base);play(base/24000.0,n,base==0);base+=n;}
    std::vector<Row> played;for(auto e:events)if(std::get<1>(e)==0x90||std::get<1>(e)==0x80)played.push_back(e);
    check(played==std::vector<Row>{{0,0x90,40,90},{6000,0x80,40,0},{6000,0x90,40,80},{12000,0x80,40,0},{12000,0x90,43,70},{24000,0x80,43,0}},"sample-accurate notes and same-tick order");
    check(std::get<1>(events.front())==0xb0&&std::get<2>(events.front())==101,"initial RPN before note");
    events.clear();base=0;play(2.0,64); // jump to note at 8 steps
    check(std::find(events.begin(),events.end(),Row{0,0x90,45,95})!=events.end(),"seek at exact onset");
    events.clear();play(2.01,64,false,false);
    check(std::find(events.begin(),events.end(),Row{0,0x80,45,0})!=events.end(),"stop flush");
    check(std::find(events.begin(),events.end(),Row{0,0xe0,0,64})!=events.end(),"stop neutral bend");
    events.clear();play(2.01,64,false,false);check(events.empty(),"stop once");
    events.clear();play(0.125,64);check(std::find(events.begin(),events.end(),Row{0,0x90,40,90})!=events.end(),"chase held note");
    mail.disarm();check(mail.consume()&&!mail.current().enabled,"disarm mailbox");events.clear();play(0.125+64/24000.0,64,true);
    check(std::find(events.begin(),events.end(),Row{0,0x80,40,0})!=events.end(),"disarm flush");
    mail.publish(plan);mail.consume();events.clear();play(0,64,true,true,1);check(events.empty(),"project epoch invalidates plan");
    events.clear();play(20,64,true);check(events.empty(),"no stale notes after clip");
    // Successive publishes must preserve the newest immutable plan.
    plan.epoch=2;mail.publish(plan);plan.epoch=3;mail.publish(plan);check(mail.consume()&&mail.current().epoch==3,"newest snapshot");
    auto bad=smf;bad.bytes.pop_back();live::Plan rejected;check(!live::compile(bad,rejected,2,0)&&!rejected.enabled,"malformed SMF refused");
    piano::Profile profile;profile.enabled=true;profile.switches[5]=25;
    live::Plan ks;
    check(live::compile(piano::render(notes,{120,0,32,false},a,profile),ks,2,0),"compile keyswitch plan");
    live::Scheduler chase;events.clear();
    chase.process(ks,true,true,0.625,120,48000,64,0,emit);
    auto switchOn=std::find(events.begin(),events.end(),Row{0,0x90,25,64});
    auto held=std::find(events.begin(),events.end(),Row{0,0x90,43,70});
    check(switchOn!=events.end()&&held!=events.end()&&switchOn<held,"seek restores latch before chased note");
    if(!fails)std::cout<<"G4.7/G4.8 real-time scheduler checks passed\n";
    return fails?1:0;
}
