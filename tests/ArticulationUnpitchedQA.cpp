// Mirror Plugin.cpp QA include order: catch collisions between detector headers.
#include "../Source/AudioTrackerOriginEvidence.h"
#include "../Source/AudioTrackerSlideEvidence.h"
#include "../Source/AudioTrackerLegatoEvidence.h"
#include "../Source/AudioTrackerReattackEvidence.h"
#include "../Source/AudioTrackerUnpitchedEvidence.h"
#include <iostream>
#include <limits>
#include <random>
#include <string_view>
using namespace at_evidence;
using namespace at_timeline;
enum Fixture { ghost,dead,percussive,steady,shortPitch,lowPitch,vibrato,click,silence,noise,slowRub,release,dc,brightPitch };
static std::vector<float> make(int rate,Fixture mode,double at,double level,bool context){
 constexpr double pi=3.14159265358979323846;
 std::vector<float> pcm(std::size_t(rate)*8/10);
 std::mt19937 rng(636);std::uniform_real_distribution<double> random(-1,1);
 double filt=0,phase=0,held=0;
 int last=-1;
 for(std::size_t i=0;i<pcm.size();++i){
  const double t=double(i)/rate,d=t-at;
  const int bin=int(t*12000.);
  if(bin!=last){held=random(rng);last=bin;}
  // A rate-invariant colored broadband excitation.
  const double alpha=1-std::exp(-2*pi*1700/rate);
  filt+=alpha*(held-filt);
  const double envelope=d>=0&&d<.065?std::min(1.,d/.0015)*std::exp(-d/.013)*std::min(1.,(.065-d)/.004):0.;
  double value=.00035*held;
  const double f=mode==lowPitch?41.2:110.;
  phase+=2*pi*f*std::pow(2.,(mode==vibrato?.35*std::sin(2*pi*5*t):0.)/12)/rate;
  if(mode==ghost)value+=level*.16*filt*envelope;
  if(mode==dead)value+=level*filt*envelope;
  if(mode==percussive)value+=level*held*envelope;
  if(mode==shortPitch||mode==lowPitch)value+=level*std::sin(phase)*envelope;
  if(mode==brightPitch)value+=level*(.65*std::sin(phase)+.35*std::sin(5*phase)+.30*std::sin(9*phase))*envelope;
  if(mode==steady||mode==vibrato)value+=level*std::sin(phase);
  if(mode==click&&d>=0&&d<.001)value+=level*held;
  if(mode==noise)value+=level*.3*held;
  if(mode==slowRub&&d>=-.05&&d<.09)value+=level*filt*std::max(0.,1-std::abs(d-.02)/.07);
  if(mode==release&&d<0)value+=level*std::sin(phase)*std::min(1.,-d/.03);
  if(mode==dc)value+=level;
  if(mode==silence)value=0;
  if(context&&t>=.05&&t<.22){
   const double fade=std::min({1.,(t-.05)/.004,(.22-t)/.004});
   value+=.34*fade*std::sin(2*pi*110*t);
  }
  pcm[i]=float(value);
 }
 return pcm;
}
static int dcMatrix(){
 int pos=0,neg=0;
 for(int rate:{44100,48000,96000,192000})for(double level:{.18,.28,.38})for(double at:{.36,.40,.44})for(float dcOffset:{-.06f,-.015f,.015f,.06f})
 for(Fixture mode:{ghost,dead,percussive,steady,shortPitch,lowPitch,vibrato,click,silence,noise,slowRub,release,dc,brightPitch}){
  bool ctx=mode==ghost;auto pcm=make(rate,mode,at,level,ctx);for(auto& x:pcm)x+=dcOffset;
  Timeline t;auto tick=[&](double s){return Tick(std::llround(s*rate*256));};Notes notes;if(ctx)notes.push_back({tick(.05),tick(.22),45,90,1,false});if(!t.reset(Tick(pcm.size())*256,notes,rate))return 2;
  const auto saved=pcm;const auto state=t.save();
  auto r=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);bool expected=mode==ghost||mode==dead||mode==percussive;if(expected)++pos;else ++neg;
  if(!r||r->truncated||pcm!=saved||t.save()!=state||r->candidates.size()!=std::size_t(expected)||(expected&&(r->candidates[0].kind!=(mode==ghost?UnpitchedKind::ghostLike:mode==dead?UnpitchedKind::deadLike:UnpitchedKind::percussiveCandidate)||std::abs(double(r->candidates[0].peakTick)/(rate*256.)-at)>.025))){
   std::cerr<<rate<<" "<<level<<" "<<at<<" "<<dcOffset<<" "<<mode<<" "<<(r?r->candidates.size():999)<<"\n";return 16;
  }
 }
 // Offset-only steps, pulses, drift and alternating plateaus are not
 // acoustic ghost/dead notes. A nonstationary baseline cannot be centered.
 for(int rate:{44100,48000,96000,192000})for(float dcOffset:{-.06f,.06f})for(int mode=0;mode<4;++mode){
  std::vector<float> pcm(std::size_t(rate)*8/10);
  for(std::size_t i=0;i<pcm.size();++i){
   const double t=double(i)/rate;
   pcm[i]=dcOffset*float(mode==0?(t>.4):mode==1?(t>.4&&t<.45):mode==2?t/.8:((int(t/.1)%2)==0));
  }
  Timeline t;if(!t.reset(Tick(pcm.size())*256,{},rate))return 17;
  const auto r=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);
  if(!r||!r->candidates.empty())return 18;
 }
 std::cout<<"G3.25 DC robustness: "<<pos<<" positives, "<<neg<<" controls, 32 offset-only controls; immutable PCM\n";
 return 0;
}

