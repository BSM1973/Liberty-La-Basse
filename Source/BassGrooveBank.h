#pragma once
#include <array>
#include <bit>
#include <algorithm>
#include <cstddef>
#include <cstdint>
namespace liberty::bass::grooves {
struct Entry {const char* name;const char* genre;const char* sig;int tempo,bars;const char* technique;const char* section;int complexity;};
inline constexpr int legacyCount=9;
inline constexpr int count=162;
inline constexpr std::array<Entry,count-legacyCount> extra={{
 {"Pop - Fondation","Pop","4/4",98,2,"Doigts","Intro",2},
 {"Pop - Contretemps","Pop","4/4",104,4,"Doigts","Couplet",3},
 {"Pop - Octaves","Pop","4/4",109,4,"Doigts","Refrain",4},
 {"Pop - Relance","Pop","4/4",113,2,"Doigts","Couplet",5},
 {"Pop - Pocket","Pop","4/4",101,4,"Doigts","Couplet",2},
 {"Pop - Syncope","Pop","4/4",107,4,"Doigts","Pont",3},
 {"Pop - Ascension","Pop","4/4",116,8,"Doigts","Refrain",4},
 {"Pop - Break","Pop","4/4",96,2,"Doigts","Pont",5},
 {"Pop - Final","Pop","4/4",104,4,"Doigts","Refrain",2},
 {"Rock - Fondation","Rock","4/4",118,2,"Médiator","Intro",2},
 {"Rock - Contretemps","Rock","4/4",124,4,"Médiator","Couplet",3},
 {"Rock - Octaves","Rock","4/4",129,4,"Médiator","Refrain",4},
 {"Rock - Relance","Rock","4/4",133,2,"Médiator","Couplet",5},
 {"Rock - Pocket","Rock","4/4",121,4,"Médiator","Couplet",2},
 {"Rock - Syncope","Rock","4/4",127,4,"Médiator","Pont",3},
 {"Rock - Ascension","Rock","4/4",136,8,"Médiator","Refrain",4},
 {"Rock - Break","Rock","4/4",116,2,"Médiator","Pont",5},
 {"Rock - Final","Rock","4/4",124,4,"Médiator","Refrain",2},
 {"Hard Rock - Fondation","Hard Rock","4/4",130,2,"Médiator","Intro",2},
 {"Hard Rock - Contretemps","Hard Rock","4/4",136,4,"Médiator","Couplet",3},
 {"Hard Rock - Octaves","Hard Rock","4/4",141,4,"Médiator","Refrain",4},
 {"Hard Rock - Relance","Hard Rock","4/4",145,2,"Médiator","Couplet",5},
 {"Hard Rock - Pocket","Hard Rock","4/4",133,4,"Médiator","Couplet",2},
 {"Hard Rock - Syncope","Hard Rock","4/4",139,4,"Médiator","Pont",3},
 {"Hard Rock - Ascension","Hard Rock","4/4",148,8,"Médiator","Refrain",4},
 {"Hard Rock - Break","Hard Rock","4/4",128,2,"Médiator","Pont",5},
 {"Hard Rock - Final","Hard Rock","4/4",136,4,"Médiator","Refrain",2},
 {"Metal - Fondation","Metal","4/4",160,2,"Médiator","Intro",2},
 {"Metal - Contretemps","Metal","4/4",166,4,"Médiator","Couplet",3},
 {"Metal - Octaves","Metal","4/4",171,4,"Médiator","Refrain",4},
 {"Metal - Relance","Metal","4/4",175,2,"Médiator","Couplet",5},
 {"Metal - Pocket","Metal","4/4",163,4,"Médiator","Couplet",2},
 {"Metal - Syncope","Metal","4/4",169,4,"Médiator","Pont",3},
 {"Metal - Ascension","Metal","4/4",178,8,"Médiator","Refrain",4},
 {"Metal - Break","Metal","4/4",158,2,"Médiator","Pont",5},
 {"Metal - Final","Metal","4/4",166,4,"Médiator","Refrain",2},
 {"Blues - Fondation","Blues","4/4",92,2,"Doigts","Intro",2},
 {"Blues - Contretemps","Blues","4/4",98,4,"Doigts","Couplet",3},
 {"Blues - Octaves","Blues","4/4",103,4,"Doigts","Refrain",4},
 {"Blues - Relance","Blues","4/4",107,2,"Doigts","Couplet",5},
 {"Blues - Pocket","Blues","4/4",95,4,"Doigts","Couplet",2},
 {"Blues - Syncope","Blues","4/4",101,4,"Doigts","Pont",3},
 {"Blues - Ascension","Blues","4/4",110,8,"Doigts","Refrain",4},
 {"Blues - Break","Blues","4/4",90,2,"Doigts","Pont",5},
 {"Blues - Final","Blues","4/4",98,4,"Doigts","Refrain",2},
 {"Jazz - Fondation","Jazz","4/4",120,2,"Doigts","Intro",2},
 {"Jazz - Contretemps","Jazz","4/4",126,4,"Doigts","Couplet",3},
 {"Jazz - Octaves","Jazz","4/4",131,4,"Doigts","Refrain",4},
 {"Jazz - Relance","Jazz","4/4",135,2,"Doigts","Couplet",5},
 {"Jazz - Pocket","Jazz","4/4",123,4,"Doigts","Couplet",2},
 {"Jazz - Syncope","Jazz","4/4",129,4,"Doigts","Pont",3},
 {"Jazz - Ascension","Jazz","4/4",138,8,"Doigts","Refrain",4},
 {"Jazz - Break","Jazz","4/4",118,2,"Doigts","Pont",5},
 {"Jazz - Final","Jazz","4/4",126,4,"Doigts","Refrain",2},
 {"Funk - Fondation","Funk","4/4",104,2,"Doigts","Intro",2},
 {"Funk - Contretemps","Funk","4/4",110,4,"Doigts","Couplet",3},
 {"Funk - Octaves","Funk","4/4",115,4,"Slap","Refrain",4},
 {"Funk - Relance","Funk","4/4",119,2,"Doigts","Couplet",5},
 {"Funk - Pocket","Funk","4/4",107,4,"Doigts","Couplet",2},
 {"Funk - Syncope","Funk","4/4",113,4,"Slap","Pont",3},
 {"Funk - Ascension","Funk","4/4",122,8,"Doigts","Refrain",4},
 {"Funk - Break","Funk","4/4",102,2,"Doigts","Pont",5},
 {"Funk - Final","Funk","4/4",110,4,"Doigts","Refrain",2},
 {"Soul - Fondation","Soul","4/4",82,2,"Doigts","Intro",2},
 {"Soul - Contretemps","Soul","4/4",88,4,"Doigts","Couplet",3},
 {"Soul - Octaves","Soul","4/4",93,4,"Doigts","Refrain",4},
 {"Soul - Relance","Soul","4/4",97,2,"Doigts","Couplet",5},
 {"Soul - Pocket","Soul","4/4",85,4,"Doigts","Couplet",2},
 {"Soul - Syncope","Soul","4/4",91,4,"Doigts","Pont",3},
 {"Soul - Ascension","Soul","4/4",100,8,"Doigts","Refrain",4},
 {"Soul - Break","Soul","4/4",80,2,"Doigts","Pont",5},
 {"Soul - Final","Soul","4/4",88,4,"Doigts","Refrain",2},
 {"R&B - Fondation","R&B","4/4",72,2,"Paume","Intro",2},
 {"R&B - Contretemps","R&B","4/4",78,4,"Paume","Couplet",3},
 {"R&B - Octaves","R&B","4/4",83,4,"Paume","Refrain",4},
 {"R&B - Relance","R&B","4/4",87,2,"Paume","Couplet",5},
 {"R&B - Pocket","R&B","4/4",75,4,"Paume","Couplet",2},
 {"R&B - Syncope","R&B","4/4",81,4,"Paume","Pont",3},
 {"R&B - Ascension","R&B","4/4",90,8,"Paume","Refrain",4},
 {"R&B - Break","R&B","4/4",70,2,"Paume","Pont",5},
 {"R&B - Final","R&B","4/4",78,4,"Paume","Refrain",2},
 {"Fusion - Fondation","Fusion","4/4",126,2,"Slap","Intro",2},
 {"Fusion - Contretemps","Fusion","4/4",132,4,"Slap","Couplet",3},
 {"Fusion - Octaves","Fusion","4/4",137,4,"Slap","Refrain",4},
 {"Fusion - Relance","Fusion","4/4",141,2,"Slap","Couplet",5},
 {"Fusion - Pocket","Fusion","4/4",129,4,"Slap","Couplet",2},
 {"Fusion - Syncope","Fusion","4/4",135,4,"Slap","Pont",3},
 {"Fusion - Ascension","Fusion","4/4",144,8,"Slap","Refrain",4},
 {"Fusion - Break","Fusion","4/4",124,2,"Slap","Pont",5},
 {"Fusion - Final","Fusion","4/4",132,4,"Slap","Refrain",2},
 {"Country - Fondation","Country","4/4",106,2,"Doigts","Intro",2},
 {"Country - Contretemps","Country","4/4",112,4,"Doigts","Couplet",3},
 {"Country - Octaves","Country","4/4",117,4,"Doigts","Refrain",4},
 {"Country - Relance","Country","4/4",121,2,"Doigts","Couplet",5},
 {"Country - Pocket","Country","4/4",109,4,"Doigts","Couplet",2},
 {"Country - Syncope","Country","4/4",115,4,"Doigts","Pont",3},
 {"Country - Ascension","Country","4/4",124,8,"Doigts","Refrain",4},
 {"Country - Break","Country","4/4",104,2,"Doigts","Pont",5},
 {"Country - Final","Country","4/4",112,4,"Doigts","Refrain",2},
 {"Reggae - Fondation","Reggae","4/4",74,2,"Doigts","Intro",2},
 {"Reggae - Contretemps","Reggae","4/4",80,4,"Doigts","Couplet",3},
 {"Reggae - Octaves","Reggae","4/4",85,4,"Doigts","Refrain",4},
 {"Reggae - Relance","Reggae","4/4",89,2,"Doigts","Couplet",5},
 {"Reggae - Pocket","Reggae","4/4",77,4,"Doigts","Couplet",2},
 {"Reggae - Syncope","Reggae","4/4",83,4,"Doigts","Pont",3},
 {"Reggae - Ascension","Reggae","4/4",92,8,"Doigts","Refrain",4},
 {"Reggae - Break","Reggae","4/4",72,2,"Doigts","Pont",5},
 {"Reggae - Final","Reggae","4/4",80,4,"Doigts","Refrain",2},
 {"Disco - Fondation","Disco","4/4",114,2,"Slap","Intro",2},
 {"Disco - Contretemps","Disco","4/4",120,4,"Slap","Couplet",3},
 {"Disco - Octaves","Disco","4/4",125,4,"Slap","Refrain",4},
 {"Disco - Relance","Disco","4/4",129,2,"Slap","Couplet",5},
 {"Disco - Pocket","Disco","4/4",117,4,"Slap","Couplet",2},
 {"Disco - Syncope","Disco","4/4",123,4,"Slap","Pont",3},
 {"Disco - Ascension","Disco","4/4",132,8,"Slap","Refrain",4},
 {"Disco - Break","Disco","4/4",112,2,"Slap","Pont",5},
 {"Disco - Final","Disco","4/4",120,4,"Slap","Refrain",2},
 {"Latin - Fondation","Latin","4/4",102,2,"Doigts","Intro",2},
 {"Latin - Contretemps","Latin","4/4",108,4,"Doigts","Couplet",3},
 {"Latin - Octaves","Latin","4/4",113,4,"Doigts","Refrain",4},
 {"Latin - Relance","Latin","4/4",117,2,"Doigts","Couplet",5},
 {"Latin - Pocket","Latin","4/4",105,4,"Doigts","Couplet",2},
 {"Latin - Syncope","Latin","4/4",111,4,"Doigts","Pont",3},
 {"Latin - Ascension","Latin","4/4",120,8,"Doigts","Refrain",4},
 {"Latin - Break","Latin","4/4",100,2,"Doigts","Pont",5},
 {"Latin - Final","Latin","4/4",108,4,"Doigts","Refrain",2},
 {"Progressive - Fondation","Progressive","4/4",138,2,"Médiator","Intro",2},
 {"Progressive - Contretemps","Progressive","4/4",144,4,"Médiator","Couplet",3},
 {"Progressive - Octaves","Progressive","4/4",149,4,"Médiator","Refrain",4},
 {"Progressive - Relance","Progressive","4/4",153,2,"Médiator","Couplet",5},
 {"Progressive - Pocket","Progressive","4/4",141,4,"Médiator","Couplet",2},
 {"Progressive - Syncope","Progressive","4/4",147,4,"Médiator","Pont",3},
 {"Progressive - Ascension","Progressive","4/4",156,8,"Médiator","Refrain",4},
 {"Progressive - Break","Progressive","4/4",136,2,"Médiator","Pont",5},
 {"Progressive - Final","Progressive","4/4",144,4,"Médiator","Refrain",2},
 {"Electronic - Fondation","Electronic","4/4",122,2,"Médiator","Intro",2},
 {"Electronic - Contretemps","Electronic","4/4",128,4,"Médiator","Couplet",3},
 {"Electronic - Octaves","Electronic","4/4",133,4,"Médiator","Refrain",4},
 {"Electronic - Relance","Electronic","4/4",137,2,"Médiator","Couplet",5},
 {"Electronic - Pocket","Electronic","4/4",125,4,"Médiator","Couplet",2},
 {"Electronic - Syncope","Electronic","4/4",131,4,"Médiator","Pont",3},
 {"Electronic - Ascension","Electronic","4/4",140,8,"Médiator","Refrain",4},
 {"Electronic - Break","Electronic","4/4",120,2,"Médiator","Pont",5},
 {"Electronic - Final","Electronic","4/4",128,4,"Médiator","Refrain",2},
 {"Cinematic - Fondation","Cinematic","4/4",66,2,"Doigts","Intro",2},
 {"Cinematic - Contretemps","Cinematic","4/4",72,4,"Doigts","Couplet",3},
 {"Cinematic - Octaves","Cinematic","4/4",77,4,"Doigts","Refrain",4},
 {"Cinematic - Relance","Cinematic","4/4",81,2,"Doigts","Couplet",5},
 {"Cinematic - Pocket","Cinematic","4/4",69,4,"Doigts","Couplet",2},
 {"Cinematic - Syncope","Cinematic","4/4",75,4,"Doigts","Pont",3},
 {"Cinematic - Ascension","Cinematic","4/4",84,8,"Doigts","Refrain",4},
 {"Cinematic - Break","Cinematic","4/4",64,2,"Doigts","Pont",5},
 {"Cinematic - Final","Cinematic","4/4",72,4,"Doigts","Refrain",2},
}};
struct Style {unsigned mask;std::array<int,8> intervals;};
inline constexpr std::array<Style,17> styles={{
 {0x5111u,{0,0,7,5,0,7,9,7}},
 {0x5555u,{0,0,0,7,0,0,3,5}},
 {0x555du,{0,0,3,0,5,0,7,3}},
 {0xd7d7u,{0,0,0,1,0,6,0,7}},
 {0x9111u,{0,4,7,9,10,9,7,4}},
 {0x1111u,{0,4,7,11,2,5,9,7}},
 {0xc949u,{0,12,7,0,3,10,7,0}},
 {0x5191u,{0,7,9,10,12,9,7,5}},
 {0x4989u,{0,0,7,3,10,7,5,0}},
 {0x4d29u,{0,7,12,3,10,14,7,5}},
 {0x5111u,{0,7,0,7,4,7,9,7}},
 {0x4941u,{0,0,7,5,0,7,3,0}},
 {0x5555u,{0,12,0,12,7,12,0,12}},
 {0x9449u,{0,7,0,5,7,10,7,0}},
 {0xb4a5u,{0,5,7,10,0,3,8,7}},
 {0x9549u,{0,0,12,0,7,0,12,7}},
 {0x1141u,{0,7,12,10,0,5,7,3}},
}};
struct Note {int start,length,pitch,velocity,art;};
inline constexpr unsigned mask(int id,int bar,int variation) {
 const int g=(id-legacyCount)/9,v=(id-legacyCount)%9;
 unsigned m=styles[std::size_t(g)].mask;
 switch(v){case 1:m^=1u<<3; m|=1u<<11;break;case 2:m|=0x4444u;break;case 3:m|=0x8000u;break;case 4:m&=0xdddd;break;case 5:m^=0x2020u;break;case 6:m|=0x8080u;break;case 7:m&=0x0fffu;break;case 8:m|=0x9000u;break;default:break;}
 if(bar%2&&v!=7)m^=1u<<((v+10)%15+1);
 if(variation==1)m|=1u<<((v+5)%15+1);
 if(variation==2)m^=1u<<((v+11)%15+1);
 m=(m|1u)&0xffffu;if(std::popcount(m)<3)m|=0x0441u;return m;
}
inline constexpr int pitch(int id,int bar,int step,int variation){
 const int g=(id-legacyCount)/9,v=(id-legacyCount)%9;
 const int root=28+(g%5)+((v+g/5)%3)*2;
 const int ix=(step/2+bar*2+v+variation)%8;
 int interval=step==0?0:styles[std::size_t(g)].intervals[std::size_t(ix)];
 if(v==2&&step%4==2)interval=12;
 if(v==6&&step>=8)interval=styles[std::size_t(g)].intervals[std::size_t((ix+2)%8)];
 return root+interval;
}
template<class Emit> void phrase(int id,int variation,int swing,int human,Emit emit){
 if(id<legacyCount||id>=count)return;
 const auto& d=extra[std::size_t(id-legacyCount)];
 const int g=(id-legacyCount)/9,v=(id-legacyCount)%9;
 for(int bar=0;bar<d.bars;++bar){
  const auto m=mask(id,bar,variation);
  for(int s=0;s<16;++s)if(m&(1u<<s)){
   int next=s+1;while(next<16&&!(m&(1u<<next)))++next;
   int offset=(s%2&&s+1<next&&swing>=60)?1:0;
   int length=std::max(1,std::min(next-s-offset,(g==3||g==8||v==5)?1:3));
   int vel=std::clamp(84+(s%4==0?22:0)+((s*7+bar*3+id)%7-3)*human/14,1,127);
   int art=(g==1||g==2||g==3||g==14||g==15)?1:g==8?4:(g==9||g==12||(g==6&&(v==2||v==5)))?(s%4==2?3:2):0;
   emit(Note{bar*16+s+offset,length,pitch(id,bar,s,variation),vel,art});
  }
 }
}
}
