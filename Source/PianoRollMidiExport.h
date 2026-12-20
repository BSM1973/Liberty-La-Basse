#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Grid export only. No detector, DSP, project mutation or inferred bend curves.
namespace liberty::piano {
struct Note { int start, length, pitch, velocity, articulation; };
struct Options { int bpm=108, meter=0, steps=64; bool humanize=false; };
struct Result { std::vector<std::uint8_t> bytes; std::string error; };
using Bytes=std::vector<std::uint8_t>;
inline constexpr int ppq=9600, stepTicks=ppq/4;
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
inline Result render(const std::vector<Note>& notes, Options o) {
    if(o.bpm<40||o.bpm>240||o.meter<0||o.meter>2||o.steps<1||o.steps>128||
       (o.steps%(o.meter==0?16:12))!=0||notes.empty()||notes.size()>256)
        return {{},"invalid export options or empty clip"};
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
