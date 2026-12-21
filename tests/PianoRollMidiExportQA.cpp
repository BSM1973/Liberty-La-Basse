#include "../Source/PianoRollMidiExport.h"
#include <iostream>
#include <cstdlib>
#include <tuple>
using namespace liberty::piano;
int failures=0;
void check(bool pass,const char* name) { if(!pass){std::cerr<<name<<"\n";++failures;} }
struct Parsed {
    std::vector<std::tuple<int,int,int,int>> messages;
    std::vector<std::string> markers;
    int meter=0, denominator=0, tempo=0, end=-1;
};
Parsed parse(const Bytes& b) {
    Parsed p;
    auto read=[&](size_t& i,int n){unsigned v=0;while(n--)v=(v<<8)|b.at(i++);return v;};
    auto variable=[&](size_t& i){unsigned v=0, x;do{x=b.at(i++);v=(v<<7)|(x&127u);}while(x&128);return v;};
    size_t i=0;
    check(read(i,4)==0x4d546864u&&read(i,4)==6&&read(i,2)==0&&read(i,2)==1&&read(i,2)==9600,"header");
    check(read(i,4)==0x4d54726bu,"track signature"); const auto size=read(i,4);
    check(size==b.size()-i,"track length");
    int tick=0;
    while(i<b.size()) {
        tick+=static_cast<int>(variable(i));auto status=b.at(i++);
        if(status==0xff) {
            auto type=b.at(i++);auto length=variable(i);
            check(i+length<=b.size(),"meta length");
            if(type==0x51){size_t j=i;p.tempo=static_cast<int>(read(j,3));}
            if(type==0x58){p.meter=b.at(i);p.denominator=b.at(i+1);}
            if(type==0x06)p.markers.emplace_back(b.begin()+i,b.begin()+i+length);
            if(type==0x2f)p.end=tick;
            i+=length;
        } else {
            auto pitch=b.at(i++),value=b.at(i++);
            p.messages.emplace_back(tick,status,pitch,value);
        }
    }
    return p;
}
int main() {
    const std::vector<Note> notes{{0,4,40,90,0},{4,3,40,80,1},{5,1,42,30,5},{8,2,43,50,6},{12,2,45,91,16}};
    auto r=render(notes,{120,0,32,false});
    check(r.error.empty()&&!r.bytes.empty(),"valid notes");
    if(r.bytes.empty())return 1;
    auto p=parse(r.bytes);
    check(p.tempo==500000&&p.meter==4&&p.denominator==2&&p.end==32*stepTicks,"tempo/meter/end");
    check(p.messages.size()==2*notes.size()&&p.markers.size()==notes.size(),"every note and marker");
    check(p.messages[0]==std::make_tuple(0,0x90,40,90),"first note and velocity");
    check(p.messages[1]==std::make_tuple(4*stepTicks,0x80,40,0)&&p.messages[2]==std::make_tuple(4*stepTicks,0x90,40,80),"off before same-pitch reattack");
    check(p.markers[2]=="LIBERTY_ART=5;PITCH=42;LENGTH=1;SOURCE_VEL=30","ghost marker");
    auto h=render(notes,{120,0,32,true});
    check(h.error.empty()&&h.bytes==render(notes,{120,0,32,true}).bytes,"repeatability");
    auto hp=parse(h.bytes);
    check(hp.markers==p.markers,"articulation metadata preserved");
    for(size_t j=0;j<p.messages.size();++j){
        auto [t,s,n,v]=p.messages[j];auto [ht,hs,hn,hv]=hp.messages.at(j);
        check(t==ht&&s==hs&&n==hn,"humanization does not move notes");
        check(s==0x80||n!=40?hv==v:std::abs(v-hv)<=6&&hv>=1&&hv<=127,"velocity bounds and protected articulations");
    }
    for(int meter:{1,2}) {
        auto other=parse(render(notes,{90,meter,24,false}).bytes);
        check(other.meter==(meter==1?3:6)&&other.denominator==(meter==1?2:3)&&other.end==24*stepTicks,"compound and triple meter");
    }
    check(!render({{0,3,40,90,0},{2,2,40,90,1}},{}).error.empty(),"same pitch overlap refused");
    check(!render({{63,2,40,90,0}},{}).error.empty(),"out of clip refused");
    check(!render({{0,1,40,0,0}},{}).error.empty(),"zero velocity refused");
    check(!render({{0,1,40,90,22}},{}).error.empty(),"unknown articulation refused");
    check(!render({},{}).error.empty(),"empty clip refused");
    check(!render(notes,{0,0,64,false}).error.empty(),"invalid tempo refused");
    check(!render(notes,{120,3,64,false}).error.empty(),"invalid meter refused");
    check(!render(notes,{120,0,24,false}).error.empty(),"invalid clip meter refused");
    for(int a=0;a<22;++a) {
        auto all=parse(render({{0,1,40,1,a}},{}).bytes);
        check(all.markers[0].find("LIBERTY_ART="+std::to_string(a)+";")==0,"all articulation IDs");
    }
    // G4.6: exact G4.5 output without automation, and explicit channel automation.
    Automation a;
    check(render(notes,{120,0,32,false},a).bytes==r.bytes,"empty automation byte-exact");
    a.bendRange=12;
    check(setPoint(a,bend,0,8192,32)&&setPoint(a,bend,20,16383,32)&&setPoint(a,bend,40,8192,32),"bend points");
    check(setPoint(a,modulation,10,127,32)&&setPoint(a,modulation,20,0,32),"CC1 points");
    check(setPoint(a,expression,0,60,32)&&setPoint(a,expression,0,80,32)&&a.lanes[expression].size()==1,"CC11 point replace");
    check(curveValue(a.lanes[bend],bend,10,640)==12288&&curveValue(a.lanes[modulation],modulation,5,640)==64,"linear interpolation");
    auto expressive=render(notes,{120,0,32,false},a);
    check(expressive.error.empty()&&expressive.bytes==render(notes,{120,0,32,false},a).bytes,"deterministic automation");
    if(expressive.bytes.empty())return 1;
    auto ep=parse(expressive.bytes);
    check(ep.markers==p.markers&&ep.tempo==p.tempo&&ep.end==p.end,"metadata and extent unchanged");
    const std::vector<std::tuple<int,int,int,int>> rpn{{0,0xb0,101,0},{0,0xb0,100,0},{0,0xb0,6,12},{0,0xb0,38,0},{0,0xb0,101,127},{0,0xb0,100,127}};
    check(ep.messages.size()>rpn.size()&&std::equal(rpn.begin(),rpn.end(),ep.messages.begin()),"RPN bend range then null before other events");
    std::vector<std::tuple<int,int,int,int>> plain;
    int lastBend=-1,lastCC1=-1,lastCC11=-1,previousTick=-1;
    bool midBend=false,peakBend=false,midCC=false,initialExpression=false;
    for(const auto& message:ep.messages){
        auto [tick,status,d1,d2]=message;
        check(tick>=previousTick&&tick<=p.end,"ordered and bounded automation");previousTick=tick;
        if(status==0x90||status==0x80)plain.push_back(message);
        else if(status==0xe0){lastBend=d1+128*d2;midBend|=tick==10*curveTick&&lastBend==12288;peakBend|=tick==20*curveTick&&lastBend==16383;}
        else if(status==0xb0&&d1==1){lastCC1=d2;midCC|=tick==5*curveTick&&d2==64;}
        else if(status==0xb0&&d1==11){lastCC11=d2;initialExpression|=tick==0&&d2==80;}
        else check(status==0xb0,"known channel automation");
    }
    check(plain==p.messages,"no note or velocity mutation");
    check(midBend&&peakBend&&midCC&&initialExpression,"encoded 14-bit bend and CC data");
    check(lastBend==8192&&lastCC1==0&&lastCC11==127,"neutral end state");
    // All non-empty lanes establish initial state before the first note.
    auto firstOn=std::find_if(ep.messages.begin(),ep.messages.end(),[](auto m){return std::get<1>(m)==0x90;});
    check(firstOn!=ep.messages.end()&&std::distance(ep.messages.begin(),firstOn)>=9,"curves before initial note-on");
    check(!setPoint(a,3,1,1,32)&&!setPoint(a,bend,-1,1,32)&&!setPoint(a,modulation,640,1,32)&&!setPoint(a,expression,1,128,32),"invalid point insertion rejected");
    auto invalid=a;invalid.lanes[bend].push_back({20,1});
    check(!render(notes,{120,0,32,false},invalid).error.empty(),"duplicate curve point refused");
    invalid=a;invalid.bendRange=3;
    check(!render(notes,{120,0,32,false},invalid).error.empty(),"invalid pitch bend range refused");
    invalid=a;invalid.lanes[expression][0].value=-1;
    check(!render(notes,{120,0,32,false},invalid).error.empty(),"invalid expression value refused");
    Automation noBend;setPoint(noBend,modulation,4,50,32);
    auto ccOnly=parse(render(notes,{120,0,32,false},noBend).bytes);
    check(std::none_of(ccOnly.messages.begin(),ccOnly.messages.end(),[](auto m){return std::get<1>(m)==0xe0||(std::get<1>(m)==0xb0&&std::get<2>(m)!=1);}),"no unwanted pitch or controller messages");
    Automation edge;setPoint(edge,bend,32*positionsPerStep-1,16383,32);
    auto edgeP=parse(render(notes,{120,0,32,false},edge).bytes);
    check(edgeP.messages.back()==std::make_tuple(32*stepTicks,0xe0,0,64),"terminal reset at clip boundary");
    check(!render(notes,{120,0,32,false},Automation{{Curve{{640,8192}},Curve{},Curve{}},2}).error.empty(),"out-of-range imported point refused");
    Profile profile;profile.switches[5]=25;
    check(render(notes,{120,0,32,false},{},profile).bytes==r.bytes,"disabled profile byte-exact");
    profile.enabled=true;
    auto monophonic=notes;monophonic[1].length=1;
    auto neutral=parse(render(monophonic,{120,0,32,false}).bytes);
    auto switched=render(monophonic,{120,0,32,false},{},profile);
    check(switched.error.empty(),"valid keyswitch profile");
    if(switched.bytes.empty())return 1;
    auto sp=parse(switched.bytes);
    std::vector<std::tuple<int,int,int,int>> bass,keys;
    for(auto m:sp.messages)(switchPitch(std::get<2>(m))?keys:bass).push_back(m);
    check(bass==neutral.messages&&sp.markers==neutral.markers,"keyswitches do not change notes or markers");
    check(keys==std::vector<std::tuple<int,int,int,int>>{{0,0x90,24,64},{1,0x80,24,0},{5*stepTicks,0x90,25,64},{5*stepTicks+1,0x80,25,0},{8*stepTicks,0x90,24,64},{8*stepTicks+1,0x80,24,0}},"latched switch and normal reset");
    check(sp.messages.front()==keys.front(),"switch before initial musical note");
    check(!render({{0,3,40,90,0},{1,2,42,90,5}},{120,0,32,false},{},profile).error.empty(),"channel-wide conflict refused");
    check(!render({{0,3,40,90,0},{0,2,42,90,5}},{120,0,32,false},{},profile).error.empty(),"same tick conflict refused");
    check(render({{0,3,40,90,0},{1,2,42,90,0}},{120,0,32,false},{},profile).error.empty(),"same keyswitch overlap allowed");
    auto invalidProfile=profile;invalidProfile.switches[5]=40;
    check(!render(notes,{120,0,32,false},{},invalidProfile).error.empty(),"playing-range key refused");
    invalidProfile=profile;invalidProfile.normal=-1;
    check(!render(notes,{120,0,32,false},{},invalidProfile).error.empty(),"missing normal reset refused");
    if(!failures)std::cout<<"G4.5/G4.6/G4.8 MIDI export, automation and profiles: all checks passed\n";
    return failures?1:0;
}
