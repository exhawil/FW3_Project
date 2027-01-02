#include "clock.hpp"
#include <cuda_runtime.h>
#include <string>
namespace g4 {
namespace {
constexpr u32 sampleBits=4096,chunk=sampleBits/32;
constexpr u32 clocks=1+30*4, tests=64*clocks;
struct Sample {u32 x[chunk],n;};
struct RankMask {u32 event[chunk],before[chunk],reset[chunk];};
struct Pool {
    Sample *src{},*samples{};
    RankMask *m{};
    float *scores{};
    Ranking *result{};
    u32 cap{};
    cudaEvent_t e[4]{};
} g;
void check(cudaError_t x) {
    if(x!=cudaSuccess) throw std::runtime_error(std::string("CUDA clock ")+cudaGetErrorString(x));
}
__global__ void makeRanks(const Sample *src,RankMask *m) {
    const u32 f=blockIdx.y,tag=blockIdx.x+2,i=threadIdx.x;
    const u32 len=31-__clz(tag);
    __shared__ u32 ranks[chunk];
    const u32 a=src[f].x[i],prev=i?src[f].x[i-1]:0;
    u32 event=~0u;
    for(u32 j=0;j<len;++j) {
        const u32 word=j?(a<<j)|(prev>>(32-j)):a;
        event&=word^(0u-(((tag>>(len-j-1))&1)^1));
    }
    const u32 add=__popc(event);
    ranks[i]=add;
    for(u32 step=1;step<chunk;step*=2) {
        __syncthreads();
        const u32 v=i>=step?ranks[i-step]:0;
        __syncthreads();
        ranks[i]+=v;
    }
    RankMask &row=m[f*30+tag-2];
    row.event[i]=event;
    row.before[i]=ranks[i]-add;
    __syncthreads();
    ranks[i]=event?(32*i+32-__clz(event)):0;
    for(u32 step=1;step<chunk;step*=2) {
        __syncthreads();
        const u32 v=i>=step?ranks[i-step]:0;
        __syncthreads();
        ranks[i]=max(ranks[i],v);
    }
    __syncthreads();
    row.reset[i]=i?ranks[i-1]:0;
}
__device__ Rule ruleFor(u32 k) {
    const u32 p=k%64+1, c=k/64;
    const u32 group=c?(c-1)/30:0;
    return Rule{p,c?2+(c-1)%30:0,c?(group==0?1u:group==1?p-1:group==2?2u:p):0};
}
__device__ float entropy(u32 n) {return n?float(n)*log2f(float(n)):0.f;}
__global__ void evaluate(const Sample *in,const RankMask *ranks,float *scores) {
    const u32 f=blockIdx.y, idx=blockIdx.x, t=threadIdx.x;
    const Rule rule=ruleFor(idx);
    const u32 p=rule.period;
    float *out=scores+f*tests+idx;
    if(rule.tag && (p<2 || (idx>=64*31 && idx<64*61 && p==2) ||
            (idx>=64*61 && idx<64*91 && p<=3))) {
        if(!t) *out=-1.e20f;
        return;
    }
    __shared__ u32 hist[4][64];
    __shared__ float costs[64];
    hist[t/64][t%64]=0;
    hist[2+t/64][t%64]=0;
    const u32 lane=t%32, warp=t/32;
    const u32 n=in[f].n;
    const RankMask *m=ranks+f*30+(rule.tag?rule.tag-2:0);
    __syncthreads();
    for(u32 j=warp;j<chunk && 32*j<n;j+=4) {
        const u32 bit=32*j+lane;
        if(bit<n) {
            const u32 earlier=m->event[j]&((1u<<lane)-1);
            const u32 cnt=rule.tag?m->before[j]+__popc(earlier):0;
            const u32 restart=earlier?32*j+32-__clz(earlier):m->reset[j];
            const u32 phase=(rule.extra==p?bit-restart:bit+cnt*rule.extra)%p;
            const u32 x=(in[f].x[j]>>lane)&1;
            atomicAdd(&hist[warp][phase],1+(x<<16));
        }
    }
    __syncthreads();
    if(t<64) {
        const u32 both=hist[0][t]+hist[1][t]+hist[2][t]+hist[3][t];
        const u32 total=both&65535,ones=both>>16;
        costs[t]=entropy(total)-entropy(ones)-entropy(total-ones);
    }
    for(u32 n2=32;n2;n2/=2) {
        __syncthreads();
        if(t<n2) costs[t]+=costs[t+n2];
    }
    if(!t) *out=float(n)-costs[0]-float(p-1)*1.25f;
}
__global__ void selectRules(const float *scores,Ranking *out) {
    const u32 f=blockIdx.y, family=blockIdx.x, t=threadIdx.x;
    __shared__ float s[128];
    __shared__ u32 b[128];
    const float *values=scores+f*tests;
    Guess *dst=family?out[f].extend:out[f].pace;
    u32 skip[ranks]{};
    for(u32 j=0;j<ranks;++j) {
        float best=-1.e30f;
        u32 which=0;
        for(u32 i=(family?64:0)+t;i<(family?tests:64);i+=128) {
            bool used=false;
            for(u32 k=0;k<j;++k) used|=(i==skip[k]);
            const float v=values[i];
            if(!used && v>best) {which=i;best=v;}
        }
        s[t]=best;b[t]=which;
        for(u32 step=64;step;step/=2) {
            __syncthreads();
            if(t<step && (s[t]<s[t+step] || (s[t]==s[t+step] && b[t]>b[t+step]))) {
                s[t]=s[t+step];b[t]=b[t+step];
            }
        }
        __syncthreads();
        skip[j]=b[0];
        if(!t) dst[j]={ruleFor(b[0]),s[0]};
        __syncthreads();
    }
}
}
void clockStart(u32 frames) {
    require(!g.cap && frames>0 && frames<=512);
    check(cudaMallocHost(&g.src,frames*sizeof(Sample)));
    check(cudaMalloc(&g.samples,frames*sizeof(Sample)));
    check(cudaMalloc(&g.m,frames*30*sizeof(RankMask)));
    check(cudaMalloc(&g.scores,frames*tests*sizeof(float)));
    check(cudaMalloc(&g.result,frames*sizeof(Ranking)));
    for(auto &e:g.e) check(cudaEventCreate(&e));
    g.cap=frames;
}
void clockRank(std::span<const Tape> x,Ranking *out,ScanMs &ms) {
    const u32 n=u32(x.size());
    require(n>0 && n<=g.cap);
    for(u32 i=0;i<n;++i) {
        auto &s=g.src[i];
        s.n=std::min(sampleBits,x[i].n);
        std::memset(s.x,0,sizeof(s.x));
        std::memcpy(s.x,x[i].w.data(),byteCount(s.n));
    }
    auto *e=g.e;
    check(cudaEventRecord(e[0]));
    check(cudaMemcpy(g.samples,g.src,n*sizeof(Sample),cudaMemcpyHostToDevice));
    check(cudaEventRecord(e[1]));
    makeRanks<<<dim3(30,n),chunk>>>(g.samples,g.m);
    evaluate<<<dim3(tests,n),128>>>(g.samples,g.m,g.scores);
    selectRules<<<dim3(2,n),128>>>(g.scores,g.result);
    check(cudaGetLastError());
    check(cudaEventRecord(e[2]));
    check(cudaMemcpy(out,g.result,n*sizeof(Ranking),cudaMemcpyDeviceToHost));
    check(cudaEventRecord(e[3]));check(cudaEventSynchronize(e[3]));
    float a;
    check(cudaEventElapsedTime(&a,e[0],e[1]));ms.up+=a;
    check(cudaEventElapsedTime(&a,e[1],e[2]));ms.kernel+=a;
    check(cudaEventElapsedTime(&a,e[2],e[3]));ms.down+=a;
}
void clockStop() {
    for(auto e:g.e) check(cudaEventDestroy(e));
    check(cudaFree(g.result));check(cudaFree(g.scores));check(cudaFree(g.m));
    check(cudaFree(g.samples));check(cudaFreeHost(g.src));g={};
}
} // namespace g4
