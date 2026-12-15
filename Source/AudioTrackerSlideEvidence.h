#pragma once
#include "AudioTrackerTimeline.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

// G3.3 conservative offline acoustic slide evidence. A continuous glide
// does not prove a left-hand technique, and cannot assign a MIDI keyswitch.
namespace at_evidence {
enum class SlideKind { unavailable, noSlideEvidence, ascending, descending };
struct SlideResult {
 SlideKind kind=SlideKind::unavailable;
 double excursionCents=0,transitionMs=0,coverage=0;
 int frames=0;
};
struct SlideFrame { double cents=0; bool voiced=false; };

inline SlideResult classifySlide(const std::vector<SlideFrame>& frames,double hopSeconds,
                                 double windowSeconds,int fromPitch,int toPitch){
 SlideResult result;
 if(fromPitch<28||fromPitch>71||toPitch<28||toPitch>71)return result;
 const int distance=std::abs(toPitch-fromPitch);
 if(distance<2||distance>7||
    !std::isfinite(hopSeconds)||hopSeconds<.005||hopSeconds>.020||
    !std::isfinite(windowSeconds)||windowSeconds<.020||windowSeconds>.085||
    frames.size()<20||frames.size()>250)return result;
 const double direction=toPitch>fromPitch?1.:-1.,range=100.*distance;
 const double origin=100.*fromPitch;
 std::vector<double> progress;progress.reserve(frames.size());
 int valid=0;
 for(const auto& frame:frames){
  const double p=direction*(frame.cents-origin);
  const bool good=frame.voiced&&std::isfinite(p)&&p>=-50&&p<=range+50;
  if(good)++valid;
  progress.push_back(good?p:0.);
 }
 result.frames=valid;result.coverage=double(valid)/frames.size();
 // A gap of missing pitch may conceal a new attack. Do not bridge it.
 if(valid!=int(frames.size()))return result;
 result.kind=SlideKind::noSlideEvidence;
 // Require stable evidence at both supplied endpoint pitches.
 const int stable=std::max(3,int(std::ceil(.04/hopSeconds)));
 if(int(frames.size())<2*stable+5)return result;
 for(int k=0;k<stable;++k)
  if(std::abs(progress[std::size_t(k)])>35||
     std::abs(progress[progress.size()-1-std::size_t(k)]-range)>35)return result;
 const auto first=std::find_if(progress.begin(),progress.end(),[range](double x){return x>=range*.15;});
 if(first==progress.end())return result;
 const auto last=std::find_if(first,progress.end(),[range](double x){return x>=range*.85;});
 if(last==progress.end())return result;
 const int lo=int(first-progress.begin()),hi=int(last-progress.begin());
 const double duration=(hi-lo)*hopSeconds;
 // A finite pitch-analysis window smears instantaneous transitions.
 // Demand a substantially longer internal sweep, not just blurred steps.
 if(lo<stable||hi>int(progress.size())-stable||duration<std::max(.10,1.8*windowSeconds)||duration>.50)return result;
 double backtrack=0;
 for(int i=1;i<int(progress.size());++i){
  const double delta=progress[std::size_t(i)]-progress[std::size_t(i-1)];
  if(delta>std::max(38.,range*.15)||delta< -18.)return result;
  if(i>=lo&&i<=hi&&delta<0)backtrack-=delta;
 }
 if(backtrack>range*.08)return result;
 const double meanStep=(progress[std::size_t(hi)]-progress[std::size_t(lo)])/(hi-lo);
 // Compare two-hop slopes to suppress estimator phase ripple while
 // rejecting the fast/flat alternation of a stepped pitch trajectory.
 double stepSquared=0.;
 for(int i=lo+2;i<=hi;++i){const double d=(progress[std::size_t(i)]-progress[std::size_t(i-2)])*.5-meanStep;stepSquared+=d*d;}
 if(meanStep<=0||std::sqrt(stepSquared/(hi-lo-1))>meanStep*.17)return result;
 // Require intermediate pitches across all four interior bands and
 // disallow long flat plateaus characteristic of chromatic staircases.
 int bands[4]={};const int plateauFrames=std::max(3,int(std::ceil(.028/hopSeconds)));
 for(int i=lo;i<=hi;++i){
  const double v=progress[std::size_t(i)]/range;
  if(v>=.2&&v<.8)++bands[std::min(3,int((v-.2)/.15))];
  if(i>=lo+plateauFrames&&
     progress[std::size_t(i)]-progress[std::size_t(i-plateauFrames)]<range*.045)return result;
 }
 for(int n:bands)if(n<1)return result;
 result.kind=direction>0?SlideKind::ascending:SlideKind::descending;
 result.excursionCents=direction*(progress.back()-progress.front());
 result.transitionMs=duration*1000.;
 return result;
}

// The input is a bounded mono PCM region with known endpoint pitches.
inline SlideResult analyseSlide(const float* pcm,std::size_t count,int rate,int fromPitch,int toPitch){
 if(!pcm||rate<44100||rate>192000||fromPitch<28||fromPitch>71||toPitch<28||toPitch>71||
    std::abs(toPitch-fromPitch)<2||std::abs(toPitch-fromPitch)>7||
    count<std::size_t(rate)*25/100||count>std::size_t(rate)*12/10)return {};
 const int dec=std::max(1,rate/12000);
 const double sr=double(rate)/dec;
 auto lagFor=[sr](double pitch){return sr/(440.*std::pow(2.,(pitch-69.)/12.));};
 const int low=int(std::floor(lagFor(std::max(fromPitch,toPitch)+.6)));
 const int high=int(std::ceil(lagFor(std::min(fromPitch,toPitch)-.6)));
 const int width=int(std::ceil(std::max(sr*.025,lagFor(std::min(fromPitch,toPitch))*1.8)));
 const int hop=int(std::lround(sr*.010));
 if(low<2||width<=high+2||hop<1)return {};
 std::vector<double> signal;signal.reserve(count/dec);
 for(std::size_t i=0;i<count;++i)if(!std::isfinite(pcm[i]))return {};
 for(std::size_t i=0;i+std::size_t(dec)<=count;i+=std::size_t(dec)){
  double value=0;for(int j=0;j<dec;++j)value+=pcm[i+std::size_t(j)];
  signal.push_back(value/dec);
 }
 if(signal.size()<std::size_t(width))return {};
 // A deep local envelope dip may indicate a separated attack even if the
 // pitch estimate spans both sides of that gap.
 const int energyHop=std::max(1,int(std::lround(sr*.005)));
 std::vector<double> energy;
 for(std::size_t i=0;i+std::size_t(energyHop)<=signal.size();i+=std::size_t(energyHop)){
  double p=0;for(int j=0;j<energyHop;++j){double x=signal[i+std::size_t(j)];p+=x*x;}
  energy.push_back(p/energyHop);
 }
 auto sorted=energy;std::sort(sorted.begin(),sorted.end());
 if(sorted.empty()||sorted[sorted.size()/2]<.000025)return {};
 const auto median=sorted[sorted.size()/2];
 int quiet=0;
 for(double p:energy){quiet=p<median*.025?quiet+1:0;if(quiet>=3)return {};}
 std::vector<SlideFrame> frames;
 std::vector<double> scores(std::size_t(high+2),0.);
 for(std::size_t start=0;start+std::size_t(width)<=signal.size();start+=std::size_t(hop)){
  double mean=0,power=0;
  for(int k=0;k<width;++k)mean+=signal[start+std::size_t(k)];
  mean/=width;
  for(int k=0;k<width;++k){const auto x=signal[start+std::size_t(k)]-mean;power+=x*x;}
  SlideFrame frame;
  if(power/width>=.000025){
   for(int lag=low-1;lag<=high+1;++lag){
    double aa=0,bb=0,ab=0;
    for(int k=0;k<width-lag;++k){
     const double a=signal[start+std::size_t(k)]-mean,b=signal[start+std::size_t(k+lag)]-mean;
     aa+=a*a;bb+=b*b;ab+=a*b;
    }
    scores[std::size_t(lag)]=aa*bb>1e-14?ab/std::sqrt(aa*bb):0.;
   }
   int best=low;for(int lag=low+1;lag<=high;++lag)if(scores[std::size_t(lag)]>scores[std::size_t(best)])best=lag;
   const double a=scores[std::size_t(best-1)],b=scores[std::size_t(best)],c=scores[std::size_t(best+1)];
   if(b>=.86&&b>=a&&b>=c){
    const double den=a-2*b+c;
    const double offset=std::abs(den)>1e-12?std::clamp(.5*(a-c)/den,-.5,.5):0.;
    const double hz=sr/(best+offset),cents=100.*(69.+12.*std::log2(hz/440.));
    if(std::isfinite(cents))frame={cents,true};
   }
  }
  frames.push_back(frame);
 }
 return classifySlide(frames,hop/sr,width/sr,fromPitch,toPitch);
}

struct SlideCandidate {
 int firstOrigin=0,lastOrigin=0,fromPitch=0,toPitch=0;
 at_timeline::Tick startTick=0,endTick=0;
 SlideResult evidence;
};
struct SlideScan {std::vector<SlideCandidate> candidates;bool truncated=false;};

// Source-only scan; candidate endpoints are immutable origin indices.
// Intermediate source notes may belong to a continuous trajectory; never
// join them or reinterpret the note transcription. Limit offline work.
inline std::optional<SlideScan> scanSourceSlides(const at_timeline::Timeline& timeline,
                                                 const float* pcm,std::size_t count,int rate){
 using at_timeline::Tick;
 if(!pcm||rate<44100||rate>192000||rate!=timeline.rate()||
    count==0||count>std::size_t(rate)*30||timeline.length()!=Tick(count)*256||
    !at_timeline::Timeline::valid(timeline.source(),timeline.length()))return std::nullopt;
 SlideScan out;
 const Tick second=Tick(rate)*256;
 const auto& src=timeline.source();
 for(std::size_t i=0;i<src.size();++i){
  const auto& first=src[i];
  if(first.ambiguous||first.pitch<28||first.pitch>71||first.end-first.start<second*8/100)continue;
  for(std::size_t j=i+1;j<src.size()&&j-i<=7;++j){
   const auto& prior=src[j-1];const auto& last=src[j];
   const int delta=last.pitch-first.pitch,step=last.pitch-prior.pitch;
   if(last.ambiguous||last.pitch<28||last.pitch>71||last.start-prior.end>second*8/100||
      step==0||std::abs(delta)>7||(delta>0)!=(step>0)||
      (j>i+1&&(prior.pitch>first.pitch)!=(step>0)))break;
   if(last.start-first.end>second*6/10)break;
   if(std::abs(delta)<2||last.end-last.start<second*8/100)continue;
   const auto a=std::size_t((std::max(first.start,first.end-second/4)+255)/256);
   const auto b=std::size_t(std::min(last.end,last.start+second/4)/256);
   if(b<=a||b-a<std::size_t(rate)/4||b-a>std::size_t(rate)*12/10)continue;
   if(out.candidates.size()>=128){out.truncated=true;return out;}
   out.candidates.push_back({first.origin,last.origin,first.pitch,last.pitch,Tick(a)*256,Tick(b)*256,
                             analyseSlide(pcm+a,b-a,rate,first.pitch,last.pitch)});
  }
 }
 return out;
}
}
