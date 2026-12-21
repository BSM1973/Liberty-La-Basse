#include "../Source/RealtimeMidi.h"
#include <iostream>
#include <tuple>
using namespace liberty;
using Row=std::tuple<int,int,int,int>;
int failures=0;
void check(bool value,const char* name){if(!value){std::cerr<<name<<"\n";++failures;}}
int main(){
    const std::vector<piano::Note> notes{{0,1,40,90,0},{1,1,40,80,0},{2,2,43,70,5},{8,1,45,95,0},{15,1,47,100,0}};
    piano::Automation automation;
    piano::setPoint(automation,piano::bend,0,8192,32);
    piano::setPoint(automation,piano::bend,20,16383,32);
    piano::setPoint(automation,piano::bend,40,8192,32);
    piano::setPoint(automation,piano::modulation,5,45,32);
    piano::setPoint(automation,piano::expression,0,90,32);
    piano::Profile profile;profile.enabled=true;profile.switches[5]=25;
    live::Plan plan;
    const auto smf=piano::render(notes,{120,0,32,false},automation,profile);
    if(!live::compile(smf,plan,2,0)){std::cerr<<"build reference plan\n";return 1;}
    int scenarios=0;
    for(double rate:{44100.,48000.,88200.,96000.,192000.})for(double tempo:{40.,120.,240.})for(int block:{32,64,127,256,1024}){
        live::Scheduler seq;std::vector<Row> actual;
        const double tickPerSample=tempo*piano::ppq/(60.0*rate);
        const int stop=int(std::ceil(plan.end/tickPerSample))+2;
        for(int base=0;base<stop;){
            const int n=std::min(block,stop-base);
            const double jitter=base==0?0.0:((base/block)%2?0.09:-0.09);
            seq.process(plan,base==0,true,(base+jitter)*tempo/(60.*rate),tempo,rate,n,0,[&](const live::Event& e,int sample){
                check(sample>=0&&sample<n,"valid callback offset");actual.emplace_back(base+sample,e.status,e.d1,e.d2);
            });
            base+=n;
        }
        check(actual.size()==static_cast<size_t>(plan.count),"all events once despite PPQ rounding");
        if(actual.size()==static_cast<size_t>(plan.count))for(int i=0;i<plan.count;++i){
            auto [sample,status,d1,d2]=actual[static_cast<size_t>(i)];const auto& event=plan.events[static_cast<size_t>(i)];
            check(status==event.status&&d1==event.d1&&d2==event.d2&&std::abs(sample-int(std::floor(event.tick/tickPerSample+1e-7)))<=1,"host matrix order and offset");
        }
        ++scenarios;
    }
    live::Scheduler seq;std::vector<Row> actual;
    auto emit=[&](const live::Event& e,int pos){actual.emplace_back(pos,e.status,e.d1,e.d2);};
    seq.process(plan,true,true,-0.01,120,48000,240,0,emit);
    check(actual.empty(),"negative preroll half-open interval");
    seq.process(plan,false,true,0,120,48000,64,0,emit);
    check(std::find(actual.begin(),actual.end(),Row{0,0x90,40,90})!=actual.end(),"preroll crossing starts once");
    actual.clear();seq.process(plan,false,true,64./24000.,180,48000,64,0,emit);
    check(std::none_of(actual.begin(),actual.end(),[](auto row){return std::get<1>(row)==0x90||std::get<1>(row)==0x80;}),"tempo change with continuous PPQ does not retrigger");
    actual.clear();seq.process(plan,false,true,0,180,48000,64,0,emit);
    auto off=std::find(actual.begin(),actual.end(),Row{0,0x80,40,0});
    auto on=std::find(actual.begin(),actual.end(),Row{0,0x90,40,90});
    check(off!=actual.end()&&on!=actual.end()&&off<on,"loop releases before restart");
    actual.clear();seq.process(plan,false,true,std::numeric_limits<double>::quiet_NaN(),120,48000,64,0,emit);
    check(std::find(actual.begin(),actual.end(),Row{0,0x80,40,0})!=actual.end(),"missing or invalid PPQ releases notes");
    actual.clear();seq.process(plan,false,true,0,120,48000,64,0,emit);
    check(!actual.empty(),"valid transport recovery");
    actual.clear();seq.process(plan,false,true,64./24000.,120,48000,0,0,emit);
    check(actual.empty(),"zero-frame callback silent");
    actual.clear();seq.process(plan,false,true,64./24000.,120,0,64,0,emit);
    check(std::find(actual.begin(),actual.end(),Row{0,0x80,40,0})!=actual.end(),"invalid sample rate flush");
    // A malformed note-on velocity and an invalid RPN range must be rejected.
    auto bad=smf;
    for(size_t i=22;i+2<bad.bytes.size();++i)if(bad.bytes[i]==0x90&&bad.bytes[i+1]==40&&bad.bytes[i+2]==90){bad.bytes[i+2]=0;break;}
    live::Plan untouched=plan;
    check(!live::compile(bad,untouched,2,0)&&untouched.count==plan.count,"malformed note rejected atomically");
    check(!live::compile(smf,untouched,12,0),"RPN mismatch refused");
    // Dense all-lane maximum is bounded by the fixed mailbox capacity.
    std::vector<piano::Note> dense;for(int i=0;i<128;++i){dense.push_back({i,1,40,90,i%2?5:0});dense.push_back({i,1,43,91,i%2?5:0});}
    piano::Automation ramps;
    for(int lane=0;lane<3;++lane)for(int pos=0;pos<128*piano::positionsPerStep;pos+=5)
        piano::setPoint(ramps,lane,pos,(pos/5)%2?piano::laneMaximum(lane):0,128);
    live::Plan maximum;
    check(live::compile(piano::render(dense,{120,0,128,false},ramps,profile),maximum,2,0)&&maximum.count<=live::maxEvents,"dense 256-note and automation plan fits");
    std::cout<<"G4.9 simulated host matrix: "<<scenarios<<" scenarios, "<<failures<<" failures\n";
    return failures?1:0;
}
