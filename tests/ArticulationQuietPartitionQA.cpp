#include "../Source/AudioTrackerQuietPartition.h"
#include <iostream>
using at_evidence::quietDensePartition;
int main(){
 int checks=0;
 for(int rate:{44100,48000,96000,192000}){
  using I=std::int64_t;
  auto sample=[&](double s){return I(std::llround(s*rate));};
  // Silence between independent gestures. Uniform 1.3625s would cut
  // the first sustained note; this plan must move it to real silence.
  std::vector<float> pcm(std::size_t(sample(5.45)),0.f);
  auto voiced=[&](double a,double b){for(I i=sample(a);i<sample(b);++i)pcm[std::size_t(i)]=float(.3*std::sin(i*.1));};
  voiced(.27,1.47);voiced(1.55,1.75);voiced(2.95,2.951);voiced(4.40,4.465);
  auto plan=quietDensePartition(pcm.data(),pcm.size(),rate,4);
  if(plan.size()!=5||plan.front()!=0||plan.back()!=I(pcm.size())||plan[1]<=sample(1.47))return 1;
  for(std::size_t k=1;k+1<plan.size();++k)for(I i=plan[k]-sample(.04);i<plan[k]+sample(.04);++i)
   if(std::abs(pcm[std::size_t(i)])>.001f)return 2;
  for(std::size_t k=1;k<plan.size();++k)
   if(std::min(I(pcm.size()),plan[k]+sample(.25))-std::max<I>(0,plan[k-1]-sample(.25))>I(rate)*2048/1000)return 3;
  ++checks;
  // No silence: never manufacture a split at a zero crossing.
  std::fill(pcm.begin(),pcm.end(),.2f);
  if(!quietDensePartition(pcm.data(),pcm.size(),rate,4).empty())return 4;
  ++checks;
  // Uniform already quiet: unchanged frame budget and boundaries.
  std::fill(pcm.begin(),pcm.end(),0.f);
  plan=quietDensePartition(pcm.data(),pcm.size(),rate,4);
  if(plan.size()!=5)return 5;
  for(int k=0;k<=4;++k)if(plan[std::size_t(k)]!=I(pcm.size())*k/4)return 6;
  ++checks;
  // G3.12: a continuous first gesture makes its nominal seam unavoidable.
  // The second seam can nevertheless move to a verified quiet interval.
  pcm.assign(std::size_t(sample(4.2)),.2f);
  for(I i=sample(2.88);i<sample(3.04);++i)pcm[std::size_t(i)]=0.f;
  plan=quietDensePartition(pcm.data(),pcm.size(),rate,3);
  if(plan.size()!=4||plan[1]!=I(pcm.size())/3||plan[2]<sample(2.92)||plan[2]>sample(3.00))return 9;
  for(std::size_t k=1;k<plan.size();++k)
   if(std::min(I(pcm.size()),plan[k]+sample(.25))-std::max<I>(0,plan[k-1]-sample(.25))>I(rate)*2048/1000)return 10;
  ++checks;
  // A short quiet crossing must not be used, even if it is near a seam.
  std::fill(pcm.begin(),pcm.end(),.2f);
  for(I i=sample(2.98);i<sample(3.02);++i)pcm[std::size_t(i)]=0.f;
  if(!quietDensePartition(pcm.data(),pcm.size(),rate,3).empty())return 11;
  ++checks;
  // Unsupported scope, non-finite content, insufficient quiet context.
  if(!quietDensePartition(pcm.data(),pcm.size(),rate,2).empty())return 7;
  pcm[0]=std::numeric_limits<float>::quiet_NaN();
  if(!quietDensePartition(pcm.data(),pcm.size(),rate,4).empty())return 8;
  ++checks;
 }
 std::cout<<"G3.12 quiet partition: "<<checks<<" deterministic checks at four rates\n";
}
