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
 // Exercise editor commands using the actual refined note output.
 auto originalState=restored.save();
 auto unchanged=restored.current();
 const auto first=unchanged.front();
 if(!restored.setNoteProperties(0,first.pitch+1,first.velocity,15))return 11;
 if(restored.current()[0].pitch!=first.pitch+1||restored.current()[0].manualArt!=15||restored.source()!=source)return 12;
 auto changed=restored.save();
 if(restored.setNoteProperties(0,128,first.velocity,15)||restored.setNoteProperties(0,first.pitch,0,15)||
    restored.setNoteProperties(0,first.pitch,first.velocity,22)||restored.setNoteProperties(-1,40,90,0)||
    restored.save()!=changed)return 13;
 if(!restored.step(false)||restored.current()!=unchanged||!restored.step(true))return 14;
 if(!restored.step(false)||restored.current()!=unchanged)return 15;
 const Tick middle=first.start+(first.end-first.start)/2;
 if(!restored.split(0,middle)||restored.current().size()!=source.size()+1||
    restored.current()[0].end!=middle||restored.current()[1].start!=middle||
    restored.current()[0].origin!=restored.current()[1].origin)return 16;
 auto fragments=restored.current();
 if(!restored.setNoteProperties(1,first.pitch,first.velocity,15))return 17;
 auto altered=restored.save();
 if(restored.joinSplit(0)||restored.save()!=altered||!restored.step(false)||restored.current()!=fragments)return 18;
 if(!restored.joinSplit(0)||restored.current()!=source||restored.source()!=source)return 19;
 if(!restored.step(false)||restored.current()!=fragments||!restored.step(true)||restored.current()!=source)return 20;
 auto beforeJoin=restored.save();
 if(restored.joinSplit(0)||restored.joinSplit(-1)||restored.save()!=beforeJoin)return 21;
 if(!restored.eraseNote(0)||restored.current().size()+1!=source.size()||restored.source()!=source)return 22;
 auto deleted=restored.save();Timeline restoredDeletion;
 if(!restoredDeletion.restore(deleted)||restoredDeletion.save()!=deleted||!restoredDeletion.step(false)||
    restoredDeletion.current()!=source||!restoredDeletion.step(true)||restoredDeletion.current()!=restored.current())return 23;
 if(!restoredDeletion.step(false)||!restoredDeletion.setNoteProperties(0,first.pitch,first.velocity,15))return 24;
 std::vector<Timeline::MidiNote> corrected;
 auto editedState=restoredDeletion.save();
 if(!restoredDeletion.quantize(120,4,1,corrected)||corrected.size()!=source.size()||
    corrected[0].art!=15||restoredDeletion.save()!=editedState||restoredDeletion.step(true))return 25;
 if(!restored.restore(originalState)||restored.current()!=source)return 26;
 // Group edits on actual refined output: preserve timing differences and provenance.
 Timeline group;
 if(!group.reset(duration,source,rate))return 27;
 const auto all=group.selectRange(0,duration);
 if(all.size()!=source.size()||group.selectRange(0,0).size()!=0||
    group.selectRange(first.start,first.end,first.pitch,first.pitch)!=std::vector<int>{0})return 28;
 auto clean=group.save();
 if(group.editGroup({},0,1,0)||group.editGroup({0,0},0,1,0)||
    group.editGroup({-1},0,1,0)||group.editGroup(all,0,127,0)||
    group.editGroup(all,0,0,-126)||group.editGroup(all,duration,0,0)||
    group.editGroup(all,0,0,0,22)||group.editGroup(all,0,0,0)||
    group.eraseGroup({count})||group.save()!=clean)return 29;
 const Tick shift=std::min<Tick>(Tick(rate)*256/100,duration-source.back().end);
 if(shift<=0||!group.editGroup(all,shift,1,0,15))return 30;
 const auto moved=group.current();
 for(std::size_t i=0;i<source.size();++i){
  if(moved[i].start!=source[i].start+shift||moved[i].end!=source[i].end+shift||
     moved[i].pitch!=source[i].pitch+1||moved[i].velocity!=source[i].velocity||
     moved[i].manualArt!=15||moved[i].origin!=source[i].origin)return 31;
 }
 if(group.source()!=source||!group.step(false)||group.current()!=source||group.step(false)||
    !group.step(true)||group.current()!=moved)return 32;
 const auto savedGroup=group.save();
 Timeline groupCopy;
 if(!groupCopy.restore(savedGroup)||groupCopy.save()!=savedGroup||!groupCopy.step(false)||
    groupCopy.current()!=source||!groupCopy.step(true)||groupCopy.current()!=moved)return 33;
 std::vector<Timeline::MidiNote> groupMidi;
 if(!groupCopy.quantize(120,4,1,groupMidi)||groupCopy.save()!=savedGroup||
    groupMidi.size()!=moved.size())return 34;
 for(std::size_t i=0;i<moved.size();++i)
  if(groupMidi[i].pitch!=moved[i].pitch||groupMidi[i].art!=15)return 35;
 if(!groupCopy.eraseGroup(all)||!groupCopy.current().empty()||groupCopy.source()!=source||
    !groupCopy.step(false)||groupCopy.current()!=moved||!groupCopy.step(true)||
    !groupCopy.current().empty())return 36;
 // A collision against an unselected note rejects the complete operation.
 if(source.size()>1){
  const auto collision=source[1].start-source[0].start;
  if(!groupCopy.reset(duration,source,rate))return 37;
  const auto prior=groupCopy.save();
  if(groupCopy.editGroup({0},collision,0,0)||groupCopy.save()!=prior)return 38;
 }
 std::cout<<"SUB10_GROUP_EDITOR_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_EDITOR_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_TIMELINE_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 return 0;
}
