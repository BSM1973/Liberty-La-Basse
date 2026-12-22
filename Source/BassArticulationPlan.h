#pragma once
#include "RealtimeMidi.h"

// Bundle internal note-articulation metadata with the unchanged external MIDI
// plan in one SPSC mailbox. No profile keyswitch is interpreted as internal audio.
namespace liberty::bass {
struct ArtRange {int start=0,end=0,note=0,art=-1;};
struct ArtPlan {
    live::Plan midi;
    std::array<ArtRange,256> ranges{};
    std::size_t count=0;
    bool add(int start,int length,int note,int art)noexcept{
        if(count==ranges.size()||start<0||start>=128||length<1||length>128-start||note<28||note>64||art<0||art>21)return false;
        ranges[count++]={start*piano::stepTicks,(start+length)*piano::stepTicks,note,art};return true;
    }
    int resolve(int note,int tick,double observed)const noexcept{
        // Scheduler chase uses tick zero; actual tick-zero at negative pre-roll
        // remains zero. For chased notes, select the currently sounding range.
        double t=tick==0&&observed>0?observed:double(tick);
        for(std::size_t i=0;i<count;++i){const auto& a=ranges[i];
            if(a.note==note&&t>=a.start-1e-7&&t<a.end-1e-7)return a.art;
        }
        return -1;
    }
};
class ArtMailbox {
    std::array<ArtPlan,3> slots{};
    std::atomic<int> middle{1};int write=2,read=0;
public:
    std::atomic<unsigned> epoch{0};
    void publish(const ArtPlan& plan)noexcept{
        slots[std::size_t(write)]=plan;
        write=middle.exchange(write|4,std::memory_order_acq_rel)&3;
    }
    void disarm()noexcept{ArtPlan empty;publish(empty);}
    bool consume()noexcept{
        if(!(middle.load(std::memory_order_acquire)&4))return false;
        read=middle.exchange(read,std::memory_order_acq_rel)&3;return true;
    }
    const ArtPlan& current()const noexcept{return slots[std::size_t(read)];}
};
}
