#include "../Source/AudioTrackerReattackEvidence.h"
#include <iostream>
#include <limits>
#include <random>
using namespace at_evidence;
using namespace at_timeline;
enum Fixture { repeat, phaseRepeat, softRepeat, steady, fade, tremolo, vibrato, click, differentPitch, silence, noise, detached };
static std::vector<float> make(int rate,int pitch,Fixture mode,double at=.22,double level=.20){
 constexpr double pi=3.14159265358979323846;
 std::vector<float> pcm(std::size_t(rate)*44/100);
 double phase=0;
 std::mt19937 rng(535);std::uniform_real_distribution<double> random(-1,1);
 for(std::size_t i=0;i<pcm.size();++i){
  const double t=double(i)/rate,d=t-at;
  const bool active=d>=0;
  double note=pitch+(mode==vibrato?.35*std::sin(2*pi*5*t):0.)+(mode==differentPitch&&active?3:0);
  phase+=2*pi*440*std::pow(2.,(note-69)/12.)/rate;
  double gain=level*(1.-.15*t/.44),offset=0.;
  if(active&&(mode==repeat||mode==phaseRepeat||mode==softRepeat||mode==differentPitch||mode==detached)){
   gain*=1.+(mode==softRepeat?.75:1.75)*std::exp(-d/.065);
   if(mode==phaseRepeat)offset=1.6;
  }
  if(mode==fade)gain*=1.+1.8*std::clamp((d+.07)/.14,0.,1.);
  if(mode==tremolo)gain*=1.+.38*std::sin(2*pi*5*t);
  if(mode==detached&&d<0&&d>-.060)gain=0.;
  if(mode==silence||mode==noise)gain=0.;
  double x=gain*(std::sin(phase+offset)+.28*std::sin(2*(phase+offset)));
  if(active&&d<.014&&(mode==repeat||mode==phaseRepeat||mode==softRepeat||mode==differentPitch))
   x+=level*.7*std::exp(-d/.004)*random(rng);
  if(active&&d<.002&&mode==click)x+=level*1.1*random(rng);
  if(mode!=silence)x+=(mode==noise?level:.001*level)*random(rng);
  pcm[i]=float(x);
 }
 return pcm;
}
int main(){
 int positive=0,negative=0;
 for(int rate:{44100,48000,96000,192000})for(int pitch:{23,24,25,26,27,28,40,52,64})for(double level:{.08,.24})for(double at:{.21,.23}){
  for(Fixture mode:{repeat,phaseRepeat,softRepeat,steady,fade,tremolo,vibrato,click,differentPitch,silence,noise,detached}){
   auto pcm=make(rate,pitch,mode,at,level);
   auto r=analyseReattacks(pcm.data(),pcm.size(),rate,pitch,std::size_t(rate)*17/100,std::size_t(rate)*27/100);
   const bool expected=mode==repeat||mode==phaseRepeat||mode==softRepeat;
   if(expected)++positive;else ++negative;
   if(!r||!r->searchable||r->truncated||r->events.size()!=std::size_t(expected)||
      (expected&&std::abs(double(r->events[0].sample)/rate-at)>.025)){
    std::cerr<<"Mismatch rate="<<rate<<" pitch="<<pitch<<" level="<<level<<" at="<<at<<" fixture="<<mode<<" events="<<(r?r->events.size():999);
    if(r)for(auto e:r->events)std::cerr<<" time="<<double(e.sample)/rate<<" ratio="<<e.energyRatio<<" contrast="<<e.periodContrast<<" rough="<<e.roughnessRatio;
    std::cerr<<'\n';return 1;
   }
  }
 }
 // G3.22: signed DC biases cannot transform a detached note into
 // ringing renewed excitation. Test the identical acoustic thresholds
 // across all supported sample rates and the original pitch matrix.
 int dcPositive=0,dcNegative=0;
 for(int rate:{44100,48000,96000,192000})for(int pitch:{23,24,25,26,27,28,40,52,64})
 for(double dc:{-.12,-.06,.06,.12})for(Fixture mode:{repeat,phaseRepeat,softRepeat,steady,fade,tremolo,vibrato,click,differentPitch,silence,noise,detached}){
  auto pcm=make(rate,pitch,mode,.22,.20);
  for(auto& x:pcm)x+=float(dc);
  const auto saved=pcm;
  auto r=analyseReattacks(pcm.data(),pcm.size(),rate,pitch,rate*17/100,rate*27/100);
  const bool expected=mode==repeat||mode==phaseRepeat||mode==softRepeat;
  if(!r||!r->searchable||r->truncated||r->events.size()!=std::size_t(expected)||pcm!=saved||
     (expected&&std::abs(double(r->events[0].sample)/rate-.22)>.025)){
   std::cerr<<"DC mismatch "<<rate<<" "<<pitch<<" "<<dc<<" fixture="<<mode<<"\n";return 40;
  }
  if(expected)++dcPositive;else ++dcNegative;
 }
 std::cout<<"G3.22 DC matrix: "<<dcPositive<<" renewals, "<<dcNegative<<" controls\n";
 for(int rate:{44100,48000,96000,192000}){
  auto pcm=make(rate,40,repeat);
  const Tick end=Tick(pcm.size())*256,middle=Tick(rate)*256*22/100;
  const Notes pair{{0,middle,40,88,1,false},{middle,end,40,80,2,false}};
  Timeline t;if(!t.reset(end,pair,rate))return 2;
  const auto original=t.save();const auto samples=pcm;
  const auto scan=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!scan||scan->truncated||scan->candidates.size()!=1||t.save()!=original||pcm!=samples)return 3;
  const auto& event=scan->candidates.front();
  if(event.firstOrigin!=1||event.lastOrigin!=2||event.pitch!=40||event.eventTick<=event.startTick||event.eventTick>=event.endTick)return 4;
  if(!t.setNoteProperties(1,43,91,8))return 5;
  const auto edited=t.save();
  const auto again=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!again||again->candidates.size()!=1||again->candidates[0].eventTick!=event.eventTick||
     t.save()!=edited||t.current()[1].manualArt!=8||t.source()!=pair)return 6;
  if(!t.reset(end,{{0,end,40,90,1,false}},rate))return 7;
  const auto interior=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!interior||interior->candidates.size()!=1||interior->candidates[0].firstOrigin!=1||interior->candidates[0].lastOrigin!=1)return 8;
  // Separate same-pitch notes with a long gap must not be interpreted
  // as a renewed attack on a continuous string.
  const Tick gap=Tick(rate)*256*45/1000;
  if(!t.reset(end,{{0,middle-gap,40,90,1,false},{middle+gap,end,40,90,2,false}},rate))return 12;
  const auto separated=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!separated||!separated->candidates.empty())return 13;
  // Verify a full interior scan (not a preselected attack window) and two
  // distinct attacks in one immutable source note.
  auto twice=samples;twice.insert(twice.end(),samples.begin(),samples.end());
  if(!t.reset(Tick(twice.size())*256,{{0,Tick(twice.size())*256,40,90,1,false}},rate))return 14;
  const auto multiple=scanSourceReattacks(t,twice.data(),twice.size(),rate);
  // The artificial concatenation seam can itself look like an excitation;
  // demand the two controlled attacks and report any extra candidate.
  if(!multiple||multiple->candidates.size()!=2||
     std::abs(double(multiple->candidates[0].eventTick)/(rate*256.)-.22)>.025||
     std::abs(double(multiple->candidates[1].eventTick)/(rate*256.)-.66)>.025)return 15;
  const auto tooShort=analyseReattacks(samples.data(),std::size_t(rate)*5/100,rate,40,0,10);
  if(!tooShort||tooShort->searchable||!tooShort->events.empty())return 18;
  auto bad=pair;bad[0].ambiguous=true;bad[1].ambiguous=true;
  if(!t.reset(end,bad,rate))return 9;
  const auto skipped=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!skipped||!skipped->candidates.empty()||skipped->scannedRegions!=0)return 10;
  pcm[0]=std::numeric_limits<float>::quiet_NaN();
  if(scanSourceReattacks(t,pcm.data(),pcm.size(),rate)||scanSourceReattacks(t,nullptr,pcm.size(),rate)||
     scanSourceReattacks(t,samples.data(),samples.size()-1,rate)||scanSourceReattacks(t,samples.data(),samples.size(),rate/2)||
     analyseReattacks(samples.data(),samples.size(),rate,12,0,10)||
     analyseReattacks(samples.data(),samples.size(),rate,22,0,10)||
     analyseReattacks(samples.data(),samples.size(),rate,40,10,5))return 11;
 }
 // G3.17: native low-E recovery can leave a ~26 ms MIDI gap over
 // audible PCM. Reproduce the observed relative boundaries at all rates.
 for(int rate:{44100,48000,96000,192000}){
  auto tick=[&](double s){return Tick(std::llround(s*rate))*256;};
  for(int pitch:{28,40}){
   auto pcm=make(rate,pitch,repeat);
   const Tick end=Tick(pcm.size())*256,left=tick(.202421875),right=tick(.22796875);
   const Notes pair{{0,left,pitch,88,1,false},{right,end,pitch,80,2,false}};
   Timeline t;if(!t.reset(end,pair,rate))return 20;
   const auto before=t.save();const auto samples=pcm;
   auto r=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
   if(!r||r->truncated||r->candidates.size()!=std::size_t(pitch==28)||
      t.save()!=before||pcm!=samples)return 21;
   if(pitch==28){
    const auto& hit=r->candidates[0];
    if(hit.firstOrigin!=1||hit.lastOrigin!=2||hit.pitch!=28||
       std::abs(hit.eventTick-tick(.22))>tick(.010))return 22;
    // Exactly the same timeline and attack, but acoustic silence in the
    // widened gap must not acquire a positive. A short silent subsection
    // also vetoes the extension even if the rest of the gap is loud.
    for(int variant=0;variant<3;++variant){
     auto disconnected=samples;
     auto a=std::size_t(left/256),b=std::size_t(right/256);
     if(variant==1){a+=std::size_t(rate)*8/1000;b=a+std::size_t(rate)*9/1000;}
     for(auto i=a;i<b;++i)disconnected[i]=variant==2?(i%2?.0001f:-.0001f):0.f;
     const auto silent=scanSourceReattacks(t,disconnected.data(),disconnected.size(),rate);
     if(!silent||!silent->candidates.empty())return 23;
    }
    // Even completely ringing audio cannot bridge a gap beyond the
    // low-E period-derived bound. Ambiguous source notes remain ineligible.
    auto tooWide=pair;tooWide[0].end=tick(.19);tooWide[1].start=tick(.23);
    if(!t.reset(end,tooWide,rate))return 24;
    auto wide=scanSourceReattacks(t,samples.data(),samples.size(),rate);
    if(!wide||!wide->candidates.empty())return 25;
    auto ambiguous=pair;ambiguous[1].ambiguous=true;
    if(!t.reset(end,ambiguous,rate))return 26;
    auto skipped=scanSourceReattacks(t,samples.data(),samples.size(),rate);
    if(!skipped||!skipped->candidates.empty())return 27;
   }
  }
 }
 std::cout<<"G3.17 low register gap: 4 ringing renewals, 24 negative controls; 10 ms point gate\n";

 // G3.18: the native segmentation of B0 through D#1 leaves asymmetric
 // gaps of up to 64 ms, even on continuous PCM. Reproduce the observed
 // boundary geometry without changing the note timeline or event gate.
 const double gapBoundaries[5][2]={{.5152,.54926},{.47688,.54074},{.48539,.518},
                                  {.47688,.524},{.48113,.54074}};
 for(int rate:{44100,48000,96000,192000})for(int pitch:{23,24,25,26,27}){
  auto tick=[&](double s){return Tick(std::llround(s*rate))*256;};
  auto pcm=make(rate,pitch,repeat);
  const Tick end=Tick(pcm.size())*256,left=tick(gapBoundaries[pitch-23][0]-.30),
             right=tick(gapBoundaries[pitch-23][1]-.30);
  const Notes pair{{0,left,pitch,88,1,false},{right,end,pitch,80,2,false}};
  Timeline t;if(!t.reset(end,pair,rate))return 30;
  const auto original=t.save();const auto samples=pcm;
  auto r=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!r||r->truncated||r->candidates.size()!=1||t.save()!=original||pcm!=samples){
   std::cerr<<"Low B gap miss "<<rate<<" "<<pitch<<"\n";return 31;
  }
  const auto& hit=r->candidates[0];
  if(hit.firstOrigin!=1||hit.lastOrigin!=2||hit.pitch!=pitch||
     std::abs(hit.eventTick-tick(.22))>tick(.010))return 32;
  // Same geometry, but steady tone, isolated click, silence over the
  // whole gap or an interior 9 ms break must not become a reattack.
  for(int variant=0;variant<7;++variant){
   auto negative=variant==0?make(rate,pitch,steady):variant==1?make(rate,pitch,click):
                 variant==2?make(rate,pitch,tremolo):variant==3?make(rate,pitch,fade):samples;
   if(variant>=4){
    auto a=std::size_t(left/256),b=std::size_t(right/256);
    if(variant==5){a+=(b-a)/3;b=a+std::size_t(rate)*9/1000;}
    for(auto i=a;i<b;++i)negative[i]=variant==6?(i%2?.0001f:-.0001f):0.f;
   }
   auto control=scanSourceReattacks(t,negative.data(),negative.size(),rate);
   if(!control||!control->candidates.empty()){
    std::cerr<<"Low B gap FP "<<rate<<" "<<pitch<<" variant="<<variant<<"\n";return 33;
   }
  }
  // DC-filled gap is still a gap; preserve the 10 ms point gate for
  // a ringing string with the same bias and immutable source geometry.
  for(float dc:{-.12f,.12f}){
   auto biased=samples;for(auto& x:biased)x+=dc;
   const auto saved=biased;
   auto found=scanSourceReattacks(t,biased.data(),biased.size(),rate);
   if(!found||found->candidates.size()!=1||biased!=saved||t.save()!=original||
      std::abs(found->candidates[0].eventTick-tick(.22))>tick(.010)){
    std::cerr<<"DC gap miss "<<rate<<" "<<pitch<<" "<<dc<<"\n";return 41;
   }
   for(int variant=0;variant<3;++variant){
    auto disconnected=biased;
    auto a=std::size_t(left/256),b=std::size_t(right/256);
    if(variant==1){a+=(b-a)/3;b=a+std::size_t(rate)*9/1000;}
    for(auto i=a;i<b;++i)disconnected[i]=dc+(variant==2?(i%2?.0001f:-.0001f):0.f);
    auto skipped=scanSourceReattacks(t,disconnected.data(),disconnected.size(),rate);
    if(!skipped||!skipped->candidates.empty()){
     std::cerr<<"DC gap FP "<<rate<<" "<<pitch<<" "<<dc<<" variant="<<variant<<"\n";return 42;
    }
   }
  }
  auto tooWide=pair;tooWide[0].end=tick(.17);tooWide[1].start=tick(.27);
  if(!t.reset(end,tooWide,rate))return 34;
  auto wide=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!wide||!wide->candidates.empty())return 35;
  auto ambiguous=pair;ambiguous[1].ambiguous=true;
  if(!t.reset(end,ambiguous,rate))return 36;
  auto skipped=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!skipped||!skipped->candidates.empty())return 37;
 }
 std::cout<<"G3.22 DC gap: 40 renewals, 120 negative controls; 10 ms point gate\n";
 std::cout<<"G3.18 low B gap: 20 renewals, 180 negative controls; 10 ms point gate\n";
 // G3.22 correction: the archived native MIDI 26 source pair spans
 // 476.875–545.000 ms over a continuously ringing string. Its 68.125
 // ms gap exceeds 2.5 nominal periods by only 0.020133 ms.
 for(int rate:{44100,48000,96000,192000})for(float dc:{-.06f,.06f}){
  constexpr int pitch=26;
  const auto tick=[&](double s){return Tick(std::llround(s*rate*256.));};
  auto pcm=make(rate,pitch,repeat);
  for(auto& x:pcm)x+=dc;
  const auto saved=pcm;
  const Tick end=Tick(pcm.size())*256,left=tick(.176875),right=tick(.245);
  const Notes pair{{0,left,pitch,88,1,false},{right,end,pitch,80,2,false}};
  Timeline t;if(!t.reset(end,pair,rate))return 43;
  const auto original=t.save();
  auto found=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!found||found->candidates.size()!=1||found->truncated||
     found->candidates[0].firstOrigin!=1||found->candidates[0].lastOrigin!=2||
     std::abs(found->candidates[0].eventTick-tick(.22))>tick(.010)||
     pcm!=saved||t.save()!=original){
   std::cerr<<"Discretized gap miss "<<rate<<" "<<dc<<"\n";return 44;
  }
  for(int variant=0;variant<3;++variant){
   auto negative=saved;auto a=std::size_t(left/256),b=std::size_t((right+255)/256);
   if(variant==1){a+=(b-a)/3;b=a+std::size_t(rate)*9/1000;}
   for(auto i=a;i<b;++i)negative[i]=dc+(variant==2?(i%2?.0001f:-.0001f):0.f);
   auto rejected=scanSourceReattacks(t,negative.data(),negative.size(),rate);
   if(!rejected||!rejected->candidates.empty())return 45;
  }
  // 0.1 ms allowance is bounded; do not extend the wider gap rule.
  auto beyond=pair;beyond[1].start+=tick(.0002);
  if(!t.reset(end,beyond,rate))return 46;
  auto rejected=scanSourceReattacks(t,pcm.data(),pcm.size(),rate);
  if(!rejected||!rejected->candidates.empty())return 47;
 }
 std::cout<<"G3.22 discretized gap: 8 renewals and 32 controls; 10 ms point gate\n";
 // Long dense import proves the cap is explicit and the scan terminates.
 {
  constexpr int rate=44100,pitch=64;
  constexpr double pi=3.14159265358979323846;
  std::vector<float> dense(std::size_t(rate)*28);
  std::mt19937 rng(311);std::uniform_real_distribution<double> random(-1,1);
  double phase=0.;
  for(std::size_t i=0;i<dense.size();++i){
   const auto age=double(i%(rate/10))/rate;
   phase+=2*pi*440*std::pow(2.,(pitch-69)/12.)/rate;
   const double gain=.18*(1.+2.*std::exp(-age/.018));
   dense[i]=float(gain*(std::sin(phase)+.28*std::sin(2*phase))+
                  (age<.008?.12*std::exp(-age/.003)*random(rng):0.));
  }
  Timeline timeline;const auto end=Tick(dense.size())*256;
  if(!timeline.reset(end,{{0,end,pitch,90,1,false}},rate))return 16;
  const auto full=scanSourceReattacks(timeline,dense.data(),dense.size(),rate);
  if(!full||!full->truncated||full->candidates.size()!=256){
   std::cerr<<"Cap mismatch: "<<(full?full->candidates.size():0)<<'\n';return 17;
  }
 }
 std::cout<<"G3.5 generated PCM: "<<positive+negative<<" cases, "<<positive<<" renewed attacks, "<<negative<<" controls; provenance at four rates\n";
}
