#pragma once
#include "AudioTrackerTimeline.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>
#include <utility>

// G3.5: offline acoustic evidence for renewed excitation at the same pitch.
// No splitting, retiming, velocity/keyswitch assignment or realtime processing.
namespace at_evidence {
struct ReattackEvent {
 std::size_t sample=0;
 double energyRatio=0,periodContrast=0,roughnessRatio=0,preResidual=0,postResidual=0;
};
struct ReattackWindow {
 std::vector<ReattackEvent> events;
 bool truncated=false,searchable=false;
};
namespace reattack_detail {
inline double mean(const std::vector<double>& prefix,int a,int b){
 return (prefix[std::size_t(b)]-prefix[std::size_t(a)])/double(b-a);
}
// Estimate a stable DI offset only from voiced flanks spanning complete
// periods. A real quiet interval must not become ringing evidence merely
// because its captured samples contain a constant bias.
template<class Sample>
inline double coherentOffset(const Sample* pcm,std::size_t count,std::size_t left,std::size_t right,std::size_t width){
 if(!pcm||width==0||left>count||right>count||width>count-left||width>count-right||left+width>right)return 0.;
 const auto flank=[&](std::size_t start){
  double mean=0.,power=0.;
  for(std::size_t i=start;i<start+width;++i){const double x=pcm[i];mean+=x;power+=x*x;}
  mean/=width;
  return std::pair<double,double>{mean,std::sqrt(std::max(0.,power/width-mean*mean))};
 };
 const auto a=flank(left),b=flank(right);
 const double rms=std::min(a.second,b.second),offset=(a.first+b.first)*.5;
 if(rms<.005||std::abs(a.first-b.first)>rms*.05||std::abs(offset)<rms*.10||std::abs(offset)>2.*rms)return 0.;
 return offset;
}
// Prefix sums allow a bounded linear pass at a fixed analysis rate for each
// source region. Period residual compares a sample to its previous cycle.
inline std::optional<ReattackWindow> analyse(const float* pcm,std::size_t count,int rate,int pitch,
                                             std::size_t searchStart,std::size_t searchEnd){
 if(!pcm||rate<44100||rate>192000||pitch<23||pitch>71||
    count==0||count>std::size_t(rate)*30||searchStart>searchEnd||searchEnd>=count)return std::nullopt;
 const int dec=std::max(1,rate/12000);
 const double sr=double(rate)/dec;
 const int lag=int(std::lround(sr/(440.*std::pow(2.,(pitch-69.)/12.))));
 const int step=std::max(1,int(std::lround(sr*.002)));
 const int guard=std::max(2*lag+int(sr*.014),int(sr*.055));
 const int n=int(count/std::size_t(dec));
 ReattackWindow out;
 for(std::size_t i=0;i<count;++i)if(!std::isfinite(pcm[i])||std::abs(pcm[i])>16.f)return std::nullopt;
 if(n<=2*guard)return out;
 std::vector<double> signal(std::size_t(n),0.);
 for(int i=0;i<n;++i){
  for(int j=0;j<dec;++j)signal[std::size_t(i)]+=pcm[std::size_t(i)*dec+j];
  signal[std::size_t(i)]/=dec;
 }
 // G3.22: center only this diagnostic copy, never the source PCM.
 const auto cycles=std::size_t(std::llround(2.*sr/(440.*std::pow(2.,(pitch-69.)/12.))));
 if(cycles<=signal.size()/2){
  const double offset=coherentOffset(signal.data(),signal.size(),0,signal.size()-cycles,cycles);
  if(offset!=0.)for(auto& x:signal)x-=offset;
 }
 std::vector<double> power(std::size_t(n)+1,0.),diff(power),norm(power),halfDiff(power),halfNorm(power),rough(power);
 for(int i=0;i<n;++i){
  const auto k=std::size_t(i);
  const double x=signal[k],v=i>=lag?signal[k-lag]:x,u=i>=lag/2?signal[k-lag/2]:x;
  const double dd=i>=2?x-2*signal[k-1]+signal[k-2]:0.;
  power[k+1]=power[k]+x*x;diff[k+1]=diff[k]+(x-v)*(x-v);norm[k+1]=norm[k]+x*x+v*v;
  halfDiff[k+1]=halfDiff[k]+(x-u)*(x-u);halfNorm[k+1]=halfNorm[k]+x*x+u*u;
  rough[k+1]=rough[k]+dd*dd;
 }
 const auto residual=[&](int a,int b){return mean(diff,a,b)/std::max(mean(norm,a,b),1e-12);};
 const auto halfResidual=[&](int a,int b){return mean(halfDiff,a,b)/std::max(mean(halfNorm,a,b),1e-12);};
 const auto texture=[&](int a,int b){return mean(rough,a,b)/std::max(mean(power,a,b),1e-12);};
 const int attackPad=std::max(1,int(sr*.004));
 const int before=std::max(lag,int(sr*.018));
 const int after=std::max(lag,int(sr*.018));
 const int first=std::max(guard,int((searchStart+dec-1)/dec));
 const int last=std::min(n-guard,int(searchEnd/dec));
 if(first>last)return out;
 out.searchable=true;
 const int minSeparation=std::max(2*lag,int(sr*.055));
 double bestScore=0.;
 ReattackEvent best;
 const auto flush=[&](){
  if(bestScore<=0)return;
  if(out.events.size()>=256){out.truncated=true;return;}
  out.events.push_back(best);bestScore=0.;
 };
 for(int k=first;k<=last;k+=step){
  if(bestScore>0&&k-int(best.sample/dec)>=minSeparation){flush();if(out.truncated)break;}
  // Exact same-pitch evidence on either side, away from the disruption.
  const int l0=k-before-attackPad,l1=k-attackPad;
  const int r0=k+lag+attackPad,r1=r0+after;
  const double p=mean(power,l0,l1),tail=mean(power,r0,r1);
  if(p<.000025||tail<.000025)continue;
  const double pre=residual(l0,l1),post=residual(r0,r1);
  if(pre>.16||post>.16||halfResidual(l0,l1)<.10||halfResidual(r0,r1)<.10)continue;
  // A renewed attack must leave sustained energy, not just a click.
  const double renewed=mean(power,k+attackPad,k+attackPad+after);
  const double energy=renewed/p;
  if(energy<1.38||tail<p*.85)continue;
  // Reject lengthy silences even if a new note starts within the search.
  const int quietWidth=std::max(lag,int(sr*.012));
  if(mean(power,k-quietWidth,k)<p*.10)continue;
  const double centre=residual(k,k+lag);
  const double contrast=centre-std::max(pre,post);
  const double baseTexture=std::max(texture(l0,l1),texture(r0,r1));
  const double currentTexture=texture(k-attackPad,k+std::max(attackPad,int(sr*.009)));
  const double roughRatio=currentTexture/std::max(baseTexture,1e-8);
  // A sudden periodic disruption or an accent with a short broadband
  // attack must accompany the level renewal; slow tremolo is not enough.
  if(contrast<.095&&!(contrast>=.025&&roughRatio>=4.&&currentTexture>=.0007))continue;
  const double score=contrast+.055*std::min(energy,5.)+.015*std::min(roughRatio,10.);
  if(score>bestScore){bestScore=score;best={std::size_t(k)*dec,energy,contrast,roughRatio,pre,post};}
 }
 if(!out.truncated)flush();
 return out;
}
}

inline std::optional<ReattackWindow> analyseReattacks(const float* pcm,std::size_t count,int rate,int pitch,
                                                        std::size_t searchStart,std::size_t searchEnd){
 return reattack_detail::analyse(pcm,count,rate,pitch,searchStart,searchEnd);
}
struct ReattackCandidate {
 int firstOrigin=0,lastOrigin=0,pitch=0;
 at_timeline::Tick startTick=0,endTick=0,eventTick=0;
 ReattackEvent evidence;
};
struct ReattackScan {
 std::vector<ReattackCandidate> candidates;
 int scannedRegions=0,unavailableRegions=0;
 bool truncated=false;
};
inline std::optional<ReattackScan> scanSourceReattacks(const at_timeline::Timeline& timeline,
                                     const float* pcm,std::size_t count,int rate){
 using at_timeline::Tick;
 if(!pcm||rate<44100||rate>192000||rate!=timeline.rate()||
    count==0||count>std::size_t(rate)*30||timeline.length()!=Tick(count)*256||
    !at_timeline::Timeline::valid(timeline.source(),timeline.length()))return std::nullopt;
 // A corrupt import cannot yield partial positive evidence.
 for(std::size_t i=0;i<count;++i)if(!std::isfinite(pcm[i])||std::abs(pcm[i])>16.f)return std::nullopt;
 ReattackScan out;
 const Tick second=Tick(rate)*256;
 const auto& src=timeline.source();
 auto scan=[&](const at_timeline::Note& a,const at_timeline::Note& b,Tick begin,Tick end,Tick from,Tick to){
  const auto lo=std::size_t((begin+255)/256),hi=std::size_t(end/256);
  if(lo>=hi||hi>count)return;
  const auto first=std::max(lo,std::size_t((from+255)/256)),last=std::min(hi-1,std::size_t(to/256));
  if(first>last)return;
  ++out.scannedRegions;
  const auto result=analyseReattacks(pcm+lo,hi-lo,rate,a.pitch,first-lo,last-lo);
  if(!result||!result->searchable){++out.unavailableRegions;return;}
  for(const auto& event:result->events){
   if(out.candidates.size()>=256){out.truncated=true;return;}
   out.candidates.push_back({a.origin,b.origin,a.pitch,Tick(lo)*256,Tick(hi)*256,Tick(lo+event.sample)*256,event});
  }
  out.truncated=out.truncated||result->truncated;
 };
 auto eligible=[](const at_timeline::Note& n){return !n.ambiguous&&n.pitch>=23&&n.pitch<=71;};
 for(std::size_t i=0;i<src.size()&&!out.truncated;++i){
  const auto& n=src[i];
  if(!eligible(n))continue;
  // Interior renewals previously missed by note segmentation are diagnostic
  // only. A 75 ms margin reserves the boundary region for pair analysis.
  const Tick margin=second*75/1000;
  if(n.end-n.start>2*margin)scan(n,n,n.start,n.end,n.start+margin,n.end-margin);
  if(i+1==src.size()||out.truncated)continue;
  const auto& b=src[i+1];
  if(!eligible(b)||n.pitch!=b.pitch)continue;
  const Tick gap=b.start-n.end;
  if(gap>second*18/1000){
   // Dense note recovery can leave bookkeeping gaps over ringing PCM.
   // Preserve the G3.17 one-period + 4 ms (32 ms cap) rule for MIDI 28–33.
   // G3.18 native B0–D#1 imports can omit more than two cycles; only
   // those pitches may bridge up to 2.5 periods, capped at 80 ms.
   // G3.22: allow 0.1 ms of boundary discretization at this period
   // limit (native note bins can slightly overshoot the ideal period).
   // Continuous acoustic power and the full reattack detector are required.
   if(n.pitch>33)continue;
   const double hz=440.*std::pow(2.,(n.pitch-69.)/12.);
   const Tick maxGap=n.pitch<28?std::min(second*80/1000,Tick(std::llround(2.5*second/hz))+second/10000):
                     std::min(second*32/1000,Tick(std::llround(second/hz))+second*4/1000);
   if(gap>maxGap)continue;
   const auto a=std::size_t(n.end/256),z=std::size_t((b.start+255)/256);
   const auto flank=std::size_t(rate)*20/1000;
   const auto window=n.pitch<28?std::size_t(std::llround(rate/(4.*hz))):std::size_t(rate)*5/1000;
   const auto stride=n.pitch<28?std::size_t(rate)/1000:window/2;
   if(a<flank||z+flank>count||z<=a||z-a<window||
      n.start>Tick(a-flank)*256||b.end<Tick(z+flank)*256)continue;
   // The wider gap guard uses the same stable-offset proof, with two
   // full cycles wholly inside each original voiced note when available.
   const auto cycles=std::size_t(std::llround(2.*rate/hz));
   double offset=0.;
   const auto noteStart=std::size_t((n.start+255)/256),noteEnd=std::size_t(b.end/256);
   if(a>=noteStart+cycles&&noteEnd>=z+cycles&&noteEnd<=count)
    offset=reattack_detail::coherentOffset(pcm,count,noteStart,noteEnd-cycles,cycles);
   const auto power=[&](std::size_t lo,std::size_t hi){
    double p=0.;for(auto i=lo;i<hi;++i){const double x=pcm[i]-offset;p+=x*x;}
    return p/double(hi-lo);
   };
   const double reference=std::min(power(a-flank,a),power(z,z+flank));
   if(reference<.000025)continue;
   bool continuous=true;
   // At MIDI 23–27 a quarter-period window avoids rejecting a ringing
   // fundamental near a zero crossing; a 1 ms stride still detects short
   // dropouts. Otherwise retain overlapping 5 ms windows. Include the
   // final window and require the same power ratio for every window.
   for(auto i=a;;i=std::min(i+stride,z-window)){
    if(power(i,i+window)<reference*.05){continuous=false;break;}
    if(i==z-window)break;
   }
   if(!continuous)continue;
  }
  // Same-pitch, adjacent original notes only. A short gap may still contain
  // a ringing string; long separated notes do not count as a reattack.
  const Tick mid=n.end+(b.start-n.end)/2;
  const Tick radius=second*120/1000,search=second*35/1000;
  scan(n,b,std::max(n.start,mid-radius),std::min(b.end,mid+radius), std::max(n.start,mid-search),std::min(b.end,mid+search));
 }
 return out;
}
}
