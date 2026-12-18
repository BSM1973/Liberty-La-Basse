#pragma once
#include "AudioTrackerArticulationEvidence.h"
#include "AudioTrackerTimeline.h"
#include <cstdint>
#include <optional>

namespace at_evidence {
// Session-local read-only evidence. The caller supplies a unique, nonzero
// analysis session identifier and must discard the table on a new audio import.
enum class Reason { analysed, ambiguousBoundary, unsupportedPitch, shortRegion };
class OriginEvidence {
public:
 struct Entry {
  at_timeline::Note source;
  Reason reason=Reason::shortRegion;
  Result vibrato;
 };
 struct CurrentView {
  const Entry* original=nullptr;
  bool geometryMatches=false; // time and pitch are unchanged from the source
  bool manualOverride=false;
 };
private:
 std::uint64_t session=0;
 int rate=0;
 at_timeline::Tick duration=0;
 at_timeline::Notes source;
 std::vector<Entry> rows;
 OriginEvidence()=default;
 bool matches(const at_timeline::Timeline& t,std::uint64_t id)const{
  return id==session&&t.rate()==rate&&t.length()==duration&&t.source()==source;
 }
public:
 static std::optional<OriginEvidence> analyse(const at_timeline::Timeline& t,
                                   std::uint64_t id,const float* pcm,std::size_t count,int pcmRate){
  using at_timeline::Tick;
  if(id==0||!pcm||pcmRate!=t.rate()||pcmRate<44100||pcmRate>192000||
     count==0||count>std::size_t(pcmRate)*30||t.length()!=Tick(count)*256||
     !at_timeline::Timeline::valid(t.source(),t.length()))return std::nullopt;
  OriginEvidence fresh;fresh.session=id;fresh.rate=pcmRate;fresh.duration=t.length();fresh.source=t.source();
  fresh.rows.reserve(fresh.source.size());
  for(const auto& n:fresh.source){
   Entry entry;entry.source=n;
   // Round inwards: never read PCM beyond the detected note window.
   const auto a=std::size_t((n.start+255)/256),b=std::size_t(n.end/256);
   if(n.ambiguous)entry.reason=Reason::ambiguousBoundary;
   else if(n.pitch<23||n.pitch>71)entry.reason=Reason::unsupportedPitch;
   else if(b<=a||b-a<std::size_t(pcmRate)*45/100)entry.reason=Reason::shortRegion;
   else {entry.reason=Reason::analysed;entry.vibrato=analyseVibrato(pcm+a,b-a,pcmRate,n.pitch);}
   fresh.rows.push_back(entry);
  }
  return fresh;
 }
 const Entry* original(const at_timeline::Timeline& t,std::uint64_t id,int origin)const{
  if(!matches(t,id)||origin<1||std::size_t(origin)>rows.size())return nullptr;
  return &rows[std::size_t(origin-1)];
 }
 CurrentView current(const at_timeline::Timeline& t,std::uint64_t id,std::size_t index)const{
  if(index>=t.current().size())return {};
  const auto& n=t.current()[index];
  const auto* entry=original(t,id,n.origin);
  if(!entry)return {};
  const auto& a=entry->source;
  return {entry,n.start==a.start&&n.end==a.end&&n.pitch==a.pitch,n.manualArt>=0};
 }
 bool matchesSource(const at_timeline::Timeline& t,std::uint64_t id)const{return matches(t,id);}
 std::size_t size()const{return rows.size();}
};
}
