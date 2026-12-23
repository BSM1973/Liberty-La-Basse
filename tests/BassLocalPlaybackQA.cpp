#include "../Source/BassLocalPlayback.h"
#include <memory>
#include <iostream>
using namespace liberty::bass::local;
int main(){
 int checks=0,failed=0;auto ck=[&](bool v){++checks;if(!v)++failed;};
 Plan p;p.steps=8;p.bpm=120;p.epoch=4;ck(p.add(0,2,28,100,0));ck(p.add(2,2,28,90,5));ck(!p.add(7,2,28,90,0));ck(!p.add(0,1,25,90,0));p.sort();
 ck(p.events[1].velocity==0&&p.events[2].velocity==90);
 for(int id=0;id<=21;++id){
  Event e{0,28,100,id};p.allowArtOverride=false;ck(p.articulation(e,5)==id);
  p.allowArtOverride=true;ck(p.articulation(e,0)==0&&p.articulation(e,21)==21&&p.articulation(e,-1)==id&&p.articulation(e,22)==id);
 }
 p.allowArtOverride=false;
 auto box=std::make_unique<Mailbox>();box->publish(p);ck(box->consume()&&box->current().count==4&&!box->consume());
 for(double rate:{44100.,48000.,96000.}){
  Clock c;int on=0,off=0,release=0;auto stop=[&]{++release;};auto emit=[&](const Event& e){if(e.velocity)++on;else ++off;};
  c.start(p,4,stop);for(int i=0;i<int(rate*1.1);++i)c.next(p,4,rate,emit,stop);
  ck(on==2&&off==2&&!c.active()&&release==2);
  p.loop=true;c.start(p,4,stop);on=off=0;for(int i=0;i<int(rate*2.1);++i)c.next(p,4,rate,emit,stop);
  ck(on==5&&off==4&&c.active());c.next(p,5,rate,emit,stop);ck(!c.active());p.loop=false;
 }
 std::cout<<"G5.11 audio recovery "<<checks<<" checks, "<<failed<<" failures\n";return failed?1:0;
}
