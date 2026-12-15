#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include <utility>
#include <cmath>

// Offline Audio Tracker temporal model. Coordinates are exact integer
// 1/256-sample ticks, independent of graphical bins and musical quantization.
// This model is not connected to production state or to MIDI transfer yet.
namespace at_timeline {
using Tick=std::int64_t;
struct Note {
 Tick start=0,end=0;
 int pitch=0,velocity=0,origin=0;
 bool ambiguous=false;
 int manualArt=-1,contextHint=-1,contextScore=0;
 bool operator==(const Note&) const = default;
};
using Notes=std::vector<Note>;
class Timeline {
 Tick duration=0;
 int sampleRate=0;
 Notes original,edited;
 std::vector<Notes> undo,redo;
 static void push(std::vector<Notes>& history,const Notes& value){
  history.push_back(value);std::size_t count=0;
  for(const auto& entry:history)count+=entry.size();
  while(history.size()>64||count>16384){count-=history.front().size();history.erase(history.begin());}
 }
public:
 static constexpr std::size_t capacity=1024;
 static constexpr Tick maxDuration=Tick(192000)*30*256;
 using State=std::vector<Tick>;
 static constexpr std::size_t maxStateWords=9*(2*capacity+2*16384)+140;
 Tick length()const{return duration;}
 int rate()const{return sampleRate;}
 static bool valid(const Notes& notes,Tick limit){
  if(limit<=0||limit>maxDuration||notes.size()>capacity)return false;
  Tick previous=0;
  for(const auto& n:notes){
   if(n.start<previous||n.end<=n.start||n.end>limit||n.pitch<0||n.pitch>127||n.velocity<1||n.velocity>127||n.origin<1||n.origin>int(capacity)||n.manualArt< -1||n.manualArt>21||n.contextHint< -1||n.contextHint>7||n.contextScore<0||n.contextScore>100||(n.contextHint<0&&n.contextScore!=0))return false;
   previous=n.end;
  }
  return true;
 }
 bool reset(Tick limit,Notes notes,int rate=16000){
  if(rate<8000||rate>192000||limit>Tick(rate)*30*256||!valid(notes,limit))return false;
  for(std::size_t i=0;i<notes.size();++i)if(notes[i].origin!=int(i+1))return false;
  duration=limit;sampleRate=rate;original=std::move(notes);edited=original;undo.clear();redo.clear();return true;
 }
 bool provenance(const Notes& candidate)const{
  if(!valid(candidate,duration))return false;
  for(const auto& n:candidate){if(n.origin>int(original.size()))return false;const auto& a=original[std::size_t(n.origin-1)];if(n.ambiguous!=a.ambiguous||n.contextHint!=a.contextHint||n.contextScore!=a.contextScore)return false;}
  return true;
 }
 const Notes& source()const{return original;}
 const Notes& current()const{return edited;}
 bool canUndo()const{return !undo.empty();}
 bool canRedo()const{return !redo.empty();}
 bool apply(Notes candidate){
  if(!valid(candidate,duration)||candidate==edited)return false;
  if(!provenance(candidate))return false;
  push(undo,edited);edited=std::move(candidate);redo.clear();return true;
 }
 bool step(bool forward){
  auto& from=forward?redo:undo;auto& to=forward?undo:redo;
  if(from.empty())return false;
  push(to,edited);edited=std::move(from.back());from.pop_back();return true;
 }
 // Versioned integer state; restore is all-or-nothing. Histories and
 // immutable acoustic provenance are checked before replacing the model.
 State save()const{
  State out{1,duration,sampleRate};
  auto list=[&](const Notes& n){out.push_back(Tick(n.size()));for(const auto& x:n){out.insert(out.end(),{x.start,x.end,x.pitch,x.velocity,x.origin,x.ambiguous?1:0,x.manualArt,x.contextHint,x.contextScore});}};
  auto history=[&](const std::vector<Notes>& v){out.push_back(Tick(v.size()));for(const auto& n:v)list(n);};
  list(original);list(edited);history(undo);history(redo);return out;
 }
 bool restore(const State& data){
  if(data.size()<7||data.size()>maxStateWords||data[0]!=1||data[2]<8000||data[2]>192000)return false;
  std::size_t pos=3;Timeline fresh;
  auto list=[&](Notes& n){
   if(pos>=data.size())return false;const Tick count=data[pos++];
   if(count<0||count>Tick(capacity)||std::size_t(count)>(data.size()-pos)/9)return false;
   n.reserve(std::size_t(count));
   for(Tick k=0;k<count;++k){const auto* a=&data[pos];pos+=9;
    if(a[2]<0||a[2]>127||a[3]<1||a[3]>127||a[4]<1||a[4]>Tick(capacity)||(a[5]!=0&&a[5]!=1)||a[6]< -1||a[6]>21||a[7]< -1||a[7]>7||a[8]<0||a[8]>100)return false;
    n.push_back({a[0],a[1],int(a[2]),int(a[3]),int(a[4]),a[5]!=0,int(a[6]),int(a[7]),int(a[8])});
   }
   return true;
  };
  Notes orig,edit;if(!list(orig)||!fresh.reset(data[1],std::move(orig),int(data[2]))||!list(edit)||!fresh.provenance(edit))return false;
  fresh.edited=std::move(edit);
  auto history=[&](std::vector<Notes>& v){
   if(pos>=data.size())return false;const Tick count=data[pos++];if(count<0||count>64)return false;
   std::size_t sum=0;
   for(Tick k=0;k<count;++k){Notes n;if(!list(n)||!fresh.provenance(n))return false;sum+=n.size();if(sum>16384)return false;v.push_back(std::move(n));}
   return true;
  };
  if(!history(fresh.undo)||!history(fresh.redo)||pos!=data.size())return false;
  *this=std::move(fresh);return true;
 }
 // Pixel projection retains source ticks: zoom/pan cannot quantize notes.
 struct View {Tick start=0,end=0;};
 View viewport(int zoom,Tick centre)const{
  if(duration<=0)return {};
  zoom=std::clamp(zoom,0,8);const Tick span=std::max<Tick>(1,duration/(Tick(1)<<zoom));
  centre=std::clamp<Tick>(centre,0,duration);const Tick begin=std::clamp<Tick>(centre-span/2,0,duration-span);return {begin,begin+span};
 }
 static double toPixel(Tick tick,View v,double width){return v.end>v.start&&std::isfinite(width)&&width>0?double(tick-v.start)*width/double(v.end-v.start):0;}
 static Tick fromPixel(double pixel,View v,double width){
  if(v.end<=v.start||!std::isfinite(pixel)||!std::isfinite(width)||width<=0)return v.start;
  return v.start+std::llround(std::clamp(pixel/width,0.0,1.0)*double(v.end-v.start));
 }
 // Selection and edit operations retain integer source coordinates.
 int noteAt(Tick tick,bool compareOriginal=false)const{
  const auto& notes=compareOriginal?original:edited;
  auto it=std::upper_bound(notes.begin(),notes.end(),tick,[](Tick t,const Note& n){return t<n.start;});
  if(it==notes.begin())return -1;--it;
  return tick<it->end?int(it-notes.begin()):-1;
 }
 enum class Edge{move,start,end};
 bool drag(int index,Edge edge,Tick delta){
  if(index<0||std::size_t(index)>=edited.size()||delta< -duration||delta>duration||delta==0)return false;
  auto next=edited;auto& n=next[std::size_t(index)];
  if(edge==Edge::move||edge==Edge::start)n.start+=delta;
  if(edge==Edge::move||edge==Edge::end)n.end+=delta;
  return apply(std::move(next));
 }
 bool split(int index,Tick tick){
  if(index<0||std::size_t(index)>=edited.size()||edited.size()>=capacity)return false;
  auto next=edited;auto right=next[std::size_t(index)];
  if(tick<=right.start||tick>=right.end)return false;
  next[std::size_t(index)].end=tick;right.start=tick;next.insert(next.begin()+index+1,right);
  return apply(std::move(next));
 }
 // Transactional note editor commands. Preserve immutable detection provenance.
 bool setNoteProperties(int index,int pitch,int velocity,int manualArt){
  if(index<0||std::size_t(index)>=edited.size())return false;
  auto next=edited;auto& n=next[std::size_t(index)];
  n.pitch=pitch;n.velocity=velocity;n.manualArt=manualArt;
  return apply(std::move(next));
 }
 bool eraseNote(int index){
  if(index<0||std::size_t(index)>=edited.size())return false;
  auto next=edited;next.erase(next.begin()+index);
  return apply(std::move(next));
 }
 // Join only contiguous fragments from the same original detection.
 // Do not silently discard a different pitch, velocity or articulation.
 bool canJoinSplit(int left)const{
  if(left<0||std::size_t(left)+1>=edited.size())return false;
  const auto& a=edited[std::size_t(left)];const auto& b=edited[std::size_t(left)+1];
  return a.end==b.start&&a.origin==b.origin&&a.pitch==b.pitch&&a.velocity==b.velocity&&
         a.manualArt==b.manualArt&&a.ambiguous==b.ambiguous&&
         a.contextHint==b.contextHint&&a.contextScore==b.contextScore;
 }
 bool joinSplit(int left){
  if(!canJoinSplit(left))return false;
  auto next=edited;
  auto& a=next[std::size_t(left)];const auto& b=next[std::size_t(left)+1];
  a.end=b.end;next.erase(next.begin()+left+1);
  return apply(std::move(next));
 }
 // Multi-selection uses current note indices; a caller must refresh indices
 // after any structural edit or undo/redo. Each group command is one transaction.
 std::vector<int> selectRange(Tick from,Tick to,int lowPitch=0,int highPitch=127)const{
  std::vector<int> result;
  if(from<0||to>duration||from>=to||lowPitch<0||highPitch>127||lowPitch>highPitch)return result;
  for(std::size_t i=0;i<edited.size();++i){
   const auto& n=edited[i];
   if(n.start>=to)break;
   if(n.end>from&&n.pitch>=lowPitch&&n.pitch<=highPitch)result.push_back(int(i));
  }
  return result;
 }
 bool validSelection(const std::vector<int>& indices)const{
  if(indices.empty()||indices.size()>edited.size())return false;
  std::vector<bool> seen(edited.size(),false);
  for(int index:indices){
   if(index<0||std::size_t(index)>=edited.size()||seen[std::size_t(index)])return false;
   seen[std::size_t(index)]=true;
  }
  return true;
 }
 // Relative group edits reject out-of-range values rather than clipping.
 // No partial update and no new undo entry on failure or a no-op.
 bool editGroup(const std::vector<int>& indices,Tick delta,int pitchDelta,int velocityDelta,int manualArt=-2){
  if(!validSelection(indices)||delta< -duration||delta>duration||
     pitchDelta< -127||pitchDelta>127||velocityDelta< -126||velocityDelta>126||
     manualArt< -2||manualArt>21)return false;
  auto next=edited;
  for(int index:indices){
   auto& n=next[std::size_t(index)];
   n.start+=delta;n.end+=delta;n.pitch+=pitchDelta;n.velocity+=velocityDelta;
   if(manualArt!=-2)n.manualArt=manualArt;
  }
  // Sorting is deliberately avoided: existing order and source identity must be preserved.
  return apply(std::move(next));
 }
 bool eraseGroup(const std::vector<int>& indices){
  if(!validSelection(indices))return false;
  std::vector<bool> selected(edited.size(),false);
  for(int index:indices)selected[std::size_t(index)]=true;
  Notes next;next.reserve(edited.size()-indices.size());
  for(std::size_t i=0;i<edited.size();++i)if(!selected[i])next.push_back(edited[i]);
  return apply(std::move(next));
 }
 // Non-destructive onset quantization in the high-resolution timeline.
 // Preview is calculated from the current edit, not from MIDI grid positions.
 // Divisions are straight quarter/eighth/sixteenth/thirty-second notes.
 // The complete preview is rejected if it would overlap another note or exceed the file.
 bool previewQuantize(const std::vector<int>& indices,int bpm,int division,int strength,Notes& result)const{
  result.clear();
  if(!validSelection(indices)||sampleRate<=0||bpm<20||bpm>400||
     (division!=4&&division!=8&&division!=16&&division!=32)||strength<0||strength>100)return false;
  const Tick numerator=Tick(sampleRate)*256*240;
  const Tick denominator=Tick(bpm)*division;
  auto next=edited;
  for(int index:indices){
   auto& n=next[std::size_t(index)];
   const Tick gridIndex=(n.start*denominator+numerator/2)/numerator;
   const Tick target=(gridIndex*numerator+denominator/2)/denominator;
   const Tick weighted=(target-n.start)*strength;
   const Tick delta=weighted>=0?(weighted+50)/100:-((-weighted+50)/100);
   n.start+=delta;n.end+=delta;
  }
  if(!provenance(next))return false;
  result=std::move(next);return true;
 }
 bool quantizeSelection(const std::vector<int>& indices,int bpm,int division,int strength){
  Notes preview;
  return previewQuantize(indices,bpm,division,strength,preview)&&apply(std::move(preview));
 }
 // Explicitly return to immutable detections, in one undoable transaction.
 bool restoreOriginalNotes(){return apply(original);}
 struct MidiNote{int start=0,length=0,pitch=0,velocity=0,art=0;bool operator==(const MidiNote&)const=default;};
 // Existing editor limits: 4/4, two/four/eight bars, 16th-note base,
 // four-string pitches, collision veto. No automatic articulation mapping.
 bool quantize(int bpm,int beats,int grid,std::vector<MidiNote>& result)const{
  result.clear();if(duration<=0||sampleRate<=0||bpm<20||bpm>400||beats!=4||(grid!=1&&grid!=2&&grid!=4&&grid!=8)||edited.empty())return false;
  const double factor=double(bpm)/(double(sampleRate)*256*15.0);
  const double steps=duration*factor;const int cap=steps<=32?32:steps<=64?64:steps<=128?128:0;
  if(!cap)return false;std::vector<MidiNote> out;
  for(const auto& n:edited){
   if(n.pitch<28||n.pitch>64)return false;
   const int a=int(std::llround(n.start*factor/grid))*grid,b=int(std::llround(n.end*factor/grid))*grid;
   if(a<0||a>=cap||(!out.empty()&&a<=out.back().start))return false;
   const int end=std::min(cap,std::max(a+grid,b));
   if(!out.empty())out.back().length=std::min(out.back().length,a-out.back().start);
   out.push_back({a,end-a,n.pitch,n.velocity,n.manualArt<0?0:n.manualArt});
  }
  result=std::move(out);return true;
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
 if(count!=16||t.source()!=many)return false;
 auto saved=t.save();Timeline restored;if(!restored.restore(saved)||restored.save()!=saved||!restored.step(true))return false;
 auto stable=restored.save();auto invalid=saved;invalid[0]=99;if(restored.restore(invalid)||restored.save()!=stable)return false;
 invalid=saved;invalid.pop_back();if(restored.restore(invalid)||restored.save()!=stable)return false;
 invalid=saved;invalid[6]=128;if(restored.restore(invalid)||restored.save()!=stable)return false;
 invalid=saved;invalid.push_back(0);if(restored.restore(invalid)||restored.save()!=stable)return false;
 // Reject every truncated state and preserve the already loaded model.
 Timeline small;Notes initial{{0,100,40,90,1,false,-1},{120,180,43,91,2,true,-1}};
 if(!small.reset(200,initial))return false;
 auto modified=initial;modified[1].velocity=92;if(!small.apply(modified))return false;
 const auto canonical=small.save();
 for(std::size_t length=0;length<canonical.size();++length){
  Timeline::State truncated(canonical.begin(),canonical.begin()+length);
  if(small.restore(truncated)||small.save()!=canonical)return false;
 }
 for(auto rate:{0,7999,192001}){auto damaged=canonical;damaged[2]=rate;if(small.restore(damaged)||small.save()!=canonical)return false;}
 auto damaged=canonical;damaged[1]=Timeline::maxDuration+1;if(small.restore(damaged)||small.save()!=canonical)return false;
 Timeline independent;if(!independent.restore(canonical)||!independent.step(false)||independent.current()!=initial||small.save()!=canonical)return false;
 if(!independent.step(true)||independent.current()!=modified||small.save()!=canonical)return false;
 Timeline midi;const Tick second=16000*256;Notes phrase{{0,second/2,40,90,1,false,-1},{second,second*3/2,43,91,2,true,-1}};
 if(!midi.reset(2*second,phrase,16000))return false;
 auto corrected=phrase;corrected[1].manualArt=15;if(!midi.apply(corrected))return false;
 std::vector<Timeline::MidiNote> notes;if(!midi.quantize(120,4,1,notes)||notes!=std::vector<Timeline::MidiNote>{{0,4,40,90,0},{8,4,43,91,15}})return false;
 if(midi.quantize(120,3,1,notes)||!notes.empty()||midi.quantize(120,4,8,notes)==false)return false;
 auto view=midi.viewport(3,second);for(double width:{776.0,1034.0,1292.0}){if(Timeline::fromPixel(Timeline::toPixel(second,view,width),view,width)!=second)return false;}
 if(midi.current()!=corrected||midi.source()!=phrase||midi.noteAt(second)!=1||midi.noteAt(second/2)!=-1||midi.noteAt(2*second)!=-1)return false;
 if(!midi.drag(1,Timeline::Edge::move,second/8)||midi.current()[1].start!=second+second/8||midi.current()[1].end!=second*13/8)return false;
 if(!midi.drag(1,Timeline::Edge::start,-second/16)||!midi.drag(1,Timeline::Edge::end,second/16))return false;
 auto before=midi.current();if(midi.drag(1,Timeline::Edge::move,-second)||midi.current()!=before)return false;
 if(!midi.split(1,second*3/2)||midi.current().size()!=3||midi.current()[1].origin!=midi.current()[2].origin||!midi.current()[2].ambiguous)return false;
 if(!midi.step(false)||midi.current()!=before||!midi.step(true)||midi.current().size()!=3)return false;
 Timeline copy;if(!copy.restore(midi.save())||copy.current()!=midi.current()||copy.source()!=phrase)return false;
 // Independent deterministic grid and tempo matrix: no mutation on export.
 for(int rate:{16000,44100,96000}){
  const Tick unit=Tick(rate)*256;Timeline gridTest;
  Notes reference{{0,unit/4,28,90,1,false,0},{unit,unit*5/4,64,100,2,false,21}};
  if(!gridTest.reset(2*unit,reference,rate))return false;
  const auto preserved=gridTest.save();
  for(int bpm:{60,120,240})for(int grid:{1,2,4,8}){
   std::vector<Timeline::MidiNote> converted;
   const bool expected=(bpm/15)>=grid || std::llround(double(bpm)/15/grid)>0;
   const bool success=gridTest.quantize(bpm,4,grid,converted);
   if(success!=expected||gridTest.save()!=preserved)return false;
   if(success&&(converted.size()!=2||converted[0].pitch!=28||converted[1].pitch!=64||converted[1].art!=21||converted[0].start+converted[0].length>converted[1].start))return false;
   if(!success&&!converted.empty())return false;
  }
  auto close=reference;close[0].end=1;close[1].start=2;close[1].end=3;
  if(!gridTest.apply(close)||gridTest.quantize(120,4,1,notes)||!notes.empty())return false;
 }

 // Verify the exact eight-bar boundary and invalid parameter handling.
 Timeline boundary;const Tick unit=48000*256;
 Notes last{{0,unit/4,28,90,1,false,0},{unit*15,unit*16,64,100,2,false,21}};
 if(!boundary.reset(unit*16,last,48000))return false;
 const auto boundaryState=boundary.save();std::vector<Timeline::MidiNote> edgeMidi;
 if(!boundary.quantize(120,4,1,edgeMidi)||edgeMidi.size()!=2||edgeMidi[1].start+edgeMidi[1].length!=128)return false;
 for(int invalidBpm:{0,19,401})if(boundary.quantize(invalidBpm,4,1,edgeMidi)||!edgeMidi.empty()||boundary.save()!=boundaryState)return false;
 for(int invalidGrid:{0,3,16})if(boundary.quantize(120,4,invalidGrid,edgeMidi)||!edgeMidi.empty()||boundary.save()!=boundaryState)return false;
 last[1].end=unit*16+1;if(!boundary.reset(unit*16+1,last,48000)||boundary.quantize(120,4,1,edgeMidi)||!edgeMidi.empty())return false;
 // Verify branching history after deletion and restoration of all notes.
 Timeline history;Notes h{{0,100,40,90,1,false,-1},{120,180,43,91,2,false,-1}};
 if(!history.reset(200,h))return false;
 auto removed=h;removed.erase(removed.begin());
 if(!history.apply(removed)||!history.step(false)||history.current()!=h||!history.step(true)||history.current()!=removed)return false;
 if(!history.step(false))return false;
 auto changed=h;changed[0].velocity=110;
 if(!history.apply(changed)||history.step(true)||history.source()!=h)return false;
 if(!history.apply({})||!history.current().empty()||!history.step(false)||history.current()!=changed)return false;
 Timeline hcopy;if(!hcopy.restore(history.save())||hcopy.current()!=changed||hcopy.source()!=h)return false;
 // Dense phrases must not silently collapse into a smaller set of notes.
 for(int rate:{16000,44100,192000}){
  const Tick unit=Tick(rate)*256;Timeline denseMidi;
  Notes shortPhrase{{0,unit/100,40,90,1,false,-1},{unit/100,unit/50,41,95,2,false,-1}};
  if(!denseMidi.reset(unit,shortPhrase,rate))return false;
  const auto stable=denseMidi.save();
  for(int grid:{1,2,4,8}){std::vector<Timeline::MidiNote> rejected{{0,1,40,90,0}};
   if(denseMidi.quantize(120,4,grid,rejected)||!rejected.empty()||denseMidi.save()!=stable)return false;
  }
 }
 // Exercise bounded undo history and verify exact round-trip at eviction.
 Timeline boundedHistory;Notes seed{{0,100,40,90,1,false,-1}};
 if(!boundedHistory.reset(200,seed))return false;
 for(int k=0;k<80;++k){auto next=boundedHistory.current();next[0].velocity=91+(k%2);if(!boundedHistory.apply(next))return false;}
 Timeline restoredHistory;if(!restoredHistory.restore(boundedHistory.save())||restoredHistory.save()!=boundedHistory.save())return false;
 for(int k=0;k<64;++k){if(!boundedHistory.step(false)||!restoredHistory.step(false)||boundedHistory.current()!=restoredHistory.current())return false;}
 if(boundedHistory.step(false)||restoredHistory.step(false)||boundedHistory.source()!=seed)return false;
 for(int k=0;k<64;++k){if(!boundedHistory.step(true)||!restoredHistory.step(true)||boundedHistory.current()!=restoredHistory.current())return false;}
 if(boundedHistory.step(true)||restoredHistory.step(true))return false;
 Timeline articulation;const Tick artUnit=44100*256;
 Notes artPhrase{{0,artUnit/2,40,90,1,false,-1}};
 if(!articulation.reset(artUnit,artPhrase,44100))return false;
 for(int art=0;art<22;++art){
  auto corrected=artPhrase;corrected[0].manualArt=art;
  if(!articulation.apply(corrected))return false;
  Timeline restoredArt;if(!restoredArt.restore(articulation.save()))return false;
  for(int grid:{1,2,4,8}){std::vector<Timeline::MidiNote> mapped;
   if(!restoredArt.quantize(120,4,grid,mapped)||mapped.size()!=1||mapped[0].art!=art||mapped[0].pitch!=40||mapped[0].velocity!=90)return false;
  }
  if(restoredArt.source()!=artPhrase)return false;
 }
 return true;
}
}
