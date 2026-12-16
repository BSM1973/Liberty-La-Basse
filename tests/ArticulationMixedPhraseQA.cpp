// G3.10: composed PCM with independently specified immutable reference notes.
// This exercises the actual five detectors + fusion, not the native importer
// or performed-DI recognition. Nothing is written to musical state.
#include "../Source/AudioTrackerFusionEvidence.h"
#include <iostream>
#include <random>

using namespace at_evidence;
using namespace at_timeline;
namespace {
constexpr double pi=3.14159265358979323846;
enum class Gesture {vibrato,slideUp,slideDown,linkUp,linkDown,reattack,ghost,dead,percussive,steady,click};
struct Expected {FusionKind kind;Tick start,end,event;int first,last;};
struct Phrase {
 int rate;
 explicit Phrase(int sampleRate):rate(sampleRate){}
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
 void add(Gesture g){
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
  const int from=down?44:40,to=down?40:44,dir=down?-1:1;
  for(std::size_t i=0;i<n;++i){
   const double t=double(i)/rate,d=t-.40;
   double v=0;
   if(g==Gesture::vibrato||g==Gesture::steady||slide||link||g==Gesture::reattack){
    double pitch=40.,gain=.32,harmonic=.25,noise=0;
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
     if(t>=.05&&t<.22)v+=.34*std::min({1.,(t-.05)/.004,(.22-t)/.004})*std::sin(2*pi*110*t);
    }
    if(g==Gesture::dead)v+=.38*filt*env;
    if(g==Gesture::percussive)v+=.38*held*env;
    if(g==Gesture::click&&d>=0&&d<.001)v+=.38*held;
   }
   pcm[offset+i]=float(v);
  }
  if(g==Gesture::vibrato||g==Gesture::steady){
   auto a=note(base,at(duration),40);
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
   const auto a=note(base,at(duration),40);
   expected.push_back({FusionKind::reattack,base,at(duration),at(.22),a,a});
  }else if(g==Gesture::ghost||g==Gesture::dead||g==Gesture::percussive){
   if(g==Gesture::ghost)note(at(.05),at(.22),45);
   const auto kind=g==Gesture::ghost?FusionKind::ghostLike:g==Gesture::dead?FusionKind::deadLike:FusionKind::percussive;
   // Neighbor IDs for gaps are derived from independently scheduled notes after assembly.
   expected.push_back({kind,at(.40),at(.465),at(.40),0,0});
  }
  rest(.65); // isolate phrase blocks: test independent multi-event accounting, not overlapping gestures
 }
};

bool run(int rate,int variant){
 Phrase p{rate};p.rest(.20+variant*.037);
 std::vector<Gesture> order{Gesture::vibrato,Gesture::slideUp,Gesture::click,Gesture::linkDown,Gesture::reattack,
   Gesture::ghost,Gesture::steady,Gesture::slideDown,Gesture::linkUp,Gesture::dead,Gesture::percussive,Gesture::reattack};
 if(variant==1)std::reverse(order.begin(),order.end());
 if(variant==2)std::rotate(order.begin(),order.begin()+4,order.end());
 for(auto g:order)p.add(g);
 if(p.expected.size()!=10)return false;
 for(auto& e:p.expected){
  if(e.kind!=FusionKind::ghostLike&&e.kind!=FusionKind::deadLike&&e.kind!=FusionKind::percussive)continue;
  for(auto& n:p.notes){
   if(n.end<=e.event)e.first=n.origin;
   if(n.start>e.event){e.last=n.origin;break;}
  }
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
 if(suppressed==0||localized!=7)return false; // complete slide hypotheses must suppress partials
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
 std::cout<<"G3.10 "<<rate<<" variant="<<variant<<": "<<p.expected.size()<<" matched; 0 FP, 0 FN; "<<f->items.size()<<" audit rows; "<<suppressed<<" suppressed; "<<localized<<"/7 localized within 10 ms; max reference point error="
          <<double(maxPointError)*1000/(rate*256.)<<" ms\n";
 return true;
}
}
int main(){
 for(int rate:{44100,48000,96000,192000})for(int variant=0;variant<3;++variant)if(!run(rate,variant))return 1;
 std::cout<<"G3.10 MIXED SOURCE PCM PASS: 120 reference gestures across 12 phrases, 84/84 localized within 10 ms; no performed-DI certification\n";
}
