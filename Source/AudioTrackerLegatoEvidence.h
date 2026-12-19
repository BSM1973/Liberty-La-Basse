#pragma once
#include "AudioTrackerSlideEvidence.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>
#include <utility>

// G3.4 offline descriptors for abrupt, voiced, low-attack pitch links.
// They are compatible with hammer-on/pull-off, not proof of fingering.
// G3.20 extends the bounded period-adaptive analysis to MIDI 23–27.
// All acoustic thresholds and original source-boundary rules stay intact.
namespace at_evidence {
enum class LegatoKind { unavailable, noLinkEvidence, ascendingLink, descendingLink };
enum class LegatoReason { insufficientEvidence, smoothGlide, separated, newAttack, unstablePitch, linked, slideOverlap };
struct LegatoResult {
 LegatoKind kind=LegatoKind::unavailable;
 LegatoReason reason=LegatoReason::insufficientEvidence;
 double transitionMs=0,coverage=0,attackRatio=0,energyRatio=0;
 int frames=0;
};

inline LegatoResult analyseLegato(const float* pcm,std::size_t count,int rate,int fromPitch,int toPitch,std::size_t boundary){
 LegatoResult out;
 if(!pcm||rate<44100||rate>192000||fromPitch<23||fromPitch>71||toPitch<23||toPitch>71||
    fromPitch==toPitch||std::abs(toPitch-fromPitch)>5||
    count<std::size_t(rate)*18/100||count>std::size_t(rate)*48/100||
    boundary<std::size_t(rate)*7/100||boundary>count||count-boundary<std::size_t(rate)*7/100)return out;
 const int dec=std::max(1,rate/12000);
 const double sr=double(rate)/dec,centre=double(boundary)/rate;
 auto lagFor=[sr](double pitch){return sr/(440.*std::pow(2.,(pitch-69.)/12.));};
 const int low=int(std::floor(lagFor(std::max(fromPitch,toPitch)+.5)));
 const int high=int(std::ceil(lagFor(std::min(fromPitch,toPitch)-.5)));
 const int width=int(std::ceil(std::max(sr*.025,lagFor(std::min(fromPitch,toPitch))*2.0)));
 const int hop=std::max(1,int(std::lround(sr*.005)));
 if(low<2||width<=high+2)return out;
 std::vector<double> signal;signal.reserve(count/dec);
 for(std::size_t i=0;i<count;++i)if(!std::isfinite(pcm[i]))return out;
 for(std::size_t i=0;i+std::size_t(dec)<=count;i+=std::size_t(dec)){
  double value=0;for(int j=0;j<dec;++j)value+=pcm[i+std::size_t(j)];
  signal.push_back(value/dec);
 }
 if(signal.size()<std::size_t(width))return out;
 // G3.23: DC bias must not mask a picked transient or inflate the
 // short-window energy ratio of a continuous low-attack pitch link.
 // Estimate a coherent offset over two periods of each distinct
 // endpoint pitch; center only the local diagnostic analysis buffer.
 const auto left=std::size_t(std::llround(2.*lagFor(fromPitch)));
 const auto right=std::size_t(std::llround(2.*lagFor(toPitch)));
 if(left>0&&right>0&&left+right<=signal.size()&&
    left<=boundary/std::size_t(dec)&&right<=(count-boundary)/std::size_t(dec)){
  const auto flank=[&](std::size_t begin,std::size_t length){
   double mean=0.,power=0.;
   for(std::size_t i=begin;i<begin+length;++i){const double x=signal[i];mean+=x;power+=x*x;}
   mean/=length;
   return std::pair<double,double>{mean,std::sqrt(std::max(0.,power/length-mean*mean))};
  };
  const auto a=flank(0,left),b=flank(signal.size()-right,right);
  const double rms=std::min(a.second,b.second),offset=(a.first+b.first)*.5;
  if(rms>=.005&&std::abs(a.first-b.first)<=rms*.05&&
     std::abs(offset)>=rms*.10&&std::abs(offset)<=2.*rms)
   for(auto& x:signal)x-=offset;
 }

 struct PitchFrame{double time=0,cents=0;bool voiced=false;};
 std::vector<PitchFrame> frames;
 std::vector<double> scores(std::size_t(high+2),0.);
 for(std::size_t start=0;start+std::size_t(width)<=signal.size();start+=std::size_t(hop)){
  PitchFrame f;f.time=(start+.5*width)/sr;
  double mean=0,power=0;
  for(int k=0;k<width;++k)mean+=signal[start+std::size_t(k)];
  mean/=width;
  for(int k=0;k<width;++k){const auto x=signal[start+std::size_t(k)]-mean;power+=x*x;}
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
   if(b>=.82&&b>=a&&b>=c){
    const double den=a-2*b+c;
    const double offset=std::abs(den)>1e-12?std::clamp(.5*(a-c)/den,-.5,.5):0.;
    const double cents=100.*(69.+12.*std::log2(sr/(best+offset)/440.));
    if(std::isfinite(cents)){f.cents=cents;f.voiced=true;}
   }
  }
  frames.push_back(f);
 }
 int good=0;for(const auto& f:frames)if(f.voiced)++good;
 out.frames=good;out.coverage=frames.empty()?0.:double(good)/frames.size();
 if(frames.size()<18||out.coverage<.85)return out;
 const double direction=toPitch>fromPitch?1.:-1.,range=100.*std::abs(toPitch-fromPitch);
 auto progress=[&](const PitchFrame& f){return direction*(f.cents-100.*fromPitch);};
 // At least three stable frames at both endpoint pitches, well apart from
 // the expected event boundary. Do not rely on pitch estimates in a gap.
 int pre=0,post=0;
 for(const auto& f:frames){
  if(f.time<=centre-.055){if(!f.voiced||std::abs(progress(f))>30)return out;++pre;}
  if(f.time>=centre+.055){if(!f.voiced||std::abs(progress(f)-range)>30)return out;++post;}
 }
 if(pre<3||post<3)return out;
 out.kind=LegatoKind::noLinkEvidence;out.reason=LegatoReason::unstablePitch;
 int first=-1,last=-1;bool seenTarget=false;
 for(std::size_t i=0;i<frames.size();++i){
  const auto& f=frames[i];if(!f.voiced)continue;
  const double p=progress(f);
  if(p< -40||p>range+40)return out;
  if(first<0&&p>=range*.20)first=int(i);
  if(first>=0&&last<0&&p>=range*.80){last=int(i);seenTarget=true;}
  if(seenTarget&&p<range*.70)return out;
 }
 if(first<0||last<first)return out;
 const double a=frames[std::size_t(first)].time,b=frames[std::size_t(last)].time;
 out.transitionMs=(b-a)*1000.;
 if(std::abs((a+b)*.5-centre)>.060)return out;
 if(b-a>std::max(.035,1.05*width/sr)){out.reason=LegatoReason::smoothGlide;return out;}
 // Endpoint levels and high-frequency residual are determined on both
 // sides, not by an absolute attack level; transients can veto a candidate.
 const int eWidth=std::max(8,int(std::lround(sr*.012)));
 struct Energy{double time=0,power=0,rough=0;};
 std::vector<Energy> energies;
 for(std::size_t start=2;start+std::size_t(eWidth)<=signal.size();start+=std::size_t(hop)){
  double p=0,r=0;
  for(int j=0;j<eWidth;++j){
   const auto k=start+std::size_t(j);
   const double x=signal[k],dd=x-2*signal[k-1]+signal[k-2];p+=x*x;r+=dd*dd;
  }
  energies.push_back({(start+.5*eWidth)/sr,p/eWidth,p>1e-12?r/p:0.});
 }
 auto median=[](std::vector<double> v){if(v.empty())return 0.;std::sort(v.begin(),v.end());return v[v.size()/2];};
 std::vector<double> beforePower,afterPower,beforeRough,afterRough;
 for(const auto& e:energies){
  if(e.time<a-.045){beforePower.push_back(e.power);beforeRough.push_back(e.rough);}
  if(e.time>b+.045){afterPower.push_back(e.power);afterRough.push_back(e.rough);}
 }
 if(beforePower.size()<3||afterPower.size()<3)return out;
 const double before=median(beforePower),after=median(afterPower),floor=std::min(before,after),peak=std::max(before,after);
 if(floor<.000025){out.kind=LegatoKind::unavailable;out.reason=LegatoReason::insufficientEvidence;return out;}
 const double roughBase=std::max(median(beforeRough),median(afterRough));
 int quiet=0;double maxPower=0,maxRough=0;
 for(const auto& e:energies){
  if(e.time<a-.045||e.time>b+.045)continue;
  quiet=e.power<floor*.045?quiet+1:0;
  if(quiet>=3){out.reason=LegatoReason::separated;return out;}
  maxPower=std::max(maxPower,e.power);
  if(e.power>floor*.1)maxRough=std::max(maxRough,e.rough);
 }
 out.energyRatio=maxPower/peak;
 out.attackRatio=maxRough/std::max(roughBase,1e-8);
 if(peak/floor>3.0||out.energyRatio>2.6||
    (maxRough>.001&&out.attackRatio>4.5)){
  out.reason=LegatoReason::newAttack;return out;
 }
 // Abrupt pitch changes can invalidate a few straddling correlation
 // windows even with continuous energy. Allow at most 15 ms of missing
 // estimates in the tightly bounded transition, never a quiet interval.
 int missing=0;for(const auto& f:frames){
  if(f.time<a-.025||f.time>b+.025)continue;
  missing=f.voiced?0:missing+1;if(missing>3)return out;
 }
 out.kind=direction>0?LegatoKind::ascendingLink:LegatoKind::descendingLink;
 out.reason=LegatoReason::linked;return out;
}

