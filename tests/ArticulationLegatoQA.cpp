#include "../Source/AudioTrackerLegatoEvidence.h"
#include <iostream>
#include <random>
#include <limits>
#include <string_view>
using namespace at_evidence;
using namespace at_timeline;
enum Fixture {linked,plucked,detached,slide,steady,vibrato,noise,silence,transientOnly};
static std::vector<float> make(int rate,int from,int to,Fixture mode,double at=.19){
 constexpr double pi=3.14159265358979323846;
 std::vector<float> pcm(std::size_t(rate)*38/100);
 double phase=0;
 std::mt19937 rng(281);std::uniform_real_distribution<double> random(-1,1);
 for(std::size_t i=0;i<pcm.size();++i){
  const double t=double(i)/rate,after=t-at;
  double mix=double(after>=0);
  if(mode==slide)mix=std::clamp((after+.075)/.15,0.,1.);
  if(mode==steady||mode==vibrato)mix=0;
  double pitch=from+(to-from)*mix+(mode==vibrato?.35*std::sin(2*pi*5*t):0.);
  phase+=2*pi*440*std::pow(2.,(pitch-69)/12.)/rate;
  double gain=.36*(1-.12*t/.38);
  if(mode==linked&&after>=0)gain*=.92;
  if(mode==plucked&&after>=0)gain*=1+1.6*std::exp(-after/.012);
  if(mode==detached&&std::abs(after)<.022)gain=0;
  if(mode==noise||mode==silence)gain=0;
  double x=gain*(std::sin(phase)+.28*std::sin(2*phase));
  if((mode==plucked||mode==transientOnly)&&after>=0&&after<.015)x+=(mode==plucked?.17:.09)*std::exp(-after/.005)*random(rng);
  if(mode!=silence)x+=(mode==noise?.08:.002)*random(rng);
  pcm[i]=float(x);
 }
 return pcm;
}
static int dcMatrix(){
 int positive=0,negative=0;
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,28,40,52})
 for(int interval:{1,3,5})for(int direction:{1,-1})for(float dc:{-.24f,.24f})
 for(Fixture mode:{linked,plucked,detached,slide,steady,vibrato,noise,silence,transientOnly}){
  const int from=direction>0?low:low+interval,to=direction>0?low+interval:low;
  auto pcm=make(rate,from,to,mode);
  for(auto& x:pcm)x+=dc;
  const auto saved=pcm;
  const auto r=analyseLegato(pcm.data(),pcm.size(),rate,from,to,std::size_t(rate)*19/100);
  const bool found=r.kind==LegatoKind::ascendingLink||r.kind==LegatoKind::descendingLink,expected=mode==linked;
  if(expected)++positive;else ++negative;
  if(found!=expected||pcm!=saved||(expected&&r.kind!=(direction>0?LegatoKind::ascendingLink:LegatoKind::descendingLink))){
   std::cerr<<"DC link mismatch "<<rate<<" "<<from<<" "<<to<<" "<<dc<<" fixture="<<mode<<" kind="<<int(r.kind)<<" reason="<<int(r.reason)<<"\n";
   return 14;
  }
 }
 std::cout<<"G3.23 signed DC matrix: "<<positive<<" links, "<<negative<<" controls; immutable PCM\n";
 return 0;
}
int main(int argc,char** argv){
 if(argc==2&&std::string_view(argv[1])=="--dc")return dcMatrix();
 if(argc!=1)return 15;
 int positive=0,negative=0;
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,28,40,52})for(int interval:{1,3,5})for(int direction:{1,-1}){
  const int from=direction>0?low:low+interval,to=direction>0?low+interval:low;
  for(Fixture mode:{linked,plucked,detached,slide,steady,vibrato,noise,silence,transientOnly}){
   auto pcm=make(rate,from,to,mode);
   const auto r=analyseLegato(pcm.data(),pcm.size(),rate,from,to,std::size_t(rate)*19/100);
   const bool found=r.kind==LegatoKind::ascendingLink||r.kind==LegatoKind::descendingLink,expected=mode==linked;
   if(expected)++positive;else ++negative;
   if(found!=expected||(expected&&r.kind!=(direction>0?LegatoKind::ascendingLink:LegatoKind::descendingLink))){
    std::cerr<<"Mismatch "<<rate<<" "<<from<<" "<<to<<" fixture="<<mode<<" kind="<<int(r.kind)<<" reason="<<int(r.reason)
     <<" transition="<<r.transitionMs<<" coverage="<<r.coverage<<" attack="<<r.attackRatio<<" energy="<<r.energyRatio<<'\n';return 1;
   }
  }
 }
 // Boundary estimates are not exact: shift the generated transition
 // by 10 ms in each direction and change the amplitude on the whole clip.
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,28,40,52})for(int interval:{1,3,5})for(int direction:{1,-1}){
  const int from=direction>0?low:low+interval,to=direction>0?low+interval:low;
  for(double at:{.18,.20})for(Fixture mode:{linked,plucked,transientOnly,detached,slide}){
   auto pcm=make(rate,from,to,mode,at);
   for(auto& x:pcm)x*=.65f;
   const auto r=analyseLegato(pcm.data(),pcm.size(),rate,from,to,std::size_t(rate)*19/100);
   const bool found=r.kind==LegatoKind::ascendingLink||r.kind==LegatoKind::descendingLink,expected=mode==linked;
   if(expected)++positive;else ++negative;
   if(found!=expected||(expected&&r.kind!=(direction>0?LegatoKind::ascendingLink:LegatoKind::descendingLink))){
    std::cerr<<"Varied transition mismatch "<<rate<<" "<<from<<" "<<to<<" "<<at<<" fixture="<<mode<<" kind="<<int(r.kind)<<" reason="<<int(r.reason)<<" attack="<<r.attackRatio<<" energy="<<r.energyRatio<<'\n';return 10;
   }
  }
 }
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,40}){
  auto pcm=make(rate,low,low+3,linked);
  const Tick end=Tick(pcm.size())*256,middle=Tick(rate)*256*19/100;
  const Notes notes{{0,middle,low,88,1,false},{middle,end,low+3,80,2,false}};
  Timeline t;if(!t.reset(end,notes,rate))return 2;
  const auto state=t.save();const auto samples=pcm;
  const auto scan=scanSourceLegato(t,pcm.data(),pcm.size(),rate);
  if(!scan||scan->truncated||scan->candidates.size()!=1||t.save()!=state||samples!=pcm)return 3;
  const auto& entry=scan->candidates.front();
  if(entry.firstOrigin!=1||entry.lastOrigin!=2||entry.fromPitch!=low||entry.toPitch!=low+3||
     entry.evidence.kind!=LegatoKind::ascendingLink)return 4;
  SlideScan competing;
  competing.candidates.push_back({1,2,low,low+3,0,end,{SlideKind::ascending,300.,200.,1.,40}});
  const auto arbitration=scanSourceLegato(t,pcm.data(),pcm.size(),rate,&competing);
  if(!arbitration||arbitration->candidates.size()!=1||
     arbitration->candidates[0].evidence.kind!=LegatoKind::noLinkEvidence||
     arbitration->candidates[0].evidence.reason!=LegatoReason::slideOverlap||t.save()!=state)return 11;
  if(!t.setNoteProperties(1,44,90,8))return 5;
  const auto changed=t.save();
  const auto edited=scanSourceLegato(t,pcm.data(),pcm.size(),rate);
  if(!edited||edited->candidates.size()!=1||edited->candidates[0].toPitch!=low+3||
     edited->candidates[0].evidence.kind!=entry.evidence.kind||t.save()!=changed||
     t.current()[1].manualArt!=8||t.source()!=notes)return 6;
  auto ambiguous=notes;ambiguous[1].ambiguous=true;
  if(!t.reset(end,ambiguous,rate))return 7;
  const auto skipped=scanSourceLegato(t,pcm.data(),pcm.size(),rate);
  if(!skipped||!skipped->candidates.empty())return 8;
  pcm[0]=std::numeric_limits<float>::quiet_NaN();
  if(analyseLegato(pcm.data(),pcm.size(),rate,40,43,std::size_t(rate)*19/100).kind!=LegatoKind::unavailable||
     scanSourceLegato(t,nullptr,pcm.size(),rate)||scanSourceLegato(t,samples.data(),samples.size()-1,rate)||
     analyseLegato(samples.data(),samples.size(),rate,40,40,std::size_t(rate)*19/100).kind!=LegatoKind::unavailable)return 9;
 }
 // Long fixture shaped like the native import, with boundary jitter.
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,40})for(int sign:{1,-1})for(int shift:{-10,0,10}){
  const int from=sign>0?low:low+4,to=sign>0?low+4:low;
  std::vector<float> pcm(std::size_t(rate)*109/100,0);
  double phase=0;
  for(std::size_t i=std::size_t(rate)*12/100;i<std::size_t(rate)*97/100;++i){
   const double t=double(i)/rate-.12,n=t<.4?from:to;
   phase+=2*3.14159265358979323846*440*std::pow(2.,(n-69)/12)/rate;
   pcm[i]=float(.36*std::sin(phase)+.1*std::sin(2*phase));
  }
  Timeline timeline;const auto tick=[&](double v){return Tick(std::llround(v*rate*256));};
  const auto middle=tick(.52+shift*.001);
  if(!timeline.reset(Tick(pcm.size())*256,{{tick(.12),middle,from,90,1,false},
                 {middle,tick(.97),to,90,2,false}},rate))return 12;
  const auto evidence=scanSourceLegato(timeline,pcm.data(),pcm.size(),rate);
  if(!evidence||evidence->candidates.size()!=1||
     evidence->candidates[0].evidence.kind!=(sign>0?LegatoKind::ascendingLink:LegatoKind::descendingLink))return 13;
 }
 std::cout<<"144 long-fixture and shifted boundary checks passed\n";
 std::cout<<"G3.4 generated PCM: "<<positive+negative<<" cases, "<<positive<<" low-attack links, "<<negative<<" controls; source provenance at four rates\n";
}
