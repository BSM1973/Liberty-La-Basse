#include "../Source/AudioTrackerOriginEvidence.h"
#include "../Source/AudioTrackerSlideEvidence.h"
#include "../Source/AudioTrackerLegatoEvidence.h"
#include "../Source/AudioTrackerReattackEvidence.h"
#include "../Source/AudioTrackerUnpitchedEvidence.h"
#include "../Source/AudioTrackerFusionEvidence.h"
#include <iostream>
#include <limits>
#include <random>
using namespace at_evidence;
using namespace at_timeline;
int main(){
 int checks=0;
 auto require=[&](bool ok,const char* label){++checks;if(!ok)std::cerr<<"G3.7 FAIL "<<label<<'\n';return ok;};
 for(int rate:{44100,48000,96000,192000}){
  auto tick=[&](double v){return Tick(std::llround(v*rate*256));};
  std::vector<float> pcm(std::size_t(rate)*3,0.f);
  // A real vibrato module observation, with deliberately injected competing
  // raw detector records to exercise impossible/rare arbitration cases.
  double phase=0.;
  for(int i=0;i<rate;++i){
   const double t=double(i)/rate, pitch=40.+.36*std::sin(2*3.141592653589793*5*t);
   phase+=2*3.141592653589793*440.*std::pow(2.,(pitch-69.)/12.)/rate;
   pcm[std::size_t(i)]=float(.32*(std::sin(phase)+.25*std::sin(2*phase)));
  }
  Timeline t;
  const Notes src{{0,tick(1),40,85,1,false},{tick(1.02),tick(1.40),42,90,2,false},
   {tick(1.41),tick(1.80),42,90,3,false},{tick(2.02),tick(2.5),45,80,4,false}};
  if(!require(t.reset(Tick(pcm.size())*256,src,rate),"source reset"))return 1;
  auto origins=OriginEvidence::analyse(t,123,pcm.data(),pcm.size(),rate);
  if(!require(origins&&origins->original(t,123,1)->vibrato.kind==Kind::vibrato,"real vibrato evidence"))return 2;
  SlideScan slides;LegatoScan links;ReattackScan attacks;UnpitchedScan gaps;
  // Overlapping same transition: strongest slide retained.
  slides.candidates={{1,2,40,42,tick(.80),tick(1.20),{SlideKind::ascending,200,140,.95,40}},
                     {1,2,40,42,tick(.82),tick(1.22),{SlideKind::ascending,200,150,.88,40}}};
  links.candidates={{1,2,40,42,tick(.82),tick(1.22),tick(1.01),{LegatoKind::ascendingLink,LegatoReason::linked,12,.98,1.,1.,40}}};
  attacks.candidates={{1,1,40,tick(.7),tick(.99),tick(.90),{0,2.,.25,4.,.02,.03}},
    {2,3,42,tick(1.29),tick(1.51),tick(1.405),{0,2.4,.30,4.,.02,.02}},
    {2,3,42,tick(1.30),tick(1.53),tick(1.410),{0,1.8,.15,3.,.03,.03}}};
  gaps.candidates={{3,4,tick(1.86),tick(1.88),tick(1.91),UnpitchedKind::ghostLike,.05,.001,.7,.2,.3,.2},
   {4,0,tick(2.7),tick(2.72),tick(2.75),UnpitchedKind::deadLike,.08,.001,.6,.2,.3,0.},
   {4,0,tick(2.8),tick(2.82),tick(2.85),UnpitchedKind::percussiveCandidate,.15,.001,1.5,.1,.2,0.}};
  const auto stable=t.save();
  auto result=fuseSourceArticulations(t,123,*origins,slides,links,attacks,gaps);
  if(!require(result&&!result->incomplete&&result->items.size()==10&&t.save()==stable,"complete accounting"))return 3;
  const auto& r=result->items;
  if(!require(r[0].reason==FusionReason::slideConflict&&r[1].reason==FusionReason::retained&&r[2].reason==FusionReason::duplicate&&
    r[3].reason==FusionReason::slideConflict&&r[4].reason==FusionReason::slideConflict&&
    r[5].reason==FusionReason::retained&&r[6].reason==FusionReason::duplicate&&
    r[7].reason==FusionReason::retained&&r[8].reason==FusionReason::retained&&r[9].reason==FusionReason::retained,"conflict precedence"))return 4;
  if(!require(t.setNoteProperties(0,43,91,8),"manual edit"))return 5;
  const auto edited=t.save();
  auto same=fuseSourceArticulations(t,123,*origins,slides,links,attacks,gaps);
  if(!require(same&&same->items==r&&t.save()==edited&&t.current()[0].manualArt==8,"edit invariance"))return 6;
  slides.truncated=true;
  auto partial=fuseSourceArticulations(t,123,*origins,slides,links,attacks,gaps);
  if(!require(partial&&partial->incomplete&&std::all_of(partial->items.begin(),partial->items.end(),[](auto x){return x.reason==FusionReason::incompleteInput;}),"fail closed on truncation"))return 7;
  slides.truncated=false;
  if(!require(!fuseSourceArticulations(t,124,*origins,slides,links,attacks,gaps),"wrong session rejected"))return 8;
  auto invalid=gaps;invalid.candidates[0].startTick=tick(1.79);
  if(!require(!fuseSourceArticulations(t,123,*origins,slides,links,attacks,invalid),"overlapping source rejected"))return 9;
  auto corrupt=attacks;corrupt.candidates[0].evidence.energyRatio=std::numeric_limits<double>::quiet_NaN();
  if(!require(!fuseSourceArticulations(t,123,*origins,slides,links,corrupt,gaps),"nonfinite evidence rejected"))return 10;
  // Reattack close to a different-pitch link on its shared source note.
  SlideScan none;
  ReattackScan nearAttack;nearAttack.candidates={{1,1,40,tick(.80),tick(1),tick(.99),{0,2.,.2,3.,.02,.02}}};
  auto near=fuseSourceArticulations(t,123,*origins,none,links,nearAttack,{});
  if(!require(near&&near->items.size()==3&&near->items[0].reason==FusionReason::retained&&
     near->items[1].reason==FusionReason::reattackConflict&&near->items[2].reason==FusionReason::retained,"new attack vetoes low-attack link"))return 11;
  // With no competing slide or reattack, legato remains available.
  auto isolated=fuseSourceArticulations(t,123,*origins,none,links,{},{});
  if(!require(isolated&&isolated->items.size()==2&&isolated->items[1].reason==FusionReason::retained,"independent link"))return 12;
  UnpitchedScan clash;clash.candidates={{1,2,tick(1.002),tick(1.010),tick(1.017),UnpitchedKind::percussiveCandidate,.15,.001,1.5,.1,.2,0.}};
  const auto linkedGap=fuseSourceArticulations(t,123,*origins,none,links,{},clash);
  if(!require(linkedGap&&linkedGap->items.size()==3&&linkedGap->items[2].reason==FusionReason::linkConflict,"transition gap conflict"))return 18;
  // G3.8 regression: a complete positive slide must beat higher-coverage
  // partial windows on either side of an intermediate original note.
  Timeline glide;if(!glide.reset(tick(3),{{tick(.1),tick(.5),40,80,1,false},
   {tick(.5),tick(.8),42,80,2,false},{tick(.8),tick(1.2),44,80,3,false}},rate))return 19;
  auto go=OriginEvidence::analyse(glide,127,pcm.data(),pcm.size(),rate);
  if(!go)return 20;
  SlideScan parts;parts.candidates={{1,2,40,42,tick(.3),tick(.7),{SlideKind::ascending,200,140,.99,40}},
   {2,3,42,44,tick(.6),tick(1.1),{SlideKind::ascending,200,140,.98,40}},
   {1,3,40,44,tick(.3),tick(1.1),{SlideKind::ascending,400,300,.87,40}}};
  const auto whole=fuseSourceArticulations(glide,127,*go,parts,{},{},{});
  if(!require(whole&&whole->items.size()==3&&whole->items[0].reason==FusionReason::duplicate&&
     whole->items[1].reason==FusionReason::duplicate&&whole->items[2].reason==FusionReason::retained,"complete slide wins subgroups"))return 21;
  parts.candidates.pop_back();
  const auto distinct=fuseSourceArticulations(glide,127,*go,parts,{},{},{});
  if(!require(distinct&&distinct->items.size()==2&&distinct->items[0].reason==FusionReason::retained&&
     distinct->items[1].reason==FusionReason::retained,"distinct adjacent slides remain independent"))return 22;
  // A real PCM path through every current detector, then the fusion,
  // with independent vibrato and non-tonal excitation in the same import.
  auto mixed=pcm;std::mt19937 rng(636);std::uniform_real_distribution<double> random(-1,1);
  int last=-1;double held=0.;
  for(std::size_t i=0;i<mixed.size();++i){
   const double time=double(i)/rate,d=time-2.6;
   const int bin=int(time*12000.);
   if(bin!=last){held=random(rng);last=bin;}
   if(d>=0&&d<.065)mixed[i]=float(.38*held*std::min(1.,d/.0015)*std::exp(-d/.013)*std::min(1.,(.065-d)/.004));
  }
  Timeline real;if(!real.reset(tick(3),{src[0]},rate))return 15;
  const auto realState=real.save();
  auto vo=OriginEvidence::analyse(real,126,mixed.data(),mixed.size(),rate);
  auto sl=scanSourceSlides(real,mixed.data(),mixed.size(),rate);
  if(!sl)return 16;
  auto le=scanSourceLegato(real,mixed.data(),mixed.size(),rate,&*sl);
  auto re=scanSourceReattacks(real,mixed.data(),mixed.size(),rate);
  auto un=scanSourceUnpitched(real,mixed.data(),mixed.size(),rate);
  if(!require(vo&&sl&&le&&re&&un,"mixed PCM module scan"))return 16;
  const auto fused=fuseSourceArticulations(real,126,*vo,*sl,*le,*re,*un);
  if(!require(fused&&fused->items.size()==2&&fused->items[0].kind==FusionKind::vibrato&&
     fused->items[1].kind==FusionKind::percussive&&fused->items[0].reason==FusionReason::retained&&
     fused->items[1].reason==FusionReason::retained&&real.save()==realState,"actual mixed PCM fusion"))return 17;
  // G3.9: same immutable source and mixed gestures under polarity inversion
  // and modest global gain changes. No detector thresholds are adjusted.
  for(float gain:{-1.f,.8f,-1.2f}){
   auto transformed=mixed;
   for(auto& x:transformed)x*=gain;
   auto O=OriginEvidence::analyse(real,126,transformed.data(),transformed.size(),rate);
   auto S=scanSourceSlides(real,transformed.data(),transformed.size(),rate);
   if(!O||!S)return 23;
   auto L=scanSourceLegato(real,transformed.data(),transformed.size(),rate,&*S);
   auto R=scanSourceReattacks(real,transformed.data(),transformed.size(),rate);
   auto U=scanSourceUnpitched(real,transformed.data(),transformed.size(),rate);
   if(!L||!R||!U)return 24;
   auto F=fuseSourceArticulations(real,126,*O,*S,*L,*R,*U);
   if(!require(F&&!F->incomplete&&F->items.size()==fused->items.size()&&real.save()==realState,
                "G3.9 polarity/gain accounting"))return 25;
   for(std::size_t i=0;i<F->items.size();++i){
    const auto& a=F->items[i];const auto& b=fused->items[i];
    if(!require(a.kind==b.kind&&a.reason==b.reason&&a.firstOrigin==b.firstOrigin&&
                a.lastOrigin==b.lastOrigin&&std::abs(a.eventTick-b.eventTick)<=tick(.002),
                "G3.9 polarity/gain gesture identity"))return 26;
   }
  }
  Timeline empty;if(!empty.reset(tick(3),{},rate))return 13;
  auto noOrigins=OriginEvidence::analyse(empty,125,pcm.data(),pcm.size(),rate);
  auto noEvents=fuseSourceArticulations(empty,125,*noOrigins,{},{},{},{});
  if(!require(noEvents&&noEvents->items.empty()&&!fuseSourceArticulations(empty,126,*noOrigins,{},{},{},{}),"empty source session"))return 14;
 }
 std::cout<<"G3.9 fusion: "<<checks<<" deterministic checks at four rates; no note mutations or calibrated probabilities\n";
}
