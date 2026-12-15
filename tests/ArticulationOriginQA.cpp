#include "../Source/AudioTrackerOriginEvidence.h"
#include <iostream>
#include <vector>
#include <cmath>
using namespace at_evidence;
using namespace at_timeline;
int main(){
 constexpr double pi=3.14159265358979323846;
 for(int rate:{44100,48000,96000,192000}){
  const auto samples=std::size_t(rate)*3;
  const Tick unit=Tick(rate)*256;
  Notes notes{{unit/10+1,unit*135/100-1,45,90,1,false},
              {unit*145/100,unit*220/100,52,80,2,false},
              {unit*225/100,unit*240/100,45,80,3,false},
              {unit*245/100,unit*265/100,45,80,4,true},
              {unit*270/100,unit*290/100,20,80,5,false}};
  std::vector<float> pcm(samples,0.f);
  for(const auto& note:notes){
   double phase=0;
   for(std::size_t i=(note.start+255)/256;i<std::size_t(note.end/256);++i){
    const double t=double(i)/rate;
    const double cents=note.origin==1?40*std::sin(2*pi*5*t):0.;
    phase+=2*pi*440*std::pow(2.,(note.pitch-69+cents/100)/12.)/rate;
    pcm[i]=float(.36*std::sin(phase)+.12*std::sin(2*phase));
   }
  }
  Timeline timeline;if(!timeline.reset(Tick(samples)*256,notes,rate))return 1;
  auto state=timeline.save();const auto pcmBefore=pcm;
  constexpr std::uint64_t session=123;
  const auto evidence=OriginEvidence::analyse(timeline,session,pcm.data(),samples,rate);
  if(!evidence||evidence->size()!=notes.size()||timeline.save()!=state||pcm!=pcmBefore)return 2;
  const auto a=evidence->current(timeline,session,0);
  const auto b=evidence->current(timeline,session,1);
  if(!a.original||!a.geometryMatches||a.manualOverride||a.original->source!=notes[0]||
     a.original->reason!=Reason::analysed||a.original->vibrato.kind!=Kind::vibrato||
     std::abs(a.original->vibrato.rateHz-5)>.65||
     !b.original||b.original->vibrato.kind!=Kind::noVibratoEvidence||
     evidence->original(timeline,session,3)->reason!=Reason::shortRegion||
     evidence->original(timeline,session,4)->reason!=Reason::ambiguousBoundary||
     evidence->original(timeline,session,5)->reason!=Reason::unsupportedPitch)return 3;
  if(evidence->original(timeline,session+1,1)||evidence->original(timeline,session,0)||
     evidence->original(timeline,session,6)||evidence->current(timeline,session,notes.size()).original)return 4;
  if(OriginEvidence::analyse(timeline,0,pcm.data(),samples,rate)||
     OriginEvidence::analyse(timeline,session,pcm.data(),samples-1,rate)||
     OriginEvidence::analyse(timeline,session,pcm.data(),samples,rate-1)||
     OriginEvidence::analyse(timeline,session,nullptr,samples,rate))return 5;
  // Velocity and manual articulation edits do not falsify geometry; a manual
  // instruction is never replaced with an acoustically inferred articulation.
  if(!timeline.setNoteProperties(0,45,99,15))return 6;
  auto edited=evidence->current(timeline,session,0);
  if(edited.original!=a.original||!edited.geometryMatches||!edited.manualOverride||
     timeline.current()[0].manualArt!=15||!timeline.step(false))return 7;
  if(!timeline.drag(0,Timeline::Edge::move,unit/20))return 8;
  auto moved=evidence->current(timeline,session,0);
  if(moved.original!=a.original||moved.geometryMatches||!timeline.step(false))return 9;
  if(!timeline.setNoteProperties(0,46,90,-1)||evidence->current(timeline,session,0).geometryMatches||
     !timeline.step(false))return 10;
  if(!timeline.drag(0,Timeline::Edge::end,-unit/20)||
     evidence->current(timeline,session,0).geometryMatches||!timeline.step(false))return 18;
  if(!timeline.quantizeSelection({0},120,16,100)||
     evidence->current(timeline,session,0).geometryMatches||!timeline.step(false))return 19;
  if(!timeline.split(0,unit/2))return 11;
  for(std::size_t i:{0u,1u}){
   auto piece=evidence->current(timeline,session,i);
   if(piece.original!=a.original||piece.geometryMatches)return 12;
  }
  if(!timeline.joinSplit(0)||!evidence->current(timeline,session,0).geometryMatches||
     !timeline.eraseNote(0))return 13;
  if(evidence->current(timeline,session,0).original!=b.original||!timeline.step(false)||
     !evidence->current(timeline,session,0).geometryMatches)return 14;
  Timeline restored;if(!restored.restore(timeline.save())||!evidence->current(restored,session,0).geometryMatches||
     evidence->current(restored,session+1,0).original)return 15;
  auto different=notes;different[0].start+=256;
  if(!restored.reset(Tick(samples)*256,different,rate)||evidence->current(restored,session,0).original)return 16;
  if(timeline.source()!=notes||pcmBefore!=pcm)return 17;
  std::cout<<"G3.2 ORIGIN_EVIDENCE_PASS "<<rate<<" 5 source notes and transactions\n";
 }
}
