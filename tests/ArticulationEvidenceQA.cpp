#include "../Source/AudioTrackerArticulationEvidence.h"
#include <iostream>
#include <limits>
#include <random>
#include <vector>
#include <string_view>
using namespace at_evidence;

static int timbreMatrix(){constexpr double pi=3.14159265358979323846;int pos=0,neg=0;
for(int rate:{44100,48000,96000,192000})for(int pitch:{23,24,25,26,27,28,40,52})for(double freq:{4.,6.,8.})for(double depth:{25.,30.,40.})for(int mode:{0,1,2,3,4,5}){
 if(mode>=2&&depth!=40.)continue; // controls do not depend on vibrato depth
 std::vector<float> p(std::size_t(rate)*135/100); double phase=0;
 for(std::size_t i=0;i<p.size();++i){double t=double(i)/rate,osc=std::sin(2*pi*freq*t),cents=(mode==0||mode==1)?depth*osc:0.;
 phase+=2*pi*440*std::pow(2.,(pitch-69+cents/100)/12.)/rate;
 double value=.36*std::sin(phase)+.12*std::sin(2*phase);
 if(mode==1||mode==3)value=.36*std::sin(phase)+(.12+.09*osc)*std::sin(2*phase+.3*osc);
 if(mode==2)value*=1.+.65*osc;
 if(mode==4)value=.36*std::sin(phase)+.12*std::sin(2*phase+1.5*osc);
 if(mode==5)value*=.0;
 p[i]=float(value);
 }
 const auto saved=p;
 auto r=analyseVibrato(p.data(),p.size(),rate,pitch);
 bool expect=mode<2,found=r.kind==Kind::vibrato;
 if(expect)++pos;else ++neg;
 if(found!=expect||p!=saved||(expect&&(std::abs(r.rateHz-freq)>.65||r.excursionCents<24))){std::cerr<<rate<<" "<<pitch<<" "<<freq<<" "<<depth<<" "<<mode<<" "<<int(r.kind)<<" "<<r.rateHz<<" "<<r.excursionCents<<" "<<r.coverage<<"\n";return 4;}
}
std::cout<<"G3.24 timbre: "<<pos<<" vibratos, "<<neg<<" controls; immutable PCM\n";return 0;}

int main(int argc,char** argv){
 if(argc==2&&std::string_view(argv[1])=="--timbre")return timbreMatrix();
 if(argc!=1)return 5;
 constexpr double pi=3.14159265358979323846;
 enum Mode{steady,modulated,drift,oneBend,silence,noiseOnly,interrupted,slowMod,fastMod,detuned};
 int cases=0,positives=0,negatives=0;
 for(int rate:{44100,48000,96000,192000})for(int pitch:{23,24,25,26,27,28,40,52}){
  for(Mode mode:{steady,modulated,drift,oneBend,silence,noiseOnly,interrupted,slowMod,fastMod,detuned}){
   for(double vibration:{4.,6.,8.}){
    if(mode!=modulated&&vibration!=4.)continue;
    std::vector<float> pcm(std::size_t(rate)*135/100);
    std::mt19937 rng(12345);std::uniform_real_distribution<double> noise(-.005,.005);
    double phase=0;
    for(std::size_t i=0;i<pcm.size();++i){
     const double t=double(i)/rate;
     double cents=0;
     if(mode==modulated||mode==interrupted)cents=40*std::sin(2*pi*vibration*t);
     if(mode==slowMod)cents=40*std::sin(2*pi*1.5*t);
     if(mode==fastMod)cents=40*std::sin(2*pi*12*t);
     if(mode==detuned)cents=35;
     if(mode==drift)cents=-40+80*t/1.35;
     if(mode==oneBend)cents=40*std::sin(pi*t/1.35);
     phase+=2*pi*440*std::pow(2.,(pitch-69+cents/100)/12.)/rate;
     const bool mute=mode==silence||mode==noiseOnly||(mode==interrupted&&t>.25&&t<1.10);
     pcm[i]=float((mute?0.:.36*std::sin(phase)+.12*std::sin(2*phase))+(mode==silence?0.:noise(rng)));
    }
    auto r=analyseVibrato(pcm.data(),pcm.size(),rate,pitch);
    const bool expect=mode==modulated;
    const bool found=r.kind==Kind::vibrato;
    ++cases;if(expect)++positives;else ++negatives;
    const bool mustAbstain=mode==silence||mode==noiseOnly||mode==interrupted;
    if(found!=expect||(mustAbstain&&r.kind!=Kind::unavailable)||(mode==steady&&r.kind!=Kind::noVibratoEvidence)||(expect&&(std::abs(r.rateHz-vibration)>.65||r.excursionCents<24))){
     std::cerr<<"Mismatch rate="<<rate<<" pitch="<<pitch<<" mode="<<mode<<" targetHz="<<vibration<<" found="<<int(r.kind)<<" Hz="<<r.rateHz<<" excursion="<<r.excursionCents<<" coverage="<<r.coverage<<'\n';return 1;
    }
   }
  }
 }
 std::vector<float> invalid(48000,0.f);invalid[600]=std::numeric_limits<float>::quiet_NaN();
 if(analyseVibrato(invalid.data(),invalid.size(),48000,40).kind!=Kind::unavailable||
    analyseVibrato(nullptr,48000,48000,40).kind!=Kind::unavailable||
    analyseVibrato(invalid.data(),100,48000,40).kind!=Kind::unavailable||
    analyseVibrato(invalid.data(),invalid.size(),48000,0).kind!=Kind::unavailable||
    analyseVibrato(invalid.data(),invalid.size(),48000,22).kind!=Kind::unavailable)return 2;
 std::vector<Frame> gap(101);
 for(int i=0;i<101;++i)gap[std::size_t(i)]={40*std::sin(2*pi*5*i*.01),i<20||i>80};
 if(classifyVibrato(gap,.01).kind!=Kind::unavailable)return 3;
 std::cout<<"G3.1 generated mono PCM: "<<cases<<" cases, "<<positives<<" vibrato, "<<negatives<<" negatives; invalid input and gaps rejected. Not performed-DI certification.\n";
}
