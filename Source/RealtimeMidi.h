#pragma once
#include "PianoRollMidiExport.h"
#include <atomic>
#include <limits>

// Producer: editor/message thread. Consumer: processBlock only.
// Fixed capacity and immutable read slot: no locks, allocation or destruction
// of dynamically owned data in the scheduling core.
namespace liberty::live {
struct Event { int tick=0; std::uint8_t status=0,d1=0,d2=0; };
inline constexpr int maxEvents=9000;
struct Plan {
    std::array<Event,maxEvents> events{};
    int count=0,end=0,range=2;
    bool enabled=false,bend=false,cc1=false,cc11=false;
    unsigned epoch=0;
};
inline bool compile(const piano::Result& result, Plan& out, int bendRange, unsigned epoch) {
    if(!result.error.empty()||result.bytes.size()<22||(bendRange!=2&&bendRange!=12))return false;
    const auto& b=result.bytes;
    auto word=[&](size_t i,int n){unsigned v=0;while(n--)v=(v<<8)|b[i++];return v;};
    if(word(0,4)!=0x4d546864u||word(4,4)!=6||word(8,2)!=0||word(10,2)!=1||word(12,2)!=piano::ppq||word(14,4)!=0x4d54726bu||word(18,4)!=b.size()-22)return false;
    size_t i=22;
    auto readVlq=[&](unsigned& value){
        value=0;
        for(int k=0;k<4&&i<b.size();++k){const auto x=b[i++];value=(value<<7)|(x&127u);if(!(x&128u))return true;}
        return false;
    };
    Plan p;unsigned tick=0;
    std::array<bool,128> held{};int rpnIndex=0,notesOn=0;
    const std::array<std::pair<int,int>,6> rpn{{{101,0},{100,0},{6,bendRange},{38,0},{101,127},{100,127}}};
    while(i<b.size()){
        unsigned delta=0;if(!readVlq(delta)||delta>128u*piano::stepTicks-tick||i>=b.size())return false;
        tick+=delta;const auto status=b[i++];
        if(status==0xff){
            if(i>=b.size())return false;
            const auto type=b[i++];unsigned length=0;if(!readVlq(length)||length>b.size()-i)return false;
            if(type==0x2f){if(length!=0||i!=b.size()||tick==0||tick%piano::stepTicks!=0||notesOn==0||std::any_of(held.begin(),held.end(),[](bool v){return v;})||rpnIndex!=(p.bend?6:0))return false;p.end=int(tick);p.enabled=true;p.range=bendRange;p.epoch=epoch;out=p;return true;}
            i+=length;continue;
        }
        if((status!=0x80&&status!=0x90&&status!=0xb0&&status!=0xe0)||i+2>b.size()||p.count>=maxEvents)return false;
        auto d1=b[i++],d2=b[i++];if(d1>127||d2>127)return false;
        if(status==0x90){
            if(d2==0||held[d1])return false;
            held[d1]=true;if(!piano::switchPitch(d1))++notesOn;
        }else if(status==0x80){
            if(d2!=0||!held[d1])return false;
            held[d1]=false;
        }else if(status==0xb0&&d1!=1&&d1!=11){
            // Pitch sensitivity must be the exact ordered RPN prefix at tick 0.
            if(tick!=0||rpnIndex>=6||p.count!=rpnIndex||rpn[static_cast<std::size_t>(rpnIndex)]!=std::pair<int,int>{d1,d2})return false;
            ++rpnIndex;
        }else if(status==0xe0&&rpnIndex!=6)return false;

        p.events[static_cast<size_t>(p.count++)]={int(tick),status,d1,d2};
        p.bend|=status==0xe0;p.cc1|=status==0xb0&&d1==1;p.cc11|=status==0xb0&&d1==11;
    }
    return false;
}
class Mailbox {
    // All slots allocated upfront. Middle index carries a dirty bit.
    std::array<Plan,3> slots{};
    std::atomic<int> middle{1};
    int write=2,read=0;
public:
    std::atomic<unsigned> epoch{0};
    static_assert(std::atomic<int>::is_always_lock_free);
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    void publish(const Plan& plan)noexcept{
        slots[static_cast<size_t>(write)]=plan;
        write=middle.exchange(write|4,std::memory_order_acq_rel)&3;
    }
    void disarm()noexcept{Plan empty;publish(empty);}
    bool consume()noexcept{
        if(!(middle.load(std::memory_order_acquire)&4))return false;
        read=middle.exchange(read,std::memory_order_acq_rel)&3;return true;
    }
    const Plan& current()const noexcept{return slots[static_cast<size_t>(read)];}
};
class Scheduler {
    std::array<int,128> active{};
    bool running=false,usedBend=false,usedCC1=false,usedCC11=false;
    double expected=0;
    int cursor=0;
    template<class Emit> void send(const Event& e,int sample,Emit&& emit){
        if(e.status==0x90&&e.d2)active[e.d1]=e.d2;
        if(e.status==0x80||(e.status==0x90&&!e.d2))active[e.d1]=0;
        usedBend|=e.status==0xe0;usedCC1|=e.status==0xb0&&e.d1==1;usedCC11|=e.status==0xb0&&e.d1==11;
        emit(e,sample);
    }
    template<class Emit> void flush(Emit&& emit){
        for(int n=0;n<128;++n)if(active[n])send({0,0x80,static_cast<std::uint8_t>(n),0},0,emit);
        if(usedBend)emit({0,0xe0,0,64},0);
        if(usedCC1)emit({0,0xb0,1,0},0);
        if(usedCC11)emit({0,0xb0,11,127},0);
        usedBend=usedCC1=usedCC11=false;running=false;cursor=0;
    }
    template<class Emit> void seek(const Plan& p,double start,Emit&& emit){
        cursor=0;
        if(start<=0||start>=p.end)return;
        std::array<int,128> held{};
        int bend=8192,cc1=0,cc11=127,lastKey=-1;
        while(cursor<p.count&&p.events[cursor].tick<start-1e-7){
            const auto& e=p.events[cursor++];
            if(e.status==0x90){if(piano::switchPitch(e.d1))lastKey=e.d1;else held[e.d1]=e.d2;}
            if(e.status==0x80)held[e.d1]=0;
            if(e.status==0xe0)bend=e.d1+128*e.d2;
            if(e.status==0xb0&&e.d1==1)cc1=e.d2;
            if(e.status==0xb0&&e.d1==11)cc11=e.d2;
        }
        if(p.bend){
            for(auto e:std::array<Event,6>{{{0,0xb0,101,0},{0,0xb0,100,0},{0,0xb0,6,static_cast<std::uint8_t>(p.range)},{0,0xb0,38,0},{0,0xb0,101,127},{0,0xb0,100,127}}})send(e,0,emit);
            send({0,0xe0,static_cast<std::uint8_t>(bend&127),static_cast<std::uint8_t>(bend>>7)},0,emit);
        }
        if(p.cc1)send({0,0xb0,1,static_cast<std::uint8_t>(cc1)},0,emit);
        if(p.cc11)send({0,0xb0,11,static_cast<std::uint8_t>(cc11)},0,emit);
        // A latched articulation must be re-established before chased bass notes,
        // unless a new switch already occurs at the exact seek tick.
        bool switchAtStart=false;
        for(int i=cursor;i<p.count&&p.events[i].tick<=start+1e-7;++i)
            switchAtStart|=p.events[i].status==0x90&&piano::switchPitch(p.events[i].d1);
        if(lastKey>=0&&!switchAtStart){
            const auto key=static_cast<std::uint8_t>(lastKey);
            send({0,0x90,key,64},0,emit);send({0,0x80,key,0},0,emit);
        }
        // Do not chase a note whose note-off is exactly at the seek point.
        for(int i=cursor;i<p.count&&p.events[i].tick<=start+1e-7;++i)if(p.events[i].status==0x80)held[p.events[i].d1]=0;
        for(int n=0;n<128;++n)if(held[n])send({0,0x90,static_cast<std::uint8_t>(n),static_cast<std::uint8_t>(held[n])},0,emit);
    }
public:
    void reset()noexcept{*this=Scheduler{};}
    template<class Emit> void process(const Plan& p,bool changed,bool playing,double ppq,double bpm,double rate,int samples,unsigned epoch,Emit&& emit){
        if(samples<=0)return;
        const double observed=ppq*piano::ppq,delta=bpm*piano::ppq/(60.0*rate);
        const bool valid=playing&&p.enabled&&p.epoch==epoch&&std::isfinite(observed)&&std::isfinite(delta)&&std::isfinite(rate)&&rate>0&&bpm>=1&&bpm<=1000&&delta>0&&std::abs(observed)<1e12;
        if(!valid){if(running)flush(emit);return;}
        // Hosts may round PPQ positions. Snap sub-quarter-sample jitter to the
        // previous half-open boundary, not to an artificial seek/chase.
        const bool discontinuity=changed||!running||std::abs(observed-expected)>std::max(1e-5,delta*0.25);
        const double start=discontinuity?observed:expected;
        if(discontinuity){
            if(running)flush(emit);
            seek(p,start,emit);running=true;
        }
        const double end=start+delta*samples;
        // Seek after the clip: discard past events, not play them on restart.
        while(cursor<p.count&&p.events[cursor].tick<start-1e-7)++cursor;
        while(cursor<p.count&&p.events[cursor].tick<end-1e-7){
            const auto& e=p.events[cursor++];
            const int sample=std::clamp(int(std::floor((e.tick-start)/delta+1e-7)),0,samples-1);
            send(e,sample,emit);
        }
        expected=end;
    }
};
}