struct LegatoCandidate{
 int firstOrigin=0,lastOrigin=0,fromPitch=0,toPitch=0;
 at_timeline::Tick startTick=0,endTick=0,boundaryTick=0;
 LegatoResult evidence;
};
struct LegatoScan{std::vector<LegatoCandidate> candidates;bool truncated=false;};

// Only adjacent original detections; edits and manual articulation are
// untouched, and the result is never cached between audio imports.
inline std::optional<LegatoScan> scanSourceLegato(const at_timeline::Timeline& timeline,
                                                   const float* pcm,std::size_t count,int rate,const SlideScan* slides=nullptr){
 using at_timeline::Tick;
 if(!pcm||rate<44100||rate>192000||rate!=timeline.rate()||
    count==0||count>std::size_t(rate)*30||timeline.length()!=Tick(count)*256||
    !at_timeline::Timeline::valid(timeline.source(),timeline.length()))return std::nullopt;
 LegatoScan out;const Tick second=Tick(rate)*256;
 const auto& src=timeline.source();
 for(std::size_t i=1;i<src.size();++i){
  const auto& a=src[i-1];const auto& b=src[i];
  const int delta=std::abs(b.pitch-a.pitch);
  if(a.ambiguous||b.ambiguous||a.pitch<23||a.pitch>71||b.pitch<23||b.pitch>71||
     delta<1||delta>5||b.start-a.end>second*6/100)continue;
  const Tick midpoint=a.end+(b.start-a.end)/2;
  const auto lo=std::size_t((std::max(a.start,midpoint-second*20/100)+255)/256);
  const auto hi=std::size_t(std::min(b.end,midpoint+second*20/100)/256);
  const auto middle=std::size_t(midpoint/256);
  if(lo>=middle||middle>=hi||hi-lo<std::size_t(rate)*18/100||
     middle-lo<std::size_t(rate)*7/100||hi-middle<std::size_t(rate)*7/100)continue;
  if(out.candidates.size()>=256){out.truncated=true;break;}
  auto result=analyseLegato(pcm+lo,hi-lo,rate,a.pitch,b.pitch,middle-lo);
  // A positive source-group slide from the same import takes precedence
  // over a competing pair-level link. This is diagnostic only.
  if(slides&&(result.kind==LegatoKind::ascendingLink||result.kind==LegatoKind::descendingLink)){
   for(const auto& slide:slides->candidates){
    if((slide.evidence.kind==SlideKind::ascending||slide.evidence.kind==SlideKind::descending)&&
       slide.firstOrigin<=a.origin&&slide.lastOrigin>=b.origin){
     result.kind=LegatoKind::noLinkEvidence;result.reason=LegatoReason::slideOverlap;break;
    }
   }
  }
  out.candidates.push_back({a.origin,b.origin,a.pitch,b.pitch,Tick(lo)*256,Tick(hi)*256,Tick(middle)*256,result});
 }
 return out;
}
}
