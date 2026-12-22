#include "../Source/BassSoundEngine.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
#include <string>
using namespace liberty::bass;
static std::vector<std::uint8_t> read(const std::filesystem::path& p){
    std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};
}
static float aux(const Sample& s,double pos,float gain){
    if(pos<0||pos>=double(s.frames-1))return 0;
    const auto i=std::size_t(pos);const float f=float(pos-i);
    const float x=s.at(i)+(s.at(i+1)-s.at(i))*f;
    const float fade=std::clamp(float(pos/(s.rate*.002)),0.f,1.f)*std::clamp(float((double(s.frames-1)-pos)/(s.rate*.010)),0.f,1.f);
    return x*fade*gain*.22f;
}
int main(int argc,char** argv){
    if(argc!=4)return 1;
    Bank b;int checks=0;bool ok=true;
    auto check=[&](const std::string& n,bool pass){++checks;ok&=pass;if(!pass)std::cerr<<"FAIL "<<n<<"\n";};
    auto p28=read(std::filesystem::path(argv[1])/"ms_0_28_0_0.wav");
    auto p33=read(std::filesystem::path(argv[1])/"ms_0_33_0_0.wav");
    check("original pitched recordings",b.put(Touch::finger,28,Sample::wav(p28.data(),p28.size()))&&b.put(Touch::finger,33,Sample::wav(p33.data(),p33.size())));
    std::array<std::vector<std::uint8_t>,2> releases;
    for(int rr=0;rr<2;++rr){
        auto& bytes=releases[rr];bytes=read(std::filesystem::path(argv[2])/("art_20_28_0_"+std::to_string(rr)+".wav"));
        check("original G5.3 release",b.putArt(20,28,0,rr,Sample::wav(bytes.data(),bytes.size())));
    }
    check("two independent release takes",b.selectRelease(28,0)&&b.selectRelease(28,1)&&b.selectRelease(28,0)!=b.selectRelease(28,1));
    std::array<std::vector<std::uint8_t>,10> takes;
    check("incomplete noise bank",!b.sealNoise());
    for(int k=0;k<2;++k)for(int rr=0;rr<5;++rr){
        auto& bytes=takes[k*5+rr];bytes=read(std::filesystem::path(argv[3])/(std::string(k?"fret_":"contact_")+std::to_string(rr)+".wav"));
        auto s=Sample::wav(bytes.data(),bytes.size());
        check("real PCM24 noise",s.pcm&&s.width==3&&s.rate==44100&&s.frames>=22050&&b.putNoise(k,rr,s));
    }
    check("ten recorded takes sealed",b.sealNoise());if(!ok)return 2;
    auto advance=[](Engine& a,Engine& z,int n){double error=0;for(int i=0;i<n;++i)error+=std::abs(a.next()-z.next());return error;};
    constexpr float velocity=100.f/127.f;
    auto matches=[&](Engine& a,Engine& z,const Sample& sample,double rate,int delay,float gain,int frames){
        double power=0,err=0;
        for(int i=0;i<frames;++i){
            const auto x=aux(sample,(i-delay)*double(sample.rate)/rate,gain);
            const auto y=a.next()-z.next();err+=std::abs(x-y);power+=std::abs(x);
        }return power>.001&&err/power<.001;
    };
    for(double rate:{44100.,48000.,96000.,192000.}){
        Engine a(b),z(b);a.reset(rate);z.reset(rate);a.setNoiseMix(1,1);
        for(int rr=0;rr<2;++rr){
            a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);
            check("no noise on isolated onset",advance(a,z,int(rate*.1))==0);
            a.noteOff(0,28);z.noteOff(0,28);
            check("actual delayed release identity",matches(a,z,*b.selectRelease(28,rr),rate,int(rate*.025)-1,.60f*velocity,int(rate*1.5)));
            check("release ends",!a.active()&&!z.active());
        }
        a.reset(rate);z.reset(rate);
        a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);advance(a,z,int(rate*.1));
        a.noteOff(0,28);z.noteOff(0,28);advance(a,z,int(rate*.010));
        a.noteOnArt(0,33,100,7);z.noteOnArt(0,33,100,7);
        check("legato cancels pending release",advance(a,z,int(rate*.2))==0);
        a.event(0xb0,120,0);z.event(0xb0,120,0);check("panic",!a.active()&&advance(a,z,64)==0);
        a.reset(rate);z.reset(rate);
        a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);advance(a,z,int(rate*.1));
        a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);
        check("same-note contact identity",matches(a,z,*b.selectNoise(0,0),rate,0,.25f*(.5f+.5f*velocity),int(rate*.8)));
        a.reset(rate);z.reset(rate);
        a.setNoiseMix(0,1);a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);advance(a,z,int(rate*.1));
        a.noteOff(0,28);z.noteOff(0,28);advance(a,z,int(rate*.04));
        a.noteOnArt(0,33,100,0);z.noteOnArt(0,33,100,0);
        check("position shift finger movement identity",matches(a,z,*b.selectNoise(1,0),rate,0,1.3f*(.5f+.5f*velocity),int(rate*.8)));
    }
    {
        Engine a(b),z(b);a.reset(48000);z.reset(48000);a.setNoiseMix(1,1);
        for(auto* e:{&a,&z}){e->noteOnArt(0,28,100,0);e->event(0xb0,64,127);}
        advance(a,z,4800);a.noteOff(0,28);z.noteOff(0,28);
        check("pedal sustains without release noise",advance(a,z,4800)==0);
        a.event(0xb0,64,0);z.event(0xb0,64,0);
        check("pedal up fires one release",matches(a,z,*b.selectRelease(28,0),48000,1199,.60f*velocity,40000));
        a.reset(48000);z.reset(48000);a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);advance(a,z,100);
        a.noteOff(0,28);z.noteOff(0,28);check("very short note no release noise",advance(a,z,10000)==0);
        a.reset(48000);z.reset(48000);a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);advance(a,z,4800);
        a.noteOff(0,28);z.noteOff(0,28);a.releaseAll();z.releaseAll();check("transport abort cancels delayed noise",advance(a,z,12000)==0);
    }
    {
        Engine a(b),z(b);a.reset(48000);z.reset(48000);a.setNoiseMix(0,1);
        for(auto* e:{&a,&z}){e->noteOnArt(0,28,100,0);e->noteOnArt(0,33,100,0);}
        advance(a,z,4800);
        for(auto* e:{&a,&z}){e->noteOff(0,28);e->noteOff(0,33);}
        advance(a,z,1000);a.noteOnArt(0,28,100,0);z.noteOnArt(0,28,100,0);
        check("polyphonic release does not infer a shift",advance(a,z,6000)==0);
        a.reset(48000);z.reset(48000);a.setNoiseMix(1,1);
        for(auto* e:{&a,&z})e->noteOnArt(0,28,100,0);
        advance(a,z,4800);a.noteOff(0,28);z.noteOff(0,28);
        a.event(0xb0,123,0);z.event(0xb0,123,0);
        check("all notes off cancels scheduled release",advance(a,z,10000)==0);
    }
    {
        Engine e(b);e.reset(44100);
        for(unsigned rr=0;rr<5;++rr){
            e.noteOnArt(0,28+int(rr),100,21);
            const auto* s=b.selectNoise(1,rr);
            double diff=0,power=0;
            for(int i=0;i<10000;++i){const float x=s->at(std::size_t(i))*velocity*3.f*.22f;const auto y=e.next();if(i>300){diff+=std::abs(y-x);power+=std::abs(x);}}
            check("explicit recorded finger noise and five RR",power>.001&&diff/power<.001);
            e.event(0xb0,120,0);
        }
        e.noteOnArt(1,28,100,21);check("explicit noise channel active",e.active());e.event(0xb1,120,0);check("explicit noise panic",!e.active());
    }
    std::cout<<"G5.7 "<<checks<<" recorded noise checks "<<(ok?"PASS":"FAIL")<<"\n";return ok?0:2;
}
