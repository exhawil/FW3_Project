#include "synthetic.hpp"
#include <cuda_runtime.h>
#include <string>
namespace g4 {
namespace {
constexpr u32 wordsPer=128;
struct History {u64 w[wordsPer][3];};
struct Candidates {u64 w[tapCount+1][wordsPer];};
void check(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("pair ")+cudaGetErrorString(e));
}
__global__ void gather(const History *sample,Candidates *dst) {
    const u32 f=blockIdx.y,t=threadIdx.x,d=blockIdx.x;
    const u32 s=128-d;
    const auto &h=sample[f].w[t];
    dst[f].w[d][t]=s%64?(h[s/64]>>(s%64))|(h[1+s/64]<<(64-(s%64))):h[s/64];
}
__device__ u32 packed(u64 x,u64 mask) {
    return __popcll(mask)+(__popcll(mask&x)<<16);
}
__device__ float logN(u32 x) {return x?float(x)*log2f(float(x)):0;}
__device__ float cost(u32 pair) {
    const u32 n=pair&65535,ones=pair>>16;
    return logN(n)-logN(ones)-logN(n-ones);
}
__global__ void pairs(const Candidates *x,PairLaw *out) {
    const u32 f=blockIdx.y,idx=blockIdx.x*4+threadIdx.x/32;
    const u32 a=1+idx/tapCount,b=1+idx%tapCount,lane=threadIdx.x&31;
    if(b>a) return;
    u32 h[4]={};
    const auto &r=x[f];
    for(u32 t=lane;t<wordsPer;t+=32) {
        const u64 u=r.w[a][t],v=r.w[b][t],z=r.w[0][t];
        h[0]+=packed(z,~u&~v);h[1]+=packed(z,u&~v);
        h[2]+=packed(z,~u&v);h[3]+=packed(z,u&v);
    }
    for(u32 j=0;j<4;++j) for(int step=16;step;step/=2)
        h[j]+=__shfl_down_sync(0xffffffff,h[j],step);
    if(!lane) {
        float gain=cost(h[0]+h[1]+h[2]+h[3]);
        u32 lut=0;
        for(u32 k=0;k<4;++k) {
            gain-=cost(h[k]);
            lut|=u32((h[k]>>16)*2>(h[k]&65535))<<k;
        }
        out[f*tapCount*tapCount+idx]={a,b,lut,gain};
    }
}
__global__ void choose(const PairLaw *all,PairRank *dst) {
    const u32 f=blockIdx.x,t=threadIdx.x;
    const auto r=all+f*tapCount*tapCount;
    __shared__ float gs[tapCount],gd[tapCount];
    __shared__ u32 os[tapCount],od[tapCount];
    os[t]=t*tapCount+t;gs[t]=r[os[t]].gain;
    PairLaw top{1,1,0,-1e20f};
    for(u32 k=0;k<t;++k) {
        PairLaw proposal=r[t*tapCount+k];
        if(proposal.gain>top.gain) top=proposal;
    }
    od[t]=(top.a-1)*tapCount+top.b-1;gd[t]=top.gain;
    for(u32 step=tapCount/2;step;step/=2) {
        __syncthreads();
        if(t<step) {
            if(gs[t+step]>gs[t]) {gs[t]=gs[t+step];os[t]=os[t+step];}
            if(gd[t+step]>gd[t]) {gd[t]=gd[t+step];od[t]=od[t+step];}
        }
    }
    if(!t) dst[f]={r[os[0]],r[od[0]]};
}
}
void pairSearch(std::span<const Tape> src,PairRank *dst) {
    const u32 n=u32(src.size());
    require(n && n<=128);
    std::vector<History> input(n);
    for(u32 i=0;i<n;++i) {
        require(src[i].n>=16384);
        for(u32 t=0;t<wordsPer;++t) {
            const u32 start=t*(src[i].n-192)/(wordsPer-1);
            for(u32 k=0;k<3;++k) input[i].w[t][k]=src[i].at(start+64*k);
        }
    }
    History *samples=nullptr;
    Candidates *matrix=nullptr;
    PairLaw *all=nullptr;
    PairRank *ranking=nullptr;
    check(cudaMalloc(&samples,n*sizeof(History)));
    check(cudaMalloc(&matrix,n*sizeof(Candidates)));
    check(cudaMalloc(&all,n*tapCount*tapCount*sizeof(PairLaw)));
    check(cudaMalloc(&ranking,n*sizeof(PairRank)));
    check(cudaMemcpy(samples,input.data(),n*sizeof(History),cudaMemcpyHostToDevice));
    gather<<<dim3(tapCount+1,n),wordsPer>>>(samples,matrix);
    pairs<<<dim3(tapCount*tapCount/4,n),128>>>(matrix,all);
    choose<<<n,tapCount>>>(all,ranking);
    check(cudaGetLastError());
    check(cudaMemcpy(dst,ranking,n*sizeof(PairRank),cudaMemcpyDeviceToHost));
    check(cudaFree(ranking));check(cudaFree(all));check(cudaFree(matrix));check(cudaFree(samples));
}
} // namespace g4
