#include "../Source/BassSoundEngine.h"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <string>
using namespace liberty::bass;
int main(int argc,char** argv){
    if(argc!=2)return 1;
    const auto dir=std::filesystem::path(argv[1]);
    std::array<std::vector<std::uint8_t>,25> storage;Bank bank;bool ok=true;int count=0;
    auto record=[&](const std::string& n,bool pass){std::cout<<n<<": "<<(pass?"PASS":"FAIL")<<"\n";ok&=pass;};
    for(int t=0;t<2;++t)for(int root=28;root<=39+t;++root){
        auto path=dir/(std::string(t?"pick_":"finger_")+std::to_string(root)+".wav");
        std::ifstream in(path,std::ios::binary);auto& bytes=storage[std::size_t(count++)];
        bytes.assign(std::istreambuf_iterator<char>(in),{});
        auto s=Sample::wav(bytes.data(),bytes.size());
        record(path.filename().string(),s.pcm&&s.rate==44100&&s.frames>44100&&bank.put(t?Touch::pick:Touch::finger,root,s));
    }
    record("bank-complete",bank.complete()&&count==25);
    record("malformed-wave-rejected",!Sample::wav(storage[0].data(),10).pcm);
    {Engine e(bank);e.reset(44100);e.noteOn(0,28,127);int root=0;const auto& source=bank.get(Touch::finger,28,root);
     double mismatch=0,sourceEnergy=0;for(int i=0;i<20000;++i){float y=e.next();if(i>300){float x=source.at(std::size_t(i))*.22f;mismatch+=std::abs(y-x);sourceEnergy+=std::abs(x);}}
     record("raw-recording-identity-after-attack",sourceEnergy>0&&mismatch<1e-4);
    }
    auto energy=[](Engine& e,int n){double out=0;for(int i=0;i<n;++i){float x=e.next();if(!std::isfinite(x))return -1.;out+=double(x)*x;}return out;};
    for(double rate:{44100.,48000.,96000.,192000.}){
        Engine e(bank);e.reset(rate);
        record("idle-silent",energy(e,128)==0);
        e.event(0x90,24,100);record("keyswitch-silent",energy(e,256)==0);
        e.event(0x90,28,110);const double loud=energy(e,int(rate*.30));record("real-note-audible",loud>0.001);
        e.event(0x80,28,0);energy(e,int(rate*.10));record("note-release",!e.active()&&energy(e,64)==0);
        e.reset(rate);e.noteOn(0,28,40);double soft=energy(e,int(rate*.30));record("velocity-dynamics",soft>0&&soft<loud*.3);
        e.reset(rate);e.setTouch(Touch::pick);e.noteOn(0,40,100);record("picked-sample",energy(e,int(rate*.30))>.001);
        e.event(0xb0,64,127);e.noteOff(0,40);energy(e,int(rate*.1));record("sustain-pedal",e.active());
        e.event(0xb0,64,0);energy(e,int(rate*.1));record("pedal-release",!e.active());
        e.noteOn(0,64,100);e.event(0xe0,127,127);record("upper-note-with-bend",energy(e,int(rate*.1))>0);
        e.event(0xb0,120,0);record("panic",energy(e,64)==0&&!e.active());
        e.noteOn(0,33,96,int(rate*.02));energy(e,int(rate*.12));record("ui-one-shot",!e.active());
        Engine other(bank);other.reset(rate);record("independent-instance",energy(other,64)==0);
    }
    return ok?0:2;
}
