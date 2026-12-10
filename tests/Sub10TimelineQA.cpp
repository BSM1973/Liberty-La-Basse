// Native QA bridge for refined SUB-10 notes. No production state changes.
#include "../Source/AudioTrackerTimeline.h"
#include <iostream>
using namespace at_timeline;
int main(){
 int rate=0, count=0; Tick duration=0;
 if(!(std::cin>>rate>>duration>>count)||count<1||count>int(Timeline::capacity))return 1;
 Notes source;
 for(int i=0;i<count;++i){
  Note n;
  if(!(std::cin>>n.start>>n.end>>n.pitch>>n.velocity))return 2;
  n.origin=i+1;source.push_back(n);
 }
 Timeline t;
 if(!t.reset(duration,source,rate)||t.current()!=source)return 3;
 auto edit=source;edit[0].manualArt=15;edit[0].velocity=edit[0].velocity==127?126:edit[0].velocity+1;
 if(!t.apply(edit)||t.source()!=source)return 4;
 const auto state=t.save();Timeline restored;
 if(!restored.restore(state)||restored.save()!=state||restored.current()!=edit||restored.source()!=source)return 5;
 if(!restored.step(false)||restored.current()!=source||!restored.step(true)||restored.current()!=edit)return 6;
 for(int z=0;z<=8;++z){
  auto view=restored.viewport(z,duration/2);
  for(double width:{775.5,1034.0,1292.5})
   for(Tick tick:{view.start,view.start+(view.end-view.start)/2,view.end})
    if(Timeline::fromPixel(Timeline::toPixel(tick,view,width),view,width)!=tick)return 7;
 }
 if(!restored.step(false)||restored.current()!=source)return 8;
 auto before=restored.save();std::vector<Timeline::MidiNote> midi;
 if(!restored.quantize(120,4,1,midi)||midi.size()!=source.size()||restored.save()!=before)return 9;
 for(size_t i=0;i<midi.size();++i)
  if(midi[i].pitch!=source[i].pitch||midi[i].velocity!=source[i].velocity||midi[i].length<=0||
     (i>0&&midi[i-1].start+midi[i-1].length>midi[i].start))return 10;
 std::cout<<"SUB10_TIMELINE_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 return 0;
}
