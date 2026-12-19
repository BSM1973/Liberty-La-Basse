#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// G3.1 offline evidence only. A voiced modulation is not a claim about
// fingering or an instruction to trigger a sample-library keyswitch.
namespace at_evidence {
enum class Kind { unavailable, noVibratoEvidence, vibrato };
struct Result {
 Kind kind=Kind::unavailable;
 double rateHz=0, excursionCents=0, coverage=0;
 int frames=0;
};
struct Frame { double cents=0; bool voiced=false; };

// Input frames must be regularly spaced. A gap must not manufacture a cycle.
inline Result classifyVibrato(const std::vector<Frame>& frames,double hopSeconds) {
 Result out;
 if(!std::isfinite(hopSeconds)||hopSeconds<.005||hopSeconds>.020||
    frames.size()<2||frames.size()>6001||(frames.size()-1)*hopSeconds<.30)return out;
 int good=0,best=0,first=0,run=0;
 for(std::size_t i=0;i<frames.size();++i){
  if(frames[i].voiced&&std::isfinite(frames[i].cents)&&std::abs(frames[i].cents)<=100){
   ++good;++run;if(run>best){best=run;first=int(i)+1-run;}
  }else run=0;
 }
 out.coverage=double(good)/frames.size();out.frames=good;
 if(out.coverage<.85||best<2||(best-1)*hopSeconds<.30)return out;
 std::vector<double> sorted;
 for(int i=first;i<first+best;++i)sorted.push_back(frames[std::size_t(i)].cents);
 std::sort(sorted.begin(),sorted.end());
 const double median=sorted[sorted.size()/2];
 const double lo=sorted[sorted.size()/10],hi=sorted[sorted.size()-1-sorted.size()/10];
 out.kind=Kind::noVibratoEvidence;out.excursionCents=hi-lo;
 if(std::abs(median)>40||hi-lo<24||hi-lo>95||median-lo<10||hi-median<10)return out;
 int sign=0;std::vector<int> crossings;
 for(int i=first;i<first+best;++i){
  const double dev=frames[std::size_t(i)].cents-median;
  const int next=dev>=9?1:dev<=-9?-1:0;
  if(!next)continue;
  if(sign&&next!=sign)crossings.push_back(i);
  sign=next;
 }
 if(crossings.size()<5)return out;
 const double half=(crossings.back()-crossings.front())*hopSeconds/(crossings.size()-1);
 const double hz=.5/half;
 if(hz<3||hz>10)return out;
 for(std::size_t i=1;i<crossings.size();++i){
  const double step=(crossings[i]-crossings[i-1])*hopSeconds;
  if(std::abs(step-half)>std::max(2*hopSeconds,.28*half))return out;
 }
 out.kind=Kind::vibrato;out.rateHz=hz;return out;
}

// Examine a single already-recognized note, never mutate its pitch or timing.
// Mono PCM float, native rate; the region must lie entirely inside the note.
// Restrict lag search around its known pitch (no octave inference).
inline Result analyseVibrato(const float* pcm,std::size_t count,int rate,int midiPitch) {
 if(!pcm||rate<44100||rate>192000||midiPitch<23||midiPitch>71||
    count>std::size_t(rate)*30||count<std::size_t(rate)*45/100)return {};
 const int dec=std::max(1,rate/12000);
 const double sr=double(rate)/dec, hz=440*std::pow(2.,(midiPitch-69)/12.);
 std::vector<double> signal;signal.reserve(count/dec);
 for(std::size_t i=0;i+std::size_t(dec)<=count;i+=dec){
  double value=0;
  for(int j=0;j<dec;++j){
   if(!std::isfinite(pcm[i+std::size_t(j)]))return {};
   value+=pcm[i+std::size_t(j)];
  }
  signal.push_back(value/dec);
 }
 for(std::size_t i=(count/std::size_t(dec))*std::size_t(dec);i<count;++i)
  if(!std::isfinite(pcm[i]))return {};
 const double expected=sr/hz;
 const int lagLo=int(std::floor(expected*std::pow(2.,-1./12.)));
 const int lagHi=int(std::ceil(expected*std::pow(2.,1./12.)));
 const int width=int(std::ceil(std::max(sr*.025,expected*2.7)));
 const int hop=int(std::lround(sr*.010));
 if(lagLo<2||hop<1||width<=lagHi||signal.size()<std::size_t(width))return {};
 const auto extract=[&](const std::vector<double>& signal){
 std::vector<Frame> frames;
 std::vector<double> scores(std::size_t(lagHi+2),0);
 for(std::size_t start=0;start+std::size_t(width)<=signal.size();start+=std::size_t(hop)){
  double mean=0,power=0;
  for(int i=0;i<width;++i)mean+=signal[start+std::size_t(i)];
  mean/=width;
  for(int i=0;i<width;++i){const double x=signal[start+std::size_t(i)]-mean;power+=x*x;}
  Frame f;
  if(power/width>=.000025){
   for(int lag=lagLo-1;lag<=lagHi+1;++lag){
    double aa=0,bb=0,ab=0;
    for(int i=0;i<width-lag;++i){
     const double a=signal[start+std::size_t(i)]-mean,b=signal[start+std::size_t(i+lag)]-mean;
     aa+=a*a;bb+=b*b;ab+=a*b;
    }
    scores[std::size_t(lag)]=aa*bb>1e-14?ab/std::sqrt(aa*bb):0;
   }
   int best=lagLo;
   for(int lag=lagLo+1;lag<=lagHi;++lag)if(scores[std::size_t(lag)]>scores[std::size_t(best)])best=lag;
   const double a=scores[std::size_t(best-1)],b=scores[std::size_t(best)],c=scores[std::size_t(best+1)];
   if(b>=.85&&b>=a&&b>=c){
    const double den=a-2*b+c;
    const double offset=std::abs(den)>1e-12?std::clamp(.5*(a-c)/den,-.5,.5):0;
    const double cents=1200*std::log2(expected/(best+offset));
    if(std::isfinite(cents)&&std::abs(cents)<=100)f={cents,true};
   }
  }
  frames.push_back(f);
 }
 return frames;
 };
 const auto rawFrames=extract(signal);
 const auto raw=classifyVibrato(rawFrames,hop/sr);
 // G3.24: periodic changes of harmonic phase can perturb broadband
 // autocorrelation even when the fundamental pitch is stationary.
 // Corroborate the pitch contour with a bounded, symmetric two-pass
 // half-period moving average. Work only on private analysis PCM.
 if(raw.kind==Kind::unavailable||raw.excursionCents<24||raw.excursionCents>95)return raw;
 const int radius=std::max(1,int(std::lround(expected*.25)));
 for(int pass=0;pass<2;++pass){
  if(signal.size()<=std::size_t(2*radius))return raw;
  std::vector<double> prefix(signal.size()+1,0.);
  for(std::size_t i=0;i<signal.size();++i)prefix[i+1]=prefix[i]+signal[i];
  std::vector<double> filtered;filtered.reserve(signal.size()-std::size_t(2*radius));
  for(std::size_t i=std::size_t(radius);i+std::size_t(radius)<signal.size();++i)
   filtered.push_back((prefix[i+radius+1]-prefix[i-radius])/double(2*radius+1));
  signal.swap(filtered);
 }
 // Compensate nominal fundamental attenuation of the two box filters.
 for(auto& x:signal)x*=2.46740110027234;
 const auto fundamentalFrames=extract(signal);
 const auto fundamental=classifyVibrato(fundamentalFrames,hop/sr);
 if(fundamental.kind==Kind::vibrato){
  if(raw.kind==Kind::vibrato&&std::abs(raw.rateHz-fundamental.rateHz)<=.75)return raw;
  // Recover a rhythmically distorted broadband contour only when its
  // independently measured pitch excursions agree with the fundamental.
  const auto shift=std::size_t(std::llround(2.*radius/hop));
  double x=0,y=0,xx=0,yy=0,xy=0;std::size_t n=0;
  for(std::size_t i=0;i<fundamentalFrames.size()&&i+shift<rawFrames.size();++i){
   const auto& a=rawFrames[i+shift];const auto& b=fundamentalFrames[i];
   if(!a.voiced||!b.voiced)continue;
   x+=a.cents;y+=b.cents;xx+=a.cents*a.cents;yy+=b.cents*b.cents;xy+=a.cents*b.cents;++n;
  }
  if(raw.kind==Kind::noVibratoEvidence&&n>=30&&n>=.85*fundamentalFrames.size()){
   const double vx=xx-x*x/n,vy=yy-y*y/n;
   if(vx>0&&vy>0&&(xy-x*y/n)/std::sqrt(vx*vy)>=.75)return fundamental;
  }
 }
 if(raw.kind==Kind::vibrato){
  auto rejected=raw;rejected.kind=Kind::noVibratoEvidence;rejected.rateHz=0;return rejected;
 }
 return raw;
}
}
