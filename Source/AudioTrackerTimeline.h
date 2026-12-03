#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include <utility>

// Offline Audio Tracker temporal model. Coordinates are exact integer
// 1/256-sample ticks, independent of graphical bins and musical quantization.
// This model is not connected to production state or to MIDI transfer yet.
namespace at_timeline {
using Tick=std::int64_t;
struct Note {
 Tick start=0,end=0;
 int pitch=0,velocity=0,origin=0;
 bool ambiguous=false;
 int manualArt=-1;
 bool operator==(const Note&) const = default;
};
using Notes=std::vector<Note>;
class Timeline {
 Tick duration=0;
 Notes original,edited;
 std::vector<Notes> undo,redo;
 static void push(std::vector<Notes>& history,const Notes& value){
  history.push_back(value);std::size_t count=0;
  for(const auto& entry:history)count+=entry.size();
  while(history.size()>64||count>16384){count-=history.front().size();history.erase(history.begin());}
 }
public:
 static constexpr std::size_t capacity=1024;
 static bool valid(const Notes& notes,Tick limit){
  if(limit<=0||notes.size()>capacity)return false;
  Tick previous=0;
  for(const auto& n:notes){
   if(n.start<previous||n.end<=n.start||n.end>limit||n.pitch<0||n.pitch>127||n.velocity<1||n.velocity>127||n.origin<1||n.origin>int(capacity)||n.manualArt< -1||n.manualArt>21)return false;
   previous=n.end;
  }
  return true;
 }
 bool reset(Tick limit,Notes notes){
  if(!valid(notes,limit))return false;
  for(std::size_t i=0;i<notes.size();++i)if(notes[i].origin!=int(i+1))return false;
  duration=limit;original=std::move(notes);edited=original;undo.clear();redo.clear();return true;
 }
 const Notes& source()const{return original;}
 const Notes& current()const{return edited;}
 bool apply(Notes candidate){
  if(!valid(candidate,duration)||candidate==edited)return false;
  for(const auto& n:candidate)if(n.origin>int(original.size())||n.ambiguous!=original[std::size_t(n.origin-1)].ambiguous)return false;
  push(undo,edited);edited=std::move(candidate);redo.clear();return true;
 }
 bool step(bool forward){
  auto& from=forward?redo:undo;auto& to=forward?undo:redo;
  if(from.empty())return false;
  push(to,edited);edited=std::move(from.back());from.pop_back();return true;
 }
};
inline bool selfTest(){
 Timeline t;Notes n{{0,100,40,90,1,false,-1},{120,180,43,100,2,true,-1}};
 if(!t.reset(200,n)||t.current()!=n||t.source()!=n)return false;
 auto x=n;x[0].pitch=41;x[0].manualArt=15;x[0].end=101;
 if(!t.apply(x)||t.current()!=x||t.source()!=n||!t.step(false)||t.current()!=n||!t.step(true)||t.current()!=x)return false;
 auto bad=x;bad[1].start=99;if(t.apply(bad)||t.current()!=x)return false;
 bad=x;bad[1].origin=3;if(t.apply(bad))return false;
 bad=x;bad[1].ambiguous=false;if(t.apply(bad))return false;
 bad=x;bad[0].end=201;if(t.apply(bad))return false;
 bad=x;bad[0].manualArt=22;if(t.apply(bad))return false;
 if(!t.step(false))return false;
 auto next=n;next[0].velocity=91;
 if(!t.apply(next)||t.step(true)||t.source()!=n)return false;
 Notes many;for(int i=0;i<1024;++i)many.push_back({2*i,2*i+1,40,90,i+1,false,-1});
 if(!t.reset(2048,many))return false;
 for(int i=0;i<80;++i){auto candidate=t.current();candidate[0].velocity=i%2?90:91;if(!t.apply(std::move(candidate)))return false;}
 int count=0;while(t.step(false))++count;
 return count==16&&t.source()==many;
}
}
