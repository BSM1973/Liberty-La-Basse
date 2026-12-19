#pragma once
#include "AudioTrackerTimeline.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// G3.6: conservative, offline descriptors of isolated unpitched excitation.
// A ghost/dead-like sound does not prove a player's technique or intention.
namespace at_evidence {
enum class UnpitchedKind { percussiveCandidate, ghostLike, deadLike };
struct UnpitchedCandidate {
 int previousOrigin=0,nextOrigin=0;
 at_timeline::Tick startTick=0,peakTick=0,endTick=0;
 UnpitchedKind kind=UnpitchedKind::percussiveCandidate;
 double peakRms=0,noiseRms=0,roughness=0,periodicity=0,decayRatio=0,referenceRms=0;
};
struct UnpitchedScan {
 std::vector<UnpitchedCandidate> candidates;
 int scannedGaps=0,unavailableGaps=0;
 bool truncated=false;
};
namespace unpitched_detail {
struct EnvelopeFrame{int start=0,end=0;double rms=0;};
inline double sum(const std::vector<double>& p,int a,int b){return p[std::size_t(b)]-p[std::size_t(a)];}
inline double quantile(std::vector<double> v,double q){
 if(v.empty())return 0.;
 const auto k=std::size_t(q*(v.size()-1));
 std::nth_element(v.begin(),v.begin()+k,v.end());return v[k];
}
// Check possible bass fundamentals without inventing a pitch. A periodic
// short note or stable ringing tail vetoes the unpitched hypothesis.
inline double periodicity(const std::vector<double>& x,int a,int b,double sr){
 const int count=b-a;
 const int low=std::max(2,int(std::floor(sr/700.)));
 const int high=std::min(int(sr/30.),count/2);
 double strongest=0.;
 for(int lag=low;lag<=high;++lag){
  double aa=0,bb=0,ab=0,ma=0,mb=0;
  const int m=count-lag;
  for(int i=a;i<b-lag;++i){
   const auto u=x[std::size_t(i)],v=x[std::size_t(i+lag)];
   aa+=u*u;bb+=v*v;ab+=u*v;ma+=u;mb+=v;
  }
  aa-=ma*ma/m;bb-=mb*mb/m;ab-=ma*mb/m;
  if(aa*bb>1e-14)strongest=std::max(strongest,std::clamp(ab/std::sqrt(aa*bb),0.,1.));
 }
 return strongest;
}
}

inline std::optional<UnpitchedScan> scanSourceUnpitched(const at_timeline::Timeline& timeline,
                                     const float* pcm,std::size_t count,int rate){
 using at_timeline::Tick;
 if(!pcm||rate<44100||rate>192000||timeline.rate()!=rate||
    count==0||count>std::size_t(rate)*30||timeline.length()!=Tick(count)*256||
    !at_timeline::Timeline::valid(timeline.source(),timeline.length()))return std::nullopt;
 for(std::size_t i=0;i<count;++i)if(!std::isfinite(pcm[i])||std::abs(pcm[i])>16.f)return std::nullopt;
 const int dec=std::max(1,rate/12000),n=int(count/std::size_t(dec));
 const double sr=double(rate)/dec;
 std::vector<double> x(std::size_t(n),0.),power(std::size_t(n)+1,0.),diff(power);
 for(int i=0;i<n;++i){
  auto& v=x[std::size_t(i)];
  for(int j=0;j<dec;++j)v+=pcm[std::size_t(i)*dec+j];
  v/=dec;
 }
 // G3.25: estimate stable DI bias from quiet, non-overlapping 10 ms
 // blocks, independent of the source note segmentation. Do not treat
 // high-energy voiced blocks as baseline evidence or high-pass the PCM.
 const int block=std::max(1,int(std::lround(sr*.010)));
 std::vector<double> quietMeans;
 int firstQuiet=-1,lastQuiet=-1;
 for(int a=0;a+block<=n;a+=block){
  double mean=0.,square=0.;
  for(int j=a;j<a+block;++j){const double v=x[std::size_t(j)];mean+=v;square+=v*v;}
  mean/=block;
  if(std::max(0.,square/block-mean*mean)<=.0015*.0015){
   quietMeans.push_back(mean);if(firstQuiet<0)firstQuiet=a;lastQuiet=a;
  }
 }
 if(quietMeans.size()>=3&&lastQuiet-firstQuiet>=int(sr*.050)){
  const double bias=unpitched_detail::quantile(quietMeans,.50);
  // A changing baseline must not be interpreted as a constant offset.
  const auto agreeing=std::count_if(quietMeans.begin(),quietMeans.end(),[&](double v){return std::abs(v-bias)<=.0005;});
  if(std::abs(bias)>=.0025&&std::abs(bias)<=.5&&double(agreeing)>=.95*quietMeans.size())
   for(auto& v:x)v-=bias;
 }
 for(int i=0;i<n;++i){
  const double v=x[std::size_t(i)],d=i?v-x[std::size_t(i-1)]:0.;
  power[std::size_t(i+1)]=power[std::size_t(i)]+v*v;
  diff[std::size_t(i+1)]=diff[std::size_t(i)]+d*d;
 }
 UnpitchedScan out;
 const int hop=std::max(1,int(std::lround(sr*.002))),width=std::max(hop,int(std::lround(sr*.005)));
 const int quiet=int(std::ceil(sr*.010));
 const auto& src=timeline.source();
 // Inward rounding preserves immutable source spans. Do not assign pitch
 // to an unpitched event or overwrite even an ambiguous source note.
 auto toStart=[&](Tick t){return int((t+Tick(dec)*256-1)/(Tick(dec)*256));};
 auto toEnd=[&](Tick t){return int(t/(Tick(dec)*256));};
 auto toTick=[&](int i){return Tick(i)*dec*256;};
 auto rms=[&](int a,int b){return std::sqrt(std::max(0.,unpitched_detail::sum(power,a,b)/double(b-a)));};
 auto reference=[&](const at_timeline::Note* note,Tick edge){
  if(!note||note->ambiguous||note->pitch<23||note->pitch>76)return 0.;
  const Tick distance=std::min(std::abs(edge-note->start),std::abs(edge-note->end));
  if(distance>Tick(rate)*256*35/100)return 0.;
  const int a=toStart(note->start),b=std::min(n,toEnd(note->end));
  const int w=int(sr*.040);
  if(b-a<w)return 0.;
  const int mid=a+(b-a)/2;
  return rms(mid-w/2,mid-w/2+w);
 };
 for(std::size_t i=0;i<=src.size()&&!out.truncated;++i){
  const auto* previous=i?&src[i-1]:nullptr;
  const auto* next=i<src.size()?&src[i]:nullptr;
  const int lo=previous?toStart(previous->end):0;
  const int hi=next?std::min(n,toEnd(next->start)):n;
  if(hi<=lo)continue;
  ++out.scannedGaps;
  if(hi-lo<2*quiet+width+int(sr*.012)){++out.unavailableGaps;continue;}
  std::vector<unpitched_detail::EnvelopeFrame> frames;
  std::vector<double> levels;
  for(int k=lo;k+width<=hi;k+=hop){
   const double value=rms(k,k+width);
   frames.push_back({k,k+width,value});levels.push_back(value);
  }
  const double floor=unpitched_detail::quantile(levels,.20);
  const double low=std::max(.0025,3.*floor),high=std::max(.005,5.*floor);
  // Hysteresis with at most 4 ms of internal dropout. Long active spans
  // are not divided artificially into individual musical events.
  for(std::size_t j=0;j<frames.size();){
   if(frames[j].rms<low){++j;continue;}
   const std::size_t first=j;
   std::size_t last=j,peak=j;
   for(++j;j<frames.size();++j){
    if(frames[j].rms>=low){
     last=j;if(frames[j].rms>frames[peak].rms)peak=j;
    }else if(j-last>2)break;
   }
   const int a=frames[first].start,b=frames[last].end,k=frames[peak].start+width/2;
   const double duration=(b-a)/sr,peakRms=frames[peak].rms;
   if(duration<.012||duration>.105||peakRms<high||
      a-lo<quiet||hi-b<quiet||k-a>sr*.022)continue;
   // Isolation on both sides: rejects a release tail, joined note onset,
   // sustained background noise and edge/cut artifacts.
   if(rms(a-quiet,a)>low||rms(b,b+quiet)>low)continue;
   const int quarter=std::max(1,(b-a)/4);
   const double early=rms(a,a+quarter),late=rms(b-quarter,b);
   const double decay=late/std::max(early,1e-9);
   if(decay>.65)continue;
   const double rough=unpitched_detail::sum(diff,a,b)/std::max(unpitched_detail::sum(power,a,b),1e-12);
   if(rough<.12||rough>3.9)continue;
   const double periodic=unpitched_detail::periodicity(x,a,b,sr);
   if(periodic>.76)continue;
   // A narrowband/ringing component can sometimes hide beneath an attack.
   // Check both the full event and its post-attack interval when long enough.
   if(b-k>int(sr*.025)&&unpitched_detail::periodicity(x,k,b,sr)>.80)continue;
   const auto start=toTick(a),end=toTick(b),peakTick=toTick(k);
   const double ref=std::max(reference(previous,start),reference(next,end));
   auto kind=UnpitchedKind::percussiveCandidate;
   if(ref>=.012&&peakRms<=.50*ref)kind=UnpitchedKind::ghostLike;
   else if(duration<=.075&&rough<=1.05&&decay<=.50)kind=UnpitchedKind::deadLike;
   if(out.candidates.size()>=256){out.truncated=true;break;}
   out.candidates.push_back({previous?previous->origin:0,next?next->origin:0,start,peakTick,end,kind,peakRms,floor,rough,periodic,decay,ref});
  }
 }
 return out;
}
}
