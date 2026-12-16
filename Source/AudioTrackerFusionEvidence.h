#pragma once
#include "AudioTrackerOriginEvidence.h"
#include "AudioTrackerSlideEvidence.h"
#include "AudioTrackerLegatoEvidence.h"
#include "AudioTrackerReattackEvidence.h"
#include "AudioTrackerUnpitchedEvidence.h"
#include <tuple>

// G3.7: read-only arbitration of positive acoustic evidence. Strength is
// an uncalibrated within-family heuristic, not a probability or MIDI action.
namespace at_evidence {
enum class FusionKind { vibrato, slideUp, slideDown, linkUp, linkDown, reattack, ghostLike, deadLike, percussive };
enum class FusionDetector { vibrato, slide, legato, reattack, unpitched };
enum class FusionReason { retained, incompleteInput, slideConflict, reattackConflict, linkConflict, duplicate };
struct FusionItem {
 FusionKind kind=FusionKind::vibrato;
 FusionDetector detector=FusionDetector::vibrato;
 std::size_t sourceIndex=0;
 int firstOrigin=0,lastOrigin=0; // gap neighbors for unpitched
 at_timeline::Tick startTick=0,endTick=0,eventTick=0; // 0 = no localized peak
 int strength=0;
 FusionReason reason=FusionReason::retained;
 bool operator==(const FusionItem&)const=default;
};
struct FusionScan {
 std::vector<FusionItem> items;
 bool incomplete=false;
};
namespace fusion_detail {
inline bool unit(double x){return std::isfinite(x)&&x>=0.&&x<=1.;}
inline bool nonnegative(double x){return std::isfinite(x)&&x>=0.;}
inline int strength(double x){return int(std::lround(50.+50.*std::clamp(x,0.,1.)));}
inline bool timeOverlap(const FusionItem& a,const FusionItem& b){return a.startTick<b.endTick&&b.startTick<a.endTick;}
inline bool originOverlap(const FusionItem& a,const FusionItem& b){return a.firstOrigin<=b.lastOrigin&&b.firstOrigin<=a.lastOrigin;}
inline bool inWindow(at_timeline::Tick t,const FusionItem& a){return t>=a.startTick&&t<a.endTick;}
}
inline std::optional<FusionScan> fuseSourceArticulations(const at_timeline::Timeline& timeline,
 std::uint64_t session,const OriginEvidence& origins,const SlideScan& slides,const LegatoScan& links,
 const ReattackScan& attacks,const UnpitchedScan& unpitched){
 using at_timeline::Tick;
 const auto& src=timeline.source();
 if(session==0||timeline.rate()<44100||timeline.rate()>192000||
    !at_timeline::Timeline::valid(src,timeline.length())||origins.size()!=src.size()||!origins.matchesSource(timeline,session)||
    slides.candidates.size()>128||links.candidates.size()>256||attacks.candidates.size()>256||unpitched.candidates.size()>256)return std::nullopt;
 FusionScan out;out.incomplete=slides.truncated||links.truncated||attacks.truncated||unpitched.truncated;
 auto validSpan=[&](Tick a,Tick b){return a>=0&&a<b&&b<=timeline.length();};
 auto noteSpan=[&](int a,int b,Tick start,Tick end){
  if(a<1||b<a||std::size_t(b)>src.size()||!validSpan(start,end))return false;
  for(int n=a;n<=b;++n)if(src[std::size_t(n-1)].ambiguous)return false;
  return start>=src[std::size_t(a-1)].start&&end<=src[std::size_t(b-1)].end;
 };
 auto& rows=out.items;
 for(std::size_t i=0;i<src.size();++i){
  const auto* entry=origins.original(timeline,session,src[i].origin);
  if(!entry||entry->source!=src[i])return std::nullopt;
  const auto& v=entry->vibrato;
  if(v.kind!=Kind::vibrato)continue;
  const auto& n=src[i];
  if(entry->reason!=Reason::analysed||!noteSpan(n.origin,n.origin,n.start,n.end)||
     !fusion_detail::unit(v.coverage)||!fusion_detail::nonnegative(v.rateHz)||!fusion_detail::nonnegative(v.excursionCents))return std::nullopt;
  rows.push_back({FusionKind::vibrato,FusionDetector::vibrato,i,n.origin,n.origin,n.start,n.end,0,fusion_detail::strength(v.coverage)});
 }
 for(std::size_t i=0;i<slides.candidates.size();++i){
  const auto& c=slides.candidates[i];const auto& v=c.evidence;
  if(v.kind!=SlideKind::ascending&&v.kind!=SlideKind::descending)continue;
  const bool up=v.kind==SlideKind::ascending;
  if(c.lastOrigin<=c.firstOrigin||!noteSpan(c.firstOrigin,c.lastOrigin,c.startTick,c.endTick)||
     c.fromPitch!=src[std::size_t(c.firstOrigin-1)].pitch||c.toPitch!=src[std::size_t(c.lastOrigin-1)].pitch||
     c.fromPitch==c.toPitch||up!=(c.toPitch>c.fromPitch)||!fusion_detail::unit(v.coverage)||
     !std::isfinite(v.excursionCents)||!fusion_detail::nonnegative(v.transitionMs))return std::nullopt;
  rows.push_back({up?FusionKind::slideUp:FusionKind::slideDown,FusionDetector::slide,i,c.firstOrigin,c.lastOrigin,c.startTick,c.endTick,0,fusion_detail::strength(v.coverage)});
 }
 for(std::size_t i=0;i<links.candidates.size();++i){
  const auto& c=links.candidates[i];const auto& v=c.evidence;
  if(v.kind!=LegatoKind::ascendingLink&&v.kind!=LegatoKind::descendingLink)continue;
  const bool up=v.kind==LegatoKind::ascendingLink;
  if(c.firstOrigin<1||!noteSpan(c.firstOrigin,c.lastOrigin,c.startTick,c.endTick)||c.lastOrigin-c.firstOrigin!=1||
     c.fromPitch!=src[std::size_t(c.firstOrigin-1)].pitch||c.toPitch!=src[std::size_t(c.lastOrigin-1)].pitch||
     c.fromPitch==c.toPitch||up!=(c.toPitch>c.fromPitch)||v.reason!=LegatoReason::linked||
     c.boundaryTick<=c.startTick||c.boundaryTick>=c.endTick||!fusion_detail::unit(v.coverage)||
     !fusion_detail::nonnegative(v.attackRatio)||!fusion_detail::nonnegative(v.energyRatio)||!fusion_detail::nonnegative(v.transitionMs))return std::nullopt;
  rows.push_back({up?FusionKind::linkUp:FusionKind::linkDown,FusionDetector::legato,i,c.firstOrigin,c.lastOrigin,c.startTick,c.endTick,c.boundaryTick,fusion_detail::strength(v.coverage)});
 }
 for(std::size_t i=0;i<attacks.candidates.size();++i){
  const auto& c=attacks.candidates[i];const auto& v=c.evidence;
  if(!noteSpan(c.firstOrigin,c.lastOrigin,c.startTick,c.endTick)||c.lastOrigin-c.firstOrigin>1||
     c.pitch!=src[std::size_t(c.firstOrigin-1)].pitch||c.pitch!=src[std::size_t(c.lastOrigin-1)].pitch||
     c.eventTick<=c.startTick||c.eventTick>=c.endTick||!fusion_detail::nonnegative(v.energyRatio)||
     !fusion_detail::nonnegative(v.periodContrast)||!fusion_detail::nonnegative(v.roughnessRatio)||
     !fusion_detail::unit(v.preResidual)||!fusion_detail::unit(v.postResidual))return std::nullopt;
  rows.push_back({FusionKind::reattack,FusionDetector::reattack,i,c.firstOrigin,c.lastOrigin,c.startTick,c.endTick,c.eventTick,
     fusion_detail::strength(.5*std::clamp(v.periodContrast/.4,0.,1.)+.5*std::clamp((v.energyRatio-1.)/2.,0.,1.))});
 }
 for(std::size_t i=0;i<unpitched.candidates.size();++i){
  const auto& c=unpitched.candidates[i];const int a=c.previousOrigin,b=c.nextOrigin;
  if(a<0||b<0||std::size_t(a)>src.size()||std::size_t(b)>src.size()||
     (a&&b?b-a!=1:a?std::size_t(a)!=src.size():b?b!=1:!src.empty())||
     !validSpan(c.startTick,c.endTick)||c.peakTick<=c.startTick||c.peakTick>=c.endTick||
     (a&&c.startTick<src[std::size_t(a-1)].end)||(b&&c.endTick>src[std::size_t(b-1)].start)||
     !fusion_detail::nonnegative(c.peakRms)||!fusion_detail::nonnegative(c.noiseRms)||!fusion_detail::nonnegative(c.roughness)||
     !fusion_detail::unit(c.periodicity)||!fusion_detail::unit(c.decayRatio)||!fusion_detail::nonnegative(c.referenceRms))return std::nullopt;
  const auto kind=c.kind==UnpitchedKind::ghostLike?FusionKind::ghostLike:c.kind==UnpitchedKind::deadLike?FusionKind::deadLike:FusionKind::percussive;
  rows.push_back({kind,FusionDetector::unpitched,i,a,b,c.startTick,c.endTick,c.peakTick,
     fusion_detail::strength(.5*(1.-c.periodicity)+.5*(1.-c.decayRatio))});
 }
 // Complete slide groups, then strongest same-family candidate win overlap, with stable source-index
 // tie breaking. Cross-family choices use explicit rules, never score races.
 if(out.incomplete){for(auto& r:rows)r.reason=FusionReason::incompleteInput;return out;}
 std::vector<std::size_t> order(rows.size());
 for(std::size_t i=0;i<rows.size();++i)order[i]=i;
 auto priority=[](FusionDetector d){switch(d){case FusionDetector::slide:return 0;case FusionDetector::reattack:return 1;case FusionDetector::legato:return 2;case FusionDetector::vibrato:return 3;case FusionDetector::unpitched:return 4;}return 5;};
 std::sort(order.begin(),order.end(),[&](std::size_t a,std::size_t b){
  const auto& x=rows[a];const auto& y=rows[b];
  // G3.8: a positive complete slide group takes precedence over its
  // positive subgroups, even when a shorter subgroup has higher coverage.
  // Non-overlapping source transitions remain independent.
  const auto extent=[](const FusionItem& r){return r.detector==FusionDetector::slide?r.lastOrigin-r.firstOrigin:0;};
  return std::tuple(priority(x.detector),-extent(x),-x.strength,x.sourceIndex)<
         std::tuple(priority(y.detector),-extent(y),-y.strength,y.sourceIndex);
 });
 const Tick near=Tick(timeline.rate())*256*35/1000;
 std::vector<std::size_t> retained;
 for(const auto idx:order){
  auto& r=rows[idx];
  for(const auto k:retained){
   const auto& p=rows[k];
   if(!fusion_detail::timeOverlap(p,r))continue;
   const bool shared=fusion_detail::originOverlap(p,r);
   if(p.detector==FusionDetector::slide){
    if(r.detector==FusionDetector::slide&&std::max(p.firstOrigin,r.firstOrigin)<std::min(p.lastOrigin,r.lastOrigin))
     r.reason=FusionReason::duplicate;
    else if(r.detector==FusionDetector::legato&&p.firstOrigin<=r.firstOrigin&&r.lastOrigin<=p.lastOrigin)
     r.reason=FusionReason::slideConflict;
    else if((r.detector==FusionDetector::vibrato&&shared)||
            (r.detector==FusionDetector::reattack&&shared&&fusion_detail::inWindow(r.eventTick,p))||
            (r.detector==FusionDetector::unpitched&&fusion_detail::inWindow(r.eventTick,p)))
     r.reason=FusionReason::slideConflict;
   }
   if(p.detector==FusionDetector::reattack&&shared&&std::abs(p.eventTick-r.eventTick)<=near){
    if(r.detector==FusionDetector::legato)r.reason=FusionReason::reattackConflict;
    if(r.detector==FusionDetector::reattack)r.reason=FusionReason::duplicate;
   }
   if(p.detector==FusionDetector::legato&&r.detector==FusionDetector::unpitched&&std::abs(p.eventTick-r.eventTick)<=near)
    r.reason=FusionReason::linkConflict; // gap transient contradicts continuous low-attack link
   if(p.detector==FusionDetector::unpitched&&r.detector==FusionDetector::unpitched)r.reason=FusionReason::duplicate;
   if(p.detector==FusionDetector::legato&&r.detector==FusionDetector::legato&&p.firstOrigin==r.firstOrigin&&p.lastOrigin==r.lastOrigin)
    r.reason=FusionReason::duplicate;
   if(r.reason!=FusionReason::retained)break;
  }
  if(r.reason==FusionReason::retained)retained.push_back(idx);
 }
 return out;
}
}
