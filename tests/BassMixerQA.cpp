#include "../Source/BassMixerEngine.h"
#include <iostream>
#include <cmath>
#include <memory>
#include <limits>
using namespace liberty::bass;
using mixer::Stereo;
int main(){
 int checks=0,fails=0;
 auto check=[&](bool v,const char* name){++checks;if(!v){++fails;std::cerr<<"FAIL "<<name<<"\n";}};
 auto e=std::make_unique<mixer::Engine>();
 for(int preset=0;preset<5;++preset){
  auto s=mixer::Settings::preset(preset);check(mixer::Settings::unpack(s.pack()).pack()==s.pack(),"preset codec");
 }
 mixer::Settings extreme;extreme.level={0,100,35};extreme.pan={100,0,43};extreme.mute=5;extreme.solo=2;extreme.master=100;extreme.route=3;extreme.fx=100;
 check(mixer::Settings::unpack(extreme.pack()).pack()==extreme.pack(),"all fields");
 for(double sr:{44100.,48000.,96000.,192000.,384000.}){
  e->reset(sr);e->beginBlock(); bool exact=true;
  for(int n=0;n<4096;++n){
   float a=.12f*std::sin(n*.07f),b=.15f*std::sin(n*.13f),c=.2f*std::cos(n*.11f);
   auto x=e->strip(0,a),y=e->strip(1,b),z=e->strip(2,c);
   auto out=e->finish({x.l+y.l+z.l,x.r+y.r+z.r});exact&=out.l==a+b+c&&out.r==a+b+c;
  }
  check(exact,"default bit-identical stereo");check(e->meter(0)>.11f&&e->meter(1)>.14f&&e->meter(2)>.19f,"independent meters");
  mixer::Settings s;s.pan={0,100,50};s.mute=4;s.solo=1;s.master=40;e->set(s,{});
  for(int n=0;n<int(sr*.25);++n){e->strip(0,.1f);e->strip(1,.2f);e->strip(2,.3f);e->finish({0,0});}
  auto x=e->strip(0,.4f),y=e->strip(1,.4f),z=e->strip(2,.4f);
  check(x.l==.4f&&x.r==0&&y.l==0&&y.r==0&&z.l==0&&z.r==0,"pan mute solo");
  auto out=e->finish({x.l,x.r});check(out.l==.2f&&out.r==0,"master");
  double sums[4]{};
  for(int r=0;r<4;++r){
   e->reset(sr);s={};s.route=r;s.fx=80;e->set(s,tone::Settings::preset(2));
   for(int n=0;n<int(sr*.26);++n)e->finish({0,0});
   for(int n=0;n<int(sr*.2);++n){float input=n<int(sr*.04)?.32f*std::sin(float(n)*.014f):0.f;auto o=e->finish({input,input*.4f});sums[r]+=std::abs(o.r)+std::abs(o.l);if(!std::isfinite(o.l)||!std::isfinite(o.r)||std::abs(o.l)>.98f||std::abs(o.r)>.98f){check(false,"finite bounded");break;}}
   auto silent=e->finish({0,0});check(silent.l==0&&silent.r==0,"bounded tails");
  }
  // Conservative dry release envelope: maximum pinned WAV size / PCM
  // byte rate (1.358 seconds), plus the 25 ms contextual delay.
  // All routes, maximum FX and driven amp must be exactly silent at 1.5 s.
  for(int r=0;r<4;++r){
   s={};s.route=r;s.fx=100;e->reset(sr,s);e->set(s,tone::Settings::preset(4));
   bool silent=true,audible=false;
   for(int n=0;n<int(sr*1.52);++n){
    const float v=n<int(sr*1.383)?.2f*std::cos(float(n)*.037f):0.f;
    auto o=e->finish({v,v});if(n>=int(sr*1.5))silent&=o.l==0&&o.r==0;
    if(n>=int(sr*1.35)&&n<int(sr*1.38))audible|=std::abs(o.l)>.001f;
   }
   check(silent&&audible,"locked 1.5 second release with routed FX");
  }
  for(int a=0;a<4;++a)for(int b=a+1;b<4;++b)check(std::abs(sums[a]-sums[b])>.0001,"distinct routing");
  e->reset(sr);s={};s.mute=1;e->set(s,{});auto first=e->strip(0,.5f);check(first.l>.49f,"smoothed mute");
  auto bad=e->finish({std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()});check(std::isfinite(bad.l)&&std::isfinite(bad.r),"nonfinite input");
 }
 std::cout<<"G5.9 "<<checks<<" mixer checks, "<<fails<<" failures\n";return fails?1:0;
}
