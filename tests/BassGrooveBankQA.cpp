#include "../Source/BassGrooveBank.h"
#include <iostream>
#include <set>
#include <string>
#include <vector>
using namespace liberty::bass::grooves;
int main(){
 int checks=0,fails=0;auto ck=[&](bool v){++checks;if(!v)++fails;};
 std::set<std::string> names,genres,phrases;
 for(int id=legacyCount;id<count;++id){
  const auto& d=extra[id-legacyCount];ck(names.insert(d.name).second);genres.insert(d.genre);
  ck(d.tempo>=40&&d.tempo<=240&&(d.bars==2||d.bars==4||d.bars==8));
  for(int variant=0;variant<3;++variant){
   int previous=0,n=0;std::string key;
   phrase(id,variant,70,50,[&](Note x){ck(x.start>=previous&&x.start+x.length<=d.bars*16&&x.length>0&&x.pitch>=28&&x.pitch<=64&&x.velocity>=1&&x.velocity<=127&&x.art>=0&&x.art<=21);previous=x.start+x.length;++n;key+=std::to_string(x.start)+":"+std::to_string(x.pitch)+":"+std::to_string(x.length)+";";});
   if(!(n>=d.bars*3&&n<=128)){std::cerr<<"density "<<id<<" "<<variant<<" "<<n<<"\n";}ck(n>=d.bars*3&&n<=128);
   if(variant==0){auto unique=phrases.insert(key).second;if(!unique)std::cerr<<"duplicate "<<id<<" "<<d.name<<"\n";ck(unique);}
  }
 }
 ck(count>=150&&names.size()==153&&genres.size()==17&&phrases.size()==153);
 std::cout<<count<<" grooves / "<<genres.size()<<" genres / "<<checks<<" checks / "<<fails<<" failures\n";return fails?1:0;
}
