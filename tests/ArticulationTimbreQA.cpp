#include "../Source/AudioTrackerSlideEvidence.h"
#include <iostream>
using namespace at_evidence;

// Independent synthesized low-register trajectories. No detector output
// defines the reference; control schedules are fixed before analysis.
int main(){
 constexpr double pi=3.14159265358979323846;
 struct Profile {double h2,h3,dc;};
 const Profile profiles[]={{.10,0.,0.},{.38,.10,0.},{.38,.10,.12},
                           {.42,.15,-.12},{.55,.25,.08},{.72,.25,0.}};
 int positive=0,negative=0;
 for(int profile=0;profile<6;++profile)for(int rate:{44100,48000,96000,192000})
 for(int low:{23,24,25,26,27})for(int sign:{1,-1})for(int distance:{2,4,7})for(int mode=0;mode<4;++mode){
  const int from=sign>0?low:low+distance,to=sign>0?low+distance:low;
  const auto v=profiles[profile];double phase=profile*.55;
  std::vector<float> p(std::size_t(rate)*85/100);
  for(std::size_t i=0;i<p.size();++i){
   const double t=double(i)/rate;
   double progress=std::clamp((t-.24)/.32,0.,1.);
   if(mode==1||mode==3)progress=t>=.4;
   if(mode==2)progress=std::floor(progress*distance)/distance;
   phase+=2*pi*440*std::pow(2.,(from+(to-from)*progress-69)/12.)/rate;
   double sample=.28*(std::sin(phase)+v.h2*std::sin(2*phase+.3*profile)+v.h3*std::sin(3*phase-.2*profile));
   if(mode==3&&std::abs(t-.4)<.02)sample=0.;
   p[i]=float(sample+v.dc);
  }
  const auto saved=p;
  const auto r=analyseSlide(p.data(),p.size(),rate,from,to);
  const bool got=r.kind==SlideKind::ascending||r.kind==SlideKind::descending;
  const bool expected=mode==0;
  if(got!=expected||p!=saved||(expected&&(r.kind!=(sign>0?SlideKind::ascending:SlideKind::descending)||
     std::abs(r.excursionCents-100.*(to-from))>45||r.transitionMs<100||r.transitionMs>360))){
   std::cerr<<"G3.21 mismatch profile="<<profile<<" rate="<<rate<<" pitch="<<low<<" direction="<<sign<<" distance="<<distance<<" mode="<<mode<<" kind="<<int(r.kind)<<'\n';return 1;
  }
  if(expected)++positive;else ++negative;
 }
 std::cout<<"G3.21 TIMBRE PASS: "<<positive<<" slides, "<<negative<<" controls; PCM unchanged, generated only\n";
}
