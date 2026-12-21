#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

// Grid export only. Manual channel automation; no detector, DSP or inferred bend curves.
namespace liberty::piano {
struct Note { int start, length, pitch, velocity, articulation; };
struct Options { int bpm=108, meter=0, steps=64; bool humanize=false; };
struct Result { std::vector<std::uint8_t> bytes; std::string error; };
using Bytes=std::vector<std::uint8_t>;
inline constexpr int ppq=9600, stepTicks=ppq/4;
// 20 automation positions per sixteenth note, /80 quarter note resolution.
inline constexpr int curveTick=120, positionsPerStep=stepTicks/curveTick;
enum Lane { bend=0, modulation=1, expression=2 };
struct CurvePoint { int position, value; bool operator==(const CurvePoint&) const=default; };
using Curve=std::vector<CurvePoint>;
struct Automation {
    std::array<Curve,3> lanes;
    int bendRange=2; // explicit RPN 0,0 only when a bend is present
    bool operator==(const Automation&) const=default;
    bool empty() const { return std::all_of(lanes.begin(),lanes.end(),[](const auto& c){return c.empty();}); }
};
// Explicit latching keyswitch profile for the native editor's 22 IDs.
struct Profile {
    bool enabled=false;
    int normal=24;
    std::array<int,22> switches=[] {std::array<int,22> a{};a.fill(-1);return a;}();
    bool operator==(const Profile&) const=default;
    int key(int articulation)const{return switches[static_cast<std::size_t>(articulation)]<0?normal:switches[static_cast<std::size_t>(articulation)];}
};
inline bool switchPitch(int n){return n>=0&&n<=127&&(n<28||n>64);}
inline bool validProfile(const Profile& p){
    return switchPitch(p.normal)&&std::all_of(p.switches.begin(),p.switches.end(),[](int n){return n==-1||switchPitch(n);});
}
inline int laneDefault(int lane) { return lane==bend?8192:lane==modulation?0:127; }
inline int laneMaximum(int lane) { return lane==bend?16383:127; }
inline bool validAutomation(const Automation& a,int steps) {
    if(a.bendRange!=2&&a.bendRange!=12)return false;
    if(steps<1||steps>128)return false;
    for(int lane=0;lane<3;++lane){
        int previous=-1;
        for(const auto& p:a.lanes[static_cast<std::size_t>(lane)]){
            if(p.position<=previous||p.position>=steps*positionsPerStep||p.value<0||p.value>laneMaximum(lane))return false;
            previous=p.position;
        }
    }
    return true;
}
inline bool setPoint(Automation& a,int lane,int position,int value,int steps) {
    if(lane<0||lane>=3||steps<1||steps>128||position<0||position>=steps*positionsPerStep||value<0||value>laneMaximum(lane)||!validAutomation(a,steps))return false;
    auto& points=a.lanes[static_cast<std::size_t>(lane)];
    auto it=std::lower_bound(points.begin(),points.end(),position,[](const CurvePoint& p,int x){return p.position<x;});
    if(it!=points.end()&&it->position==position)it->value=value;else points.insert(it,{position,value});
    return true;
}
inline int curveValue(const Curve& points,int lane,int position,int end) {
    // Implicit neutral endpoints; explicit point at zero overrides the start.
    auto next=std::upper_bound(points.begin(),points.end(),position,[](int x,const CurvePoint& p){return x<p.position;});
    auto left=next==points.begin()?CurvePoint{0,laneDefault(lane)}:*(next-1);
    auto right=next==points.end()?CurvePoint{end,laneDefault(lane)}:*next;
    if(position<=left.position)return left.value;
    if(position>=right.position)return right.value;
    return static_cast<int>(std::lround(left.value+(right.value-left.value)*double(position-left.position)/(right.position-left.position)));
}
inline void be(Bytes& b, unsigned v, int n) {
    for(int i=n-1;i>=0;--i) b.push_back(static_cast<std::uint8_t>(v>>(8*i)));
}
inline void vlq(Bytes& b, unsigned v) {
    unsigned packed=v&127u;
    while((v>>=7)!=0) packed=(packed<<8)|((v&127u)|128u);
    for(;;) { b.push_back(static_cast<std::uint8_t>(packed)); if(!(packed&128u)) break; packed>>=8; }
}
inline int velocity(const Note& n, bool enabled) {
    // Deterministic bounded variation only for conventional finger/pick notes.
    // No timing or articulation changes, particularly no ghost/dead/slide changes.
    if(!enabled || n.articulation>1) return n.velocity;
    std::uint32_t h=0x9e3779b9u;
    for(int x:{n.start,n.length,n.pitch,n.velocity,n.articulation})
        h=(h^static_cast<std::uint32_t>(x))*16777619u;
    return std::clamp(n.velocity+static_cast<int>(h%13u)-6,1,127);
}
inline Result render(const std::vector<Note>& notes, Options o, const Automation& automation={}, const Profile& profile={}) {
    if(o.bpm<40||o.bpm>240||o.meter<0||o.meter>2||o.steps<1||o.steps>128||
       (o.steps%(o.meter==0?16:12))!=0||notes.empty()||notes.size()>256)
        return {{},"invalid export options or empty clip"};
    if(!validAutomation(automation,o.steps))return {{},"invalid MIDI automation"};
    if(!validProfile(profile))return {{},"invalid keyswitch profile"};
    struct Event { int tick, order, pitch; Bytes data; };
    std::vector<Event> events;
    std::array<std::vector<std::pair<int,int>>,128> ranges;
    for(const auto& n:notes) {
        if(n.start<0||n.start>=o.steps||n.length<1||n.length>o.steps-n.start||
           n.pitch<28||n.pitch>64||n.velocity<1||n.velocity>127||
           n.articulation<0||n.articulation>21)
            return {{},"invalid note"};
        for(auto r:ranges[static_cast<std::size_t>(n.pitch)])
            if(n.start<r.second&&r.first<n.start+n.length)
                return {{},"overlapping notes on the same pitch"};
        ranges[static_cast<std::size_t>(n.pitch)].emplace_back(n.start,n.start+n.length);
        const auto p=static_cast<std::uint8_t>(n.pitch);
        const auto v=static_cast<std::uint8_t>(velocity(n,o.humanize));
        // Explicit note-associated metadata; not library-specific keyswitches.
        const std::string marker="LIBERTY_ART="+std::to_string(n.articulation)+
            ";PITCH="+std::to_string(n.pitch)+";LENGTH="+std::to_string(n.length)+
            ";SOURCE_VEL="+std::to_string(n.velocity);
        Bytes m{0xff,0x06}; vlq(m,static_cast<unsigned>(marker.size()));
        m.insert(m.end(),marker.begin(),marker.end());
        events.push_back({n.start*stepTicks,1,n.pitch,std::move(m)});
        events.push_back({n.start*stepTicks,2,n.pitch,{0x90,p,v}});
        events.push_back({(n.start+n.length)*stepTicks,0,n.pitch,{0x80,p,0}});
    }
    if(profile.enabled){
        // Latching sampler state is channel-wide; conflicting overlaps are
        // rejected, never arbitrated by order or silently retuned.
        auto sorted=notes;
        std::sort(sorted.begin(),sorted.end(),[](const Note& a,const Note& b){return a.start<b.start;});
        int lastKey=-1,activeEnd=0;
        for(const auto& n:sorted){
            const int key=profile.key(n.articulation);
            if(n.start<activeEnd&&lastKey!=key)return {{},"conflicting simultaneous keyswitches"};
            if(key!=lastKey){
                const auto k=static_cast<std::uint8_t>(key);
                events.push_back({n.start*stepTicks,1, -1,{0x90,k,64}});
                events.push_back({n.start*stepTicks+1,0,-1,{0x80,k,0}});
                lastKey=key;
            }
            activeEnd=std::max(activeEnd,n.start+n.length);
        }
    }
    // Channel-wide automation is opt-in. Set pitch bend sensitivity explicitly,
    // with an ordered RPN sequence before any channel automation or note-on.
    if(!automation.lanes[bend].empty()){
        const int range=automation.bendRange;
        const std::array<std::pair<int,int>,6> rpn{{{101,0},{100,0},{6,range},{38,0},{101,127},{100,127}}};
        for(int i=0;i<6;++i)events.push_back({0,-2,i,{0xb0,static_cast<std::uint8_t>(rpn[i].first),static_cast<std::uint8_t>(rpn[i].second)}});
    }
    for(int lane=0;lane<3;++lane){
        const auto& points=automation.lanes[static_cast<std::size_t>(lane)];
        if(points.empty())continue;
        int previous=-1;
        const int end=o.steps*positionsPerStep;
        for(int pos=0;pos<=end;++pos){
            const int v=curveValue(points,lane,pos,end);
            if(v==previous)continue;
            previous=v;
            Bytes data=lane==bend?Bytes{0xe0,static_cast<std::uint8_t>(v&127),static_cast<std::uint8_t>(v>>7)}:
                Bytes{0xb0,static_cast<std::uint8_t>(lane==modulation?1:11),static_cast<std::uint8_t>(v)};
            // Notes ending at this tick are released first. Curves precede note-on.
            events.push_back({pos*curveTick,1,128+lane,std::move(data)});
        }
    }
    std::sort(events.begin(),events.end(),[](const Event& a,const Event& b){
        if(a.tick!=b.tick) return a.tick<b.tick;
        if(a.order!=b.order) return a.order<b.order;
        return a.pitch<b.pitch;
    });
    Bytes track{0,0xff,0x51,3};
    be(track,static_cast<unsigned>((60000000+o.bpm/2)/o.bpm),3);
    track.insert(track.end(),{0,0xff,0x58,4,static_cast<std::uint8_t>(o.meter==0?4:o.meter==1?3:6),
        static_cast<std::uint8_t>(o.meter==2?3:2),24,8});
    int previous=0;
    for(const auto& e:events) {
        vlq(track,static_cast<unsigned>(e.tick-previous));
        track.insert(track.end(),e.data.begin(),e.data.end()); previous=e.tick;
    }
    vlq(track,static_cast<unsigned>(o.steps*stepTicks-previous));
    track.insert(track.end(),{0xff,0x2f,0});
    Bytes result{'M','T','h','d'}; be(result,6,4); be(result,0,2); be(result,1,2);
    be(result,ppq,2); result.insert(result.end(),{'M','T','r','k'});
    be(result,static_cast<unsigned>(track.size()),4);
    result.insert(result.end(),track.begin(),track.end());
    return {std::move(result),{}};
}
}