int main(int argc,char** argv){
 if(argc==2&&std::string_view(argv[1])=="--dc")return dcMatrix();
 if(argc!=1)return 19;
 int positive=0,negative=0;
 for(int rate:{44100,48000,96000,192000})for(double level:{.18,.28,.38})for(double at:{.36,.40,.44}){
  for(Fixture mode:{ghost,dead,percussive,steady,shortPitch,lowPitch,vibrato,click,silence,noise,slowRub,release,dc,brightPitch}){
   const bool context=mode==ghost;
   auto pcm=make(rate,mode,at,level,context);
   Timeline t;const auto tick=[&](double s){return Tick(std::llround(s*rate*256));};
   Notes notes;if(context)notes.push_back({tick(.05),tick(.22),45,90,1,false});
   if(!t.reset(Tick(pcm.size())*256,notes,rate))return 2;
   const auto state=t.save();const auto samples=pcm;
   auto r=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);
   const bool expected=mode==ghost||mode==dead||mode==percussive;
   if(expected)++positive;else ++negative;
   if(!r||r->truncated||r->candidates.size()!=std::size_t(expected)||t.save()!=state||samples!=pcm||
      (expected&&(r->candidates[0].kind!=(mode==ghost?UnpitchedKind::ghostLike:mode==dead?UnpitchedKind::deadLike:UnpitchedKind::percussiveCandidate)||
       std::abs(double(r->candidates[0].peakTick)/(rate*256.)-at)>.025))){
    std::cerr<<"Mismatch "<<rate<<" "<<level<<" "<<at<<" fixture="<<mode<<" candidates="<<(r?r->candidates.size():999);
    if(r)for(auto e:r->candidates)std::cerr<<" kind="<<int(e.kind)<<" peak="<<e.peakRms<<" rough="<<e.roughness<<" periodic="<<e.periodicity<<" decay="<<e.decayRatio<<" ref="<<e.referenceRms<<" time="<<double(e.peakTick)/(rate*256.);
    std::cerr<<'\n';return 1;
   }
  }
 }
 for(int rate:{44100,48000,96000,192000}){
  auto pcm=make(rate,ghost,.40,.38,true);
  Timeline t;const auto tick=[&](double s){return Tick(std::llround(s*rate*256));};
  const auto end=Tick(pcm.size())*256;
  Notes notes{{tick(.05),tick(.22),45,90,1,false},{tick(.65),tick(.75),45,90,2,false}};
  if(!t.reset(end,notes,rate))return 3;
  const auto first=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);
  if(!first||first->candidates.size()!=1||first->candidates[0].previousOrigin!=1||first->candidates[0].nextOrigin!=2||
     first->candidates[0].startTick<notes[0].end||first->candidates[0].endTick>notes[1].start)return 4;
  if(!t.setNoteProperties(0,47,85,8))return 5;
  const auto edited=t.save();
  const auto again=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);
  if(!again||again->candidates.size()!=1||again->candidates[0].peakTick!=first->candidates[0].peakTick||
     t.save()!=edited||t.current()[0].manualArt!=8||t.source()!=notes)return 6;
  // Even an ambiguous source is immutable: no conflicting event.
  if(!t.reset(end,{{tick(.35),tick(.49),45,90,1,true}},rate))return 7;
  const auto veto=scanSourceUnpitched(t,pcm.data(),pcm.size(),rate);
  if(!veto||!veto->candidates.empty())return 8;
  pcm[0]=std::numeric_limits<float>::quiet_NaN();
  if(scanSourceUnpitched(t,pcm.data(),pcm.size(),rate)||scanSourceUnpitched(t,nullptr,pcm.size(),rate)||
     scanSourceUnpitched(t,pcm.data(),pcm.size()-1,rate)||scanSourceUnpitched(t,pcm.data(),pcm.size(),rate/2))return 9;
 }
 // Two independent events and the explicit output cap on a dense import.
 {
  constexpr int rate=44100;
  std::vector<float> dense(std::size_t(rate)*28,0.);
  std::mt19937 rng(737);std::uniform_real_distribution<double> random(-1,1);
  double held=0;int last=-1;
  for(std::size_t i=0;i<dense.size();++i){
   const auto frame=int(double(i)/rate*12000.);
   if(frame!=last){held=random(rng);last=frame;}
   const double age=double(i%(rate/10))/rate-.015;
   if(age>=0&&age<.055)dense[i]=float(.30*held*std::min(1.,age/.0015)*std::exp(-age/.010)*std::min(1.,(.055-age)/.004));
  }
  Timeline t;const auto end=Tick(dense.size())*256;
  if(!t.reset(end,{},rate))return 10;
  auto cap=scanSourceUnpitched(t,dense.data(),dense.size(),rate);
  if(!cap||!cap->truncated||cap->candidates.size()!=256){
   std::cerr<<"Cap mismatch: "<<(cap?cap->candidates.size():0)<<'\n';return 11;
  }
  const auto shortCount=std::size_t(rate)*2/10;
  if(!t.reset(Tick(shortCount)*256,{},rate))return 12;
  auto pair=scanSourceUnpitched(t,dense.data(),shortCount,rate);
  if(!pair||pair->truncated||pair->candidates.size()!=2||
     pair->candidates[0].endTick>=pair->candidates[1].startTick)return 13;
  const auto tiny=std::size_t(rate)/100;
  if(!t.reset(Tick(tiny)*256,{},rate))return 14;
  auto unavailable=scanSourceUnpitched(t,dense.data(),tiny,rate);
  if(!unavailable||unavailable->unavailableGaps!=1||!unavailable->candidates.empty())return 15;
 }
 std::cout<<"G3.6 generated PCM: "<<positive+negative<<" cases, "<<positive<<" candidates, "<<negative<<" controls; source provenance at four rates\n";
}
