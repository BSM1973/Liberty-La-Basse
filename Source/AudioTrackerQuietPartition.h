#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

// A bounded, optional offline QA block plan. The caller retains the original
// uniform plan if no safer partition exists. An unavoidable voiced seam may
// remain at its original uniform coordinate, never moved into another gesture. No pitch, note or
// articulation thresholds are involved.
namespace at_evidence {
inline std::vector<std::int64_t> quietDensePartition(const float* pcm,std::int64_t count,int rate,int blocks){
 using I=std::int64_t;
 if(!pcm||rate<44100||rate>192000||count<=0||count>I(rate)*30||blocks<3||blocks>20)return {};
 const I margin=std::llround(rate*.250),radius=std::llround(rate*.040);
 const I minCore=std::llround(rate*.450),maxRead=I(rate)*2048/1000;
 const I grid=std::max<I>(1,std::llround(rate*.005));
 std::vector<I> uniform;
 for(int k=0;k<=blocks;++k)uniform.push_back(count*k/blocks);
 // A quiet interval must be quiet sample-by-sample, not just at a zero
 // crossing or an RMS trough. 80 ms context, at most -60 dBFS peak.
 std::vector<std::pair<I,I>> runs;
 I start=-1;
 for(I i=0;i<count;++i){
  if(!std::isfinite(pcm[i]))return {};
  if(std::abs(pcm[i])<=.001f){if(start<0)start=i;}
  else if(start>=0){if(i-start>=2*radius)runs.emplace_back(start,i);start=-1;}
 }
 if(start>=0&&count-start>=2*radius)runs.emplace_back(start,count);
 auto quiet=[&](I x){return std::any_of(runs.begin(),runs.end(),[&](const auto& r){return x-radius>=r.first&&x+radius<=r.second;});};
 int originalUnsafe=0;
 for(int k=1;k<blocks;++k)if(!quiet(uniform[std::size_t(k)]))++originalUnsafe;
 if(originalUnsafe==0)return uniform;
 std::vector<I> points{0,count};
 for(auto r:runs){
  const I a=std::max(minCore,r.first+radius),b=std::min(count-minCore,r.second-radius);
  if(a>b)continue;
  points.push_back(a);points.push_back(b);
  for(I x=((a+grid-1)/grid)*grid;x<=b;x+=grid)points.push_back(x);
 }
 for(int k=1;k<blocks;++k)points.push_back(uniform[std::size_t(k)]);
 std::sort(points.begin(),points.end());points.erase(std::unique(points.begin(),points.end()),points.end());
 const auto n=points.size();const I inf=std::numeric_limits<I>::max()/4;
 // A penalty greater than every possible accumulated displacement makes
 // fewer voiced seams the primary objective; movement is secondary.
 const I unsafePenalty=count*(blocks+1);
 std::vector<bool> safe(n,false);
 for(std::size_t j=1;j+1<n;++j)safe[j]=quiet(points[j]);
 std::vector<I> prev(n,inf),curr(n,inf);
 std::vector<std::vector<int>> parents(std::size_t(blocks+1),std::vector<int>(n,-1));
 prev[0]=0;
 for(int k=1;k<=blocks;++k){
  std::fill(curr.begin(),curr.end(),inf);
  for(std::size_t j=1;j<n;++j){
   const I end=points[j];
   if((k==blocks)!=(end==count))continue;
   const bool unsafe=end!=count&&!safe[j];
   // A non-quiet split is allowed only at its original index and sample.
   if(unsafe&&end!=uniform[std::size_t(k)])continue;
   if(end<I(k)*minCore||count-end<I(blocks-k)*minCore)continue;
   for(std::size_t i=j;i-->0;){
    const I begin=points[i],len=end-begin;
    if(len>maxRead)break;
    if(len<minCore||prev[i]==inf)continue;
    const I readStart=std::max<I>(0,begin-margin),readEnd=std::min(count,end+margin);
    if(readEnd-readStart>maxRead)continue;
    const I cost=prev[i]+std::abs(end-uniform[std::size_t(k)])+(unsafe?unsafePenalty:0);
    if(cost<curr[j]){curr[j]=cost;parents[std::size_t(k)][j]=int(i);}
   }
  }
  prev.swap(curr);
 }
 if(prev.back()==inf||prev.back()/unsafePenalty>=originalUnsafe)return {};
 std::vector<I> plan(std::size_t(blocks+1));std::size_t j=n-1;
 for(int k=blocks;k>=0;--k){
  plan[std::size_t(k)]=points[j];
  if(k){const int i=parents[std::size_t(k)][j];if(i<0)return {};j=std::size_t(i);}
 }
 return plan;
}
}
