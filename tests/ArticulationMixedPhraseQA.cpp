// G3.10: composed PCM with independently specified immutable reference notes.
// This exercises the actual five detectors + fusion, not the native importer
// or performed-DI recognition. Nothing is written to musical state.
#include "../Source/AudioTrackerFusionEvidence.h"
#include <iostream>
#include <random>
#include <string>

using namespace at_evidence;
using namespace at_timeline;
namespace {
constexpr double pi=3.14159265358979323846;
enum class Gesture {vibrato,slideUp,slideDown,linkUp,linkDown,reattack,ghost,dead,percussive,steady,click};
struct Expected {FusionKind kind;Tick start,end,event;int first,last;};
struct Phrase {
 int rate;
 int pitchShift;
 explicit Phrase(int sampleRate,int shift=0):rate(sampleRate),pitchShift(shift){}
 std::vector<float> pcm;
 Notes notes;
 std::vector<Expected> expected;
 Tick tick(double s)const{return Tick(std::llround(s*rate))*256;}
 Tick pos()const{return Tick(pcm.size())*256;}
 void rest(double s){pcm.resize(pcm.size()+std::size_t(std::llround(s*rate)),0.f);}
 int note(Tick begin,Tick end,int pitch){
  const int origin=int(notes.size())+1;
  notes.push_back({begin,end,pitch,90,origin,false});
  return origin;
 }
 void add(Gesture g,double gap=.65,float level=1.f){
  const Tick base=pos();
  const auto at=[&](double s){return base+tick(s);};
  double duration=0;
  if(g==Gesture::vibrato||g==Gesture::steady)duration=1.;
  else if(g==Gesture::slideUp||g==Gesture::slideDown)duration=.85;
  else if(g==Gesture::linkUp||g==Gesture::linkDown)duration=.38;
  else if(g==Gesture::reattack)duration=.44;
  else duration=.80;
  const auto n=std::size_t(std::llround(duration*rate));
  const auto offset=pcm.size();pcm.resize(offset+n);
  std::mt19937 rng(g==Gesture::reattack?535:636);
  std::uniform_real_distribution<double> random(-1,1);
  double phase=0,held=0,filt=0;
  int lastBin=-1;
  const bool slide=g==Gesture::slideUp||g==Gesture::slideDown;
  const bool link=g==Gesture::linkUp||g==Gesture::linkDown;
  const bool down=g==Gesture::slideDown||g==Gesture::linkDown;
  const int from=(down?44:40)+pitchShift,to=(down?40:44)+pitchShift,dir=down?-1:1;
  for(std::size_t i=0;i<n;++i){
   const double t=double(i)/rate,d=t-.40;
   double v=0;
   if(g==Gesture::vibrato||g==Gesture::steady||slide||link||g==Gesture::reattack){
    double pitch=40.+pitchShift,gain=.32,harmonic=.25,noise=0;
    if(g==Gesture::vibrato)pitch+=.36*std::sin(2*pi*5*t);
    if(slide){pitch=from+(to-from)*std::clamp((t-.24)/.32,0.,1.);gain=.36;harmonic=.278;noise=.003*random(rng);}
    if(link){pitch=t<.19?from:to;gain=.36*(1-.12*t/.38)*(t>=.19?.92:1.);harmonic=.28;noise=.002*random(rng);}
    if(g==Gesture::reattack){
     const double age=t-.22;
     gain=.20*(1.-.15*t/.44)*(age>=0?1.+1.75*std::exp(-age/.065):1.);
     harmonic=.28;
     if(age>=0&&age<.014)noise=.20*.7*std::exp(-age/.004)*random(rng);
     noise+=.0002*random(rng);
    }
    phase+=2*pi*440*std::pow(2.,(pitch-69)/12.)/rate;
    v=gain*(std::sin(phase)+harmonic*std::sin(2*phase))+noise;
   }else{
    const int bin=int(t*12000.);
    if(bin!=lastBin){held=random(rng);lastBin=bin;}
    filt+=(1-std::exp(-2*pi*1700/rate))*(held-filt);
    const double env=d>=0&&d<.065?std::min(1.,d/.0015)*std::exp(-d/.013)*std::min(1.,(.065-d)/.004):0.;
    v=.00035*held;
    if(g==Gesture::ghost){
     v+=.38*.16*filt*env;
     if(t>=.05&&t<.22)v+=.34*std::min({1.,(t-.05)/.004,(.22-t)/.004})*std::sin(2*pi*110*std::pow(2.,pitchShift/12.)*t);
    }
    if(g==Gesture::dead)v+=.38*filt*env;
    if(g==Gesture::percussive)v+=.38*held*env;
    if(g==Gesture::click&&d>=0&&d<.001)v+=.38*held;
   }
   pcm[offset+i]=float(v);
  }
  if(g==Gesture::vibrato||g==Gesture::steady){
   auto a=note(base,at(duration),40+pitchShift);
   if(g==Gesture::vibrato)expected.push_back({FusionKind::vibrato,base,at(duration),0,a,a});
  }else if(slide){
   const int a=note(base,at(.28),from);
   for(int k=1;k<4;++k)note(at(.28+(k-1)*.08),at(.28+k*.08),from+k*dir);
   const int b=note(at(.52),at(duration),to);
   expected.push_back({down?FusionKind::slideDown:FusionKind::slideUp,at(.24),at(.56),0,a,b});
  }else if(link){
   const int a=note(base,at(.19),from),b=note(at(.19),at(duration),to);
   expected.push_back({down?FusionKind::linkDown:FusionKind::linkUp,base,at(duration),at(.19),a,b});
  }else if(g==Gesture::reattack){
   const auto a=note(base,at(duration),40+pitchShift);
   expected.push_back({FusionKind::reattack,base,at(duration),at(.22),a,a});
  }else if(g==Gesture::ghost||g==Gesture::dead||g==Gesture::percussive){
   if(g==Gesture::ghost)note(at(.05),at(.22),45+pitchShift);
   const auto kind=g==Gesture::ghost?FusionKind::ghostLike:g==Gesture::dead?FusionKind::deadLike:FusionKind::percussive;
   // Neighbor IDs for gaps are derived from independently scheduled notes after assembly.
   expected.push_back({kind,at(.40),at(.465),at(.40),0,0});
  }
  for(std::size_t i=offset;i<pcm.size();++i)pcm[i]*=level;
  rest(gap); // preserve an independently scheduled inter-gesture gap
 }
};

bool run(int rate,int variant,bool robust=false,float globalGain=1.f, std::size_t offset=0, std::vector<FusionItem>* audit=nullptr,int pitchShift=0,bool lowBass=false,bool lowSlides=false){
 Phrase p{rate,pitchShift};p.rest(.20+variant*.037);
 std::vector<Gesture> order{Gesture::vibrato,Gesture::slideUp,Gesture::click,Gesture::linkDown,Gesture::reattack,
   Gesture::ghost,Gesture::steady,Gesture::slideDown,Gesture::linkUp,Gesture::dead,Gesture::percussive,Gesture::reattack};
 if(lowBass)order={Gesture::vibrato,Gesture::reattack,Gesture::click,Gesture::steady,Gesture::ghost,Gesture::dead,Gesture::percussive,Gesture::reattack};
 if(lowSlides){order.insert(order.begin()+1,Gesture::slideUp);order.insert(order.end()-1,Gesture::slideDown);}
 if(variant==1)std::reverse(order.begin(),order.end());
 if(variant==2)std::rotate(order.begin(),order.begin()+4,order.end());
 for(std::size_t i=0;i<order.size();++i){
  const float level=robust?(i%3==0?.90f:i%3==1?1.10f:1.f):1.f;
  p.add(order[i],robust?.24:.65,level);
 }
 if(robust){
  std::uint32_t seed=31012u+std::uint32_t(variant);
  for(auto& x:p.pcm){seed=1664525u*seed+1013904223u;x+=.00015f*(float(seed>>16)/32767.5f-1.f);}
 }
 if(globalGain!=1.f)for(auto& x:p.pcm){x*=globalGain;if(!std::isfinite(x)||std::abs(x)>1.f)return false;}
 if(p.expected.size()!=std::size_t(lowSlides?8:lowBass?6:10))return false;
 for(auto& e:p.expected){
  if(e.kind!=FusionKind::ghostLike&&e.kind!=FusionKind::deadLike&&e.kind!=FusionKind::percussive)continue;
  for(auto& n:p.notes){
   if(n.end<=e.event)e.first=n.origin;
   if(n.start>e.event){e.last=n.origin;break;}
  }
 }
 // G3.16: translate every source coordinate by the exact inserted samples.
 if(offset){
  const Tick delta=Tick(offset)*256;
  p.pcm.insert(p.pcm.begin(),offset,0.f);
  for(auto& n:p.notes){n.start+=delta;n.end+=delta;}
  for(auto& e:p.expected){e.start+=delta;e.end+=delta;if(e.event)e.event+=delta;}
 }
 Timeline t;
 if(!t.reset(p.pos(),p.notes,rate))return false;
 const auto stable=t.save();const auto samples=p.pcm;
 constexpr std::uint64_t session=310;
 auto o=OriginEvidence::analyse(t,session,p.pcm.data(),p.pcm.size(),rate);
 auto s=scanSourceSlides(t,p.pcm.data(),p.pcm.size(),rate);
 if(!o||!s)return false;
 auto l=scanSourceLegato(t,p.pcm.data(),p.pcm.size(),rate,&*s);
 auto r=scanSourceReattacks(t,p.pcm.data(),p.pcm.size(),rate);
 auto u=scanSourceUnpitched(t,p.pcm.data(),p.pcm.size(),rate);
 if(!l||!r||!u)return false;
 auto f=fuseSourceArticulations(t,session,*o,*s,*l,*r,*u);
 if(!f||f->incomplete||p.pcm!=samples||t.save()!=stable)return false;
 std::vector<bool> used(p.expected.size(),false);
 Tick maxPointError=0;
 std::size_t suppressed=0,localized=0;
 for(const auto& item:f->items){
  if(item.reason!=FusionReason::retained){++suppressed;continue;}
  int match=-1;
  for(std::size_t i=0;i<p.expected.size();++i){
   const auto& e=p.expected[i];
   if(used[i]||e.kind!=item.kind||e.first!=item.firstOrigin||e.last!=item.lastOrigin)continue;
   if(e.event){
    if(std::abs(e.event-item.eventTick)>p.tick(.010))continue;
   }else{
    const Tick overlap=std::max<Tick>(0,std::min(item.endTick,e.end)-std::max(item.startTick,e.start));
    if(overlap*2<e.end-e.start||overlap*4<item.endTick-item.startTick)continue;
   }
   if(match!=-1)return false; // these deliberately isolated reference events must be unambiguous
   match=int(i);
  }
  if(match<0){
   std::cerr<<"FP rate="<<rate<<" variant="<<variant<<" kind="<<int(item.kind)<<" origins="<<item.firstOrigin<<","<<item.lastOrigin
            <<" time="<<double(item.eventTick)/(rate*256.)<<" window="<<double(item.startTick)/(rate*256.)<<","<<double(item.endTick)/(rate*256.)<<'\n';return false;
  }
  const auto& matched=p.expected[std::size_t(match)];
  if(matched.event){++localized;maxPointError=std::max(maxPointError,std::abs(matched.event-item.eventTick));}
  used[std::size_t(match)]=true;
 }
 for(std::size_t i=0;i<used.size();++i)if(!used[i]){
  const auto& e=p.expected[i];
  std::cerr<<"FN rate="<<rate<<" variant="<<variant<<" kind="<<int(e.kind)<<" origins="<<e.first<<","<<e.last
           <<" time="<<double(e.event)/(rate*256.)<<" window="<<double(e.start)/(rate*256.)<<","<<double(e.end)/(rate*256.)<<'\n';return false;
 }
 // A truncated contributing detector must fail closed even when other
 // detectors found independent true gestures. Check every truncation flag.
 if((!lowBass&&suppressed==0)||localized!=std::size_t(lowBass?5:7))return false; // complete slide hypotheses must suppress partials
 auto ts=*s;auto tl=*l;auto tr=*r;auto tu=*u;
 for(int detector=0;detector<4;++detector){
  ts.truncated=detector==0;tl.truncated=detector==1;tr.truncated=detector==2;tu.truncated=detector==3;
  const auto partial=fuseSourceArticulations(t,session,*o,ts,tl,tr,tu);
  if(!partial||!partial->incomplete||partial->items.size()!=f->items.size()||
     !std::all_of(partial->items.begin(),partial->items.end(),[](const auto& a){return a.reason==FusionReason::incompleteInput;})||
     t.save()!=stable)return false;
 }
 // Repeat on the same immutable provenance after a user edit.
 if(!t.setNoteProperties(0,47,83,8))return false;
 const auto edited=t.save();
 auto after=fuseSourceArticulations(t,session,*o,*s,*l,*r,*u);
 if(!after||after->items!=f->items||t.save()!=edited||t.source()!=p.notes)return false;
 if(audit)*audit=f->items;
 std::cout<<(lowSlides?"G3.19 ":lowBass?"G3.18 ":pitchShift?"G3.17 ":offset?"G3.16 ":globalGain!=1.f?"G3.15 ":robust?"G3.12 ":"G3.10 ")<<rate<<" variant="<<variant<<" pitch_shift="<<pitchShift<<" gain="<<globalGain<<": "<<p.expected.size()<<" matched; 0 FP, 0 FN; "<<f->items.size()<<" audit rows; "<<suppressed<<" suppressed; "<<localized<<"/"<<(lowBass?5:7)<<" localized within 10 ms; max reference point error="
          <<double(maxPointError)*1000/(rate*256.)<<" ms\n";
 return true;
}
// No silence: two phase-continuous, oppositely directed pitch links in a
// single voiced phrase. The central note is a shared original origin.
bool continuous(int rate,int direction){
 const auto tick=[&](double v){return Tick(std::llround(v*rate))*256;};
 const int low=40,high=44,a=direction>0?low:high,b=direction>0?high:low;
 const auto length=std::size_t(std::llround(rate*1.14));
 std::vector<float> pcm(length);double phase=0;
 std::uint32_t seed=312u;
 for(std::size_t i=0;i<pcm.size();++i){
  const double time=double(i)/rate,pitch=(time<.38||time>=.76)?a:b;
  phase+=2*pi*440*std::pow(2.,(pitch-69.)/12.)/rate;
  seed=1664525u*seed+1013904223u;
  pcm[i]=float(.29*(std::sin(phase)+.28*std::sin(2*phase)))+.00015f*(float(seed>>16)/32767.5f-1.f);
 }
 Timeline t;
 if(!t.reset(Tick(length)*256,{{0,tick(.38),a,90,1,false},
   {tick(.38),tick(.76),b,90,2,false},{tick(.76),Tick(length)*256,a,90,3,false}},rate))return false;
 const auto stable=t.save();const auto samples=pcm;
 constexpr std::uint64_t session=312;
 auto o=OriginEvidence::analyse(t,session,pcm.data(),pcm.size(),rate);
 auto s=scanSourceSlides(t,pcm.data(),pcm.size(),rate);
 if(!o||!s)return false;
 auto l=scanSourceLegato(t,pcm.data(),pcm.size(),rate,&*s);
 auto r=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
 auto u=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);
 if(!l||!r||!u)return false;
 auto f=fuseSourceArticulations(t,session,*o,*s,*l,*r,*u);
 if(!f||f->incomplete||t.save()!=stable||pcm!=samples)return false;
 bool first=false,second=false;
 const auto up=FusionKind::linkUp,down=FusionKind::linkDown;
 for(const auto& item:f->items){
  if(item.reason!=FusionReason::retained)continue;
  if(!first&&item.firstOrigin==1&&item.lastOrigin==2&&item.kind==(direction>0?up:down)&&
     std::abs(item.eventTick-tick(.38))<=tick(.010))first=true;
  else if(!second&&item.firstOrigin==2&&item.lastOrigin==3&&item.kind==(direction>0?down:up)&&
     std::abs(item.eventTick-tick(.76))<=tick(.010))second=true;
  else {std::cerr<<"G3.12 unexpected continuous evidence "<<rate<<" "<<int(item.kind)<<'\n';return false;}
 }
 if(!first||!second){std::cerr<<"G3.12 missing continuous link "<<rate<<" direction="<<direction<<'\n';return false;}
 return true;
}
}
int main(int argc,char** argv){
 if(argc==2&&std::string(argv[1])=="--low-legato"){
  for(int rate:{44100,48000,96000,192000}){
   int variant=0;
   for(int shift:{-17,-16,-15,-14,-13}){
    if(!run(rate,variant%3,true,1.f,0,nullptr,shift))return 11;
    ++variant;
   }
  }
  std::cout<<"G3.20 LOW REGISTER LEGATO SOURCE PASS: 200 reference gestures, 140/140 points within 10 ms; generated only\n";
  return 0;
 }
 if(argc==2&&std::string(argv[1])=="--low-slides"){
  for(int rate:{44100,48000,96000,192000}){
   int variant=0;
   for(int shift:{-17,-16,-15,-14,-13}){
    if(!run(rate,variant%3,true,1.f,0,nullptr,shift,true,true))return 10;
    ++variant;
   }
  }
  std::cout<<"G3.19 LOW REGISTER SLIDE SOURCE PASS: 160 reference gestures, 100/100 points within 10 ms; generated only\n";
  return 0;
 }
 if(argc==2&&std::string(argv[1])=="--low-b"){
  for(int rate:{44100,48000,96000,192000}){
   int variant=0;
   for(int shift:{-17,-16,-15,-14,-13}){
    if(!run(rate,variant%3,true,1.f,0,nullptr,shift,true))return 9;
    ++variant;
   }
  }
  std::cout<<"G3.18 LOW REGISTER SOURCE PASS: 120 reference gestures, 100/100 points within 10 ms; generated only\n";
  return 0;
 }
 if(argc==2&&std::string(argv[1])=="--register"){
  for(int rate:{44100,48000,96000,192000}){
   int variant=0;
   for(int shift:{-12,-5,7,12}){
    if(!run(rate,variant%3,true,1.f,0,nullptr,shift))return 8;
    ++variant;
   }
  }
  std::cout<<"G3.17 REGISTER SOURCE PASS: 160 reference gestures, 112/112 points within 10 ms; generated only\n";
  return 0;
 }
 if(argc==2&&std::string(argv[1])=="--translated"){
  double largestPoint=0.,largestWindow=0.;
  for(int rate:{44100,48000,96000,192000}){
   std::vector<FusionItem> base;
   if(!run(rate,0,true,1.f,0,&base))return 5;
   for(int ms:{13,37,79}){
    // +/- fractional-decimator offsets, not aligned to analysis frames.
    const std::size_t offset=std::size_t(std::llround(rate*ms/1000.))+1;
    const Tick delta=Tick(offset)*256;
    std::vector<FusionItem> shifted;
    if(!run(rate,0,true,1.f,offset,&shifted)||shifted.size()!=base.size())return 6;
    for(std::size_t i=0;i<base.size();++i){
     const auto& a=base[i];const auto& b=shifted[i];
     const double scale=1000./(rate*256.);
     const double point=std::abs(b.eventTick-(a.eventTick?a.eventTick+delta:0))*scale;
     const double window=std::max(std::abs(b.startTick-a.startTick-delta),std::abs(b.endTick-a.endTick-delta))*scale;
     if(a.kind!=b.kind||a.detector!=b.detector||a.reason!=b.reason||a.sourceIndex!=b.sourceIndex||
        a.firstOrigin!=b.firstOrigin||a.lastOrigin!=b.lastOrigin||std::abs(a.strength-b.strength)>2||
        point>2.||window>4.){
      std::cerr<<"G3.16 shifted audit mismatch rate="<<rate<<" offset="<<offset<<" row="<<i
               <<" point="<<point<<" window="<<window<<" strength="<<a.strength<<","<<b.strength<<'\n';return 7;
     }
     largestPoint=std::max(largestPoint,point);largestWindow=std::max(largestWindow,window);
    }
   }
  }
  std::cout<<"G3.16 TRANSLATED SOURCE PASS: 120 translated references, 84/84 points within 10 ms; max relative point drift="
           <<largestPoint<<" ms, window drift="<<largestWindow<<" ms; generated only\n";
  return 0;
 }
 if(argc==2&&std::string(argv[1])=="--dynamic"){
  for(int rate:{44100,48000,96000,192000}){
   int variant=0;
   for(float gain:{.70f,-.80f,1.15f,-1.10f}){
    if(!run(rate,variant%3,true,gain))return 4;
    ++variant;
   }
  }
  std::cout<<"G3.15 DYNAMIC SOURCE PASS: 160 reference gestures, 112/112 points within 10 ms; generated only\n";
  return 0;
 }
 if(argc==2&&std::string(argv[1])=="--robust"){
  for(int rate:{44100,48000,96000,192000}){
   for(int variant=0;variant<3;++variant)if(!run(rate,variant,true))return 2;
   for(int direction:{-1,1})if(!continuous(rate,direction))return 3;
  }
  std::cout<<"G3.12 ROBUST SOURCE PCM PASS: 136 reference gestures, zero unmatched, generated only\n";
  return 0;
 }
 for(int rate:{44100,48000,96000,192000})for(int variant=0;variant<3;++variant)if(!run(rate,variant))return 1;
 std::cout<<"G3.10 MIXED SOURCE PCM PASS: 120 reference gestures across 12 phrases, 84/84 localized within 10 ms; no performed-DI certification\n";
}
