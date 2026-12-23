#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
namespace liberty::bass::local {
struct Event {double step=0;int note=0,velocity=0,art=0;};
struct Plan {
 std::array<Event,4096> events{};int count=0;double steps=0,bpm=108;bool loop=false,allowArtOverride=false;unsigned epoch=0,generation=0;
 bool add(double start,double length,int note,int velocity,int art) noexcept {
  if(count+2>int(events.size())||!std::isfinite(start)||!std::isfinite(length)||start<0||length<=0||start+length>steps+1e-8||note<28||note>64||velocity<1||velocity>127||art<0||art>21)return false;
  events[count++]={start,note,velocity,art};events[count++]={start+length,note,0,art};return true;
 }
 int articulation(const Event& e,int active) const noexcept {return allowArtOverride&&active>=0&&active<=21?active:e.art;}
 void sort() noexcept {std::sort(events.begin(),events.begin()+count,[](const Event& a,const Event& b){if(a.step!=b.step)return a.step<b.step;if(a.velocity==0&&b.velocity!=0)return true;if(a.velocity!=0&&b.velocity==0)return false;return a.note<b.note;});}
};
class Mailbox {
 std::array<Plan,3> slots{};std::atomic<int> middle{1};int write=2,read=0;
public:
 void publish(const Plan& p)noexcept{slots[write]=p;write=middle.exchange(write|4,std::memory_order_acq_rel)&3;}
 bool consume()noexcept{if(!(middle.load(std::memory_order_acquire)&4))return false;read=middle.exchange(read,std::memory_order_acq_rel)&3;return true;}
 const Plan& current()const noexcept{return slots[read];}
};
class Clock {
 int cursor=0;double step=0;bool running=false;
public:
 void reset()noexcept{cursor=0;step=0;running=false;}
 template<class Release> void start(const Plan& p,unsigned epoch,Release release)noexcept{
  release();reset();running=p.count>0&&p.steps>0&&p.bpm>=40&&p.bpm<=240&&p.epoch==epoch;
 }
 template<class Emit,class Release> void next(const Plan& p,unsigned epoch,double rate,Emit emit,Release release)noexcept{
  if(!running)return;
  if(p.epoch!=epoch||!std::isfinite(rate)||rate<8000){release();running=false;return;}
  if(step>=p.steps-1e-8){release();if(!p.loop){running=false;return;}step=std::max(0.,step-p.steps);cursor=0;}
  while(cursor<p.count&&p.events[cursor].step<=step+1e-8)emit(p.events[cursor++]);
  step+=p.bpm*4./(60.*rate);
 }
 bool active()const noexcept{return running;}
 double position()const noexcept{return step;}
};
}
