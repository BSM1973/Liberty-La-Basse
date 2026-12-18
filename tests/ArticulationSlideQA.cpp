#include "../Source/AudioTrackerSlideEvidence.h"
#include <iostream>
#include <random>
#include <limits>
using namespace at_evidence;
using namespace at_timeline;

enum Fixture {glide,jump,rest,staircase,vibrato,reversal,silence,noise};
static std::vector<float> make(int rate,int from,int to,Fixture mode,double glideTime){
 constexpr double pi=3.14159265358979323846;
 std::vector<float> pcm(std::size_t(rate)*85/100);
 double phase=0;
 std::mt19937 rng(173);std::uniform_real_distribution<double> random(-.003,.003);
 const double start=.24,end=start+glideTime;
 for(std::size_t i=0;i<pcm.size();++i){
  const double t=double(i)/rate,progress=std::clamp((t-start)/glideTime,0.,1.);
  double p=progress;
  bool mute=false;
  switch(mode){
   case glide:break;
   case jump:p=t<(start+end)/2?0.:1.;break;
   case rest:p=t<(start+end)/2?0.:1.;mute=std::abs(t-(start+end)/2)<.018;break;
   case staircase:p=std::floor(progress*std::abs(to-from))/std::abs(to-from);break;
   case vibrato:p=0.;break;
   case reversal:p=progress<.5?progress*1.7:progress<.75?.85-(progress-.5)*2: .35+(progress-.75)*2.6;break;
   case silence:case noise:mute=true;break;
  }
  double pitch=from+(to-from)*p+(mode==vibrato?.4*std::sin(2*pi*5*t):0.);
  phase+=2*pi*440*std::pow(2.,(pitch-69)/12.)/rate;
  pcm[i]=float((mute?0.:.36*std::sin(phase)+.1*std::sin(2*phase))+(mode==silence?0.:random(rng)));
 }
 return pcm;
}
int main(){
 int positive=0,negative=0;
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,28,40,52})for(int distance:{2,4,7})for(int sign:{1,-1}){
  const int from=sign>0?low:low+distance,to=sign>0?low+distance:low;
  for(Fixture mode:{glide,jump,rest,staircase,vibrato,reversal,silence,noise}){
   auto pcm=make(rate,from,to,mode,.32);
   const auto r=analyseSlide(pcm.data(),pcm.size(),rate,from,to);
   const bool found=r.kind==SlideKind::ascending||r.kind==SlideKind::descending;
   const bool expected=mode==glide;
   if(expected)++positive;else ++negative;
   if(found!=expected||(expected&&(r.kind!=(sign>0?SlideKind::ascending:SlideKind::descending)||
      std::abs(r.excursionCents-100.*(to-from))>45||r.transitionMs<100||r.transitionMs>360))){
    std::cerr<<"Mismatch rate="<<rate<<" from="<<from<<" to="<<to<<" fixture="<<mode<<" kind="<<int(r.kind)
             <<" excursion="<<r.excursionCents<<" transition="<<r.transitionMs<<" coverage="<<r.coverage<<'\n';return 1;
   }
  }
 }
 // Distinct durations and amplitude envelopes; controlled regression fixtures.
 for(int rate:{44100,48000,96000,192000})for(int low:{23,24,25,26,27,28,40,52})for(int distance:{2,4,7})for(int sign:{1,-1}){
  const int from=sign>0?low:low+distance,to=sign>0?low+distance:low;
  for(double duration:{.27,.40})for(Fixture mode:{glide,jump,staircase}){
   auto pcm=make(rate,from,to,mode,duration);
   for(std::size_t i=0;i<pcm.size();++i)pcm[i]*=float(.6+.4*double(i)/pcm.size());
   const auto r=analyseSlide(pcm.data(),pcm.size(),rate,from,to);
   const bool found=r.kind==SlideKind::ascending||r.kind==SlideKind::descending;
   const bool expected=mode==glide;
   if(expected)++positive;else ++negative;
   if(found!=expected||(expected&&r.kind!=(sign>0?SlideKind::ascending:SlideKind::descending))){
    std::cerr<<"Varied duration mismatch "<<rate<<" "<<from<<" "<<to<<" "<<duration<<" "<<mode<<" "<<int(r.kind)<<'\n';return 9;
   }
  }
 }
 for(int rate:{44100,48000,96000,192000}){
  const Tick unit=Tick(rate)*256;const auto ms=[&](Tick t){return unit*t/1000;};
  auto pcm=make(rate,40,44,glide,.32);
  Notes src{{0,ms(280),40,90,1,false},{ms(280),ms(360),41,90,2,false},
            {ms(360),ms(440),42,90,3,false},{ms(440),ms(520),43,90,4,false},
            {ms(520),Tick(pcm.size())*256,44,90,5,false}};
  Timeline timeline;if(!timeline.reset(Tick(pcm.size())*256,src,rate))return 2;
  const auto baseline=timeline.save();const auto samples=pcm;
  const auto scan=scanSourceSlides(timeline,pcm.data(),pcm.size(),rate);
  if(!scan||scan->truncated||timeline.save()!=baseline||samples!=pcm)return 3;
  const auto found=std::find_if(scan->candidates.begin(),scan->candidates.end(),[](const auto& candidate){
   return candidate.firstOrigin==1&&candidate.lastOrigin==5&&candidate.evidence.kind==SlideKind::ascending;});
  if(found==scan->candidates.end()){std::cerr<<"Missing source group evidence "<<rate<<'\n';return 4;}
  if(!timeline.setNoteProperties(0,39,100,15))return 5;
  const auto edited=timeline.save();
  const auto after=scanSourceSlides(timeline,pcm.data(),pcm.size(),rate);
  if(!after||after->candidates.size()!=scan->candidates.size()||timeline.save()!=edited||
     timeline.current()[0].manualArt!=15||timeline.source()!=src)return 6;
  for(std::size_t i=0;i<scan->candidates.size();++i){
   const auto& a=scan->candidates[i];const auto& b=after->candidates[i];
   if(a.firstOrigin!=b.firstOrigin||a.lastOrigin!=b.lastOrigin||a.fromPitch!=b.fromPitch||
      a.startTick!=b.startTick||a.endTick!=b.endTick||a.evidence.kind!=b.evidence.kind||
      a.evidence.excursionCents!=b.evidence.excursionCents)return 7;
  }
  auto ambiguous=src;ambiguous[2].ambiguous=true;
  Timeline unsafe;if(!unsafe.reset(Tick(pcm.size())*256,ambiguous,rate))return 10;
  auto blocked=scanSourceSlides(unsafe,pcm.data(),pcm.size(),rate);
  if(!blocked)return 11;
  for(const auto& item:blocked->candidates)if(item.firstOrigin<=3&&item.lastOrigin>=3)return 12;
  auto separated=src;separated[0].end=ms(190);
  if(!unsafe.reset(Tick(pcm.size())*256,separated,rate))return 13;
  blocked=scanSourceSlides(unsafe,pcm.data(),pcm.size(),rate);
  if(!blocked)return 14;
  for(const auto& item:blocked->candidates)if(item.firstOrigin==1)return 15;
  if(classifySlide({},.01,.04,std::numeric_limits<int>::min(),std::numeric_limits<int>::max()).kind!=SlideKind::unavailable)return 16;
  pcm[0]=std::numeric_limits<float>::quiet_NaN();
  if(analyseSlide(pcm.data(),pcm.size(),rate,40,44).kind!=SlideKind::unavailable||
     scanSourceSlides(timeline,nullptr,pcm.size(),rate)||
     scanSourceSlides(timeline,samples.data(),samples.size()-1,rate)||
     analyseSlide(samples.data(),samples.size(),rate,40,41).kind!=SlideKind::unavailable)return 8;
 }
 std::cout<<"G3.3 generated PCM slide cases "<<positive+negative<<": "<<positive<<" true slides, "<<negative<<" negatives; source scan at four rates\n";
}
