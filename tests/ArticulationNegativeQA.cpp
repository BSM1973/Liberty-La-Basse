// G3.14: adversarial negative controls through every real source detector.
// Generated PCM and independently scheduled source notes, not performed DI.
#include "../Source/AudioTrackerFusionEvidence.h"
#include <iostream>
#include <string_view>

using namespace at_evidence;
using namespace at_timeline;
namespace {
constexpr double pi=3.14159265358979323846;
enum class Control { steady, tremolo, fade, harmonicShift, separatePlucks, click, noise, rub };
constexpr std::string_view names[]{"steady","amplitude-modulation","slow-fade","harmonic-shift",
                                  "separate-plucks","short-click","stationary-noise","slow-rub"};
bool run(int rate, Control c, int polarity) {
 const auto tick=[&](double s){return Tick(std::llround(s*rate))*256;};
 std::vector<float> pcm(std::size_t(rate)*2,0.f);
 Notes notes;
 const bool tonal=c<=Control::separatePlucks;
 if(tonal){
  if(c==Control::separatePlucks)notes={{tick(.15),tick(.65),40,85,1,false},{tick(1.05),tick(1.65),45,85,2,false}};
  else notes={{tick(.15),tick(1.65),40,85,1,false}};
 }
 double held=0.,filtered=0.;std::uint32_t seed=31417u;int previous=-1;
 for(std::size_t i=0;i<pcm.size();++i){
  const double t=double(i)/rate;
  const int bin=int(t*12000.);
  if(bin!=previous){seed=1664525u*seed+1013904223u;held=double(seed>>16)/32767.5-1.;previous=bin;}
  filtered+=(1.-std::exp(-2*pi*1700/rate))*(held-filtered);
  double v=.00025*held;
  for(const auto& n:notes){
   const double start=double(n.start)/(rate*256.),end=double(n.end)/(rate*256.);
   if(t<start||t>=end)continue;
   const double age=t-start,progress=age/(end-start);
   const double phase=2*pi*440*std::pow(2.,(n.pitch-69)/12.)*age;
   double gain=.30,harmonic=.22;
   if(c==Control::tremolo)gain*=1.+.32*std::sin(2*pi*5*age);
   if(c==Control::fade)gain*=1.-.75*progress;
   if(c==Control::harmonicShift)harmonic=.10+.32*progress;
   v+=gain*std::min({1.,age/.006,(end-t)/.010})*(std::sin(phase)+harmonic*std::sin(2*phase));
  }
  if(c==Control::click&&t>=.8&&t<.801)v+=.38*held;
  if(c==Control::noise)v+=.035*held;
  if(c==Control::rub)v+=.28*filtered*std::max(0.,1.-std::abs(t-.8)/.11);
  pcm[i]=float(polarity*v);
 }
 Timeline timeline;
 if(!timeline.reset(Tick(pcm.size())*256,notes,rate))return false;
 const auto before=timeline.save();const auto samples=pcm;
 constexpr std::uint64_t session=314;
 const auto o=OriginEvidence::analyse(timeline,session,pcm.data(),pcm.size(),rate);
 const auto s=scanSourceSlides(timeline,pcm.data(),pcm.size(),rate);
 if(!o||!s)return false;
 const auto l=scanSourceLegato(timeline,pcm.data(),pcm.size(),rate,&*s);
 const auto r=scanSourceReattacks(timeline,pcm.data(),pcm.size(),rate);
 const auto u=scanSourceUnpitched(timeline,pcm.data(),pcm.size(),rate);
 if(!l||!r||!u)return false;
 const auto f=fuseSourceArticulations(timeline,session,*o,*s,*l,*r,*u);
 if(!f||f->incomplete||timeline.save()!=before||pcm!=samples)return false;
 // In this corpus no detector is entitled to a positive raw observation:
 // do not let an arbitration suppression hide a false positive.
 if(!f->items.empty()){
  for(const auto& item:f->items)
   std::cerr<<"G3.14 false raw articulation "<<rate<<" "<<names[int(c)]<<" polarity="<<polarity
            <<" kind="<<int(item.kind)<<" reason="<<int(item.reason)<<" event="<<item.eventTick<<'\n';
  return false;
 }
 std::cout<<"G3.14 "<<rate<<" "<<names[int(c)]<<" polarity="<<polarity<<": zero raw/retained positives\n";
 return true;
}
}
int main(){
 int checks=0;
 for(int rate:{44100,48000,96000,192000})
  for(int mode=0;mode<8;++mode)
   for(int polarity:{1,-1}){
    if(!run(rate,Control(mode),polarity))return 1;
    ++checks;
   }
 std::cout<<"G3.14 NEGATIVE SOURCE PASS: "<<checks<<" controls; zero raw and retained positives; generated only\n";
}
