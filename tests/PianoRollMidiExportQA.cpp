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
    if(!failures)std::cout<<"G4.5 native piano-roll export: all checks passed\n";
    return failures?1:0;
}
