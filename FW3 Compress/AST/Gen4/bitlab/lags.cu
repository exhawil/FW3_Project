#include "lags.hpp"
#include <cuda_runtime.h>
#include <string>

namespace g4 {
namespace {
struct Row {u64 data[frameBits/64+1];u32 bits;};
struct Pool {
    Row *host{},*input{};
    float *gain{};
    Lags *rank{};
    cudaEvent_t e[4]{};
    u32 cap{};
} g;
void check(cudaError_t x) {
    if(x!=cudaSuccess) throw std::runtime_error(std::string("CUDA lag ")+cudaGetErrorString(x));
}
__device__ u64 look(const Row &x,u32 pos) {
    const u32 w=pos>>6,b=pos&63;
    return b?(x.data[w]>>b)|(x.data[w+1]<<(64-b)):x.data[w];
}
__device__ float term(u32 v) {return v?float(v)*log2f(float(v)):0.f;}
__device__ float cost(u32 v) {
    const u32 n=v&65535,n1=v>>16;
    return term(n)-term(n1)-term(n-n1);
}
__device__ u32 count(u64 x,u64 mask) {
    return __popcll(mask)+(__popcll(x&mask)<<16);
}
__device__ u32 reduce(u32 v) {
    for(int d=16;d;d>>=1) v+=__shfl_down_sync(0xffffffff,v,d);
    return v;
}
// Conditional information in a distant bit, with or without the last decoded bit.
// XOR differences alone miss effects that depend on both at once.
__global__ void score(const Row *input,float *scores) {
    const u32 f=blockIdx.y,j=blockIdx.x,t=threadIdx.x;
    const Row &row=input[f];
    const u32 d=distanceAt(j);
    const u32 p=sampleAt(row.bits,t);
    const u64 x=look(row,p),z=look(row,p-1),y=look(row,p-d);
    u32 h[4]={count(x,~z&~y),count(x,~z&y),count(x,z&~y),count(x,z&y)};
    __shared__ u32 sums[4][lagWords/32];
    for(u32 i=0;i<4;++i) {
        u32 value=reduce(h[i]);
        if(!(t&31)) sums[i][t>>5]=value;
    }
    __syncthreads();
    if(!t) {
        for(u32 i=0;i<4;++i) {
            h[i]=0;
            for(u32 w=0;w<lagWords/32;++w) h[i]+=sums[i][w];
        }
        const float raw=cost(h[0]+h[1]+h[2]+h[3]);
        const float local=cost(h[0]+h[1])+cost(h[2]+h[3]);
        const float distant=cost(h[0]+h[2])+cost(h[1]+h[3]);
        const float together=cost(h[0])+cost(h[1])+cost(h[2])+cost(h[3]);
        scores[f*lagCount+j]=fmaxf(0.f,fmaxf(raw-distant,local-together-0.75f));
    }
}
__global__ void best(const float *scores,Lags *out) {
    const u32 f=blockIdx.x,t=threadIdx.x;
    const float *a=scores+f*lagCount;
    __shared__ unsigned long long winner;
    constexpr u32 stride=256, count=lagCount/stride;
    static_assert(count*stride==lagCount);
    unsigned long long weight[count];
    for(u32 i=0;i<count;++i) {
        const u32 j=i*stride+t;
        weight[i]=(u64(__float_as_uint(a[j]))<<32)|u64(~j);
    }
    for(u32 k=0;k<topLags;++k) {
        if(!t) winner=0;
        unsigned long long v=0;
        for(u32 i=0;i<count;++i) v=max(v,weight[i]);
        for(int d=16;d;d>>=1) v=max(v,__shfl_down_sync(0xffffffff,v,d));
        __syncthreads();
        if(!(t&31)) atomicMax(&winner,v);
        __syncthreads();
        const u32 j=~u32(winner);
        if(t==j%stride) {
            out[f].list[k]=Lag{distanceAt(j),a[j]};
            weight[j/stride]=0;
        }
        __syncthreads();
    }
}
}
void lagStart(u32 cap) {
    require(cap>0 && cap<=512 && !g.cap);
    check(cudaMallocHost(&g.host,cap*sizeof(Row)));check(cudaMalloc(&g.input,cap*sizeof(Row)));
    check(cudaMalloc(&g.gain,cap*lagCount*sizeof(float)));check(cudaMalloc(&g.rank,cap*sizeof(Lags)));
    for(auto &e:g.e) check(cudaEventCreate(&e));
    g.cap=cap;
}
void lagRank(std::span<const Tape> x,Lags *dst,LagTimes &ms) {
    const u32 n=u32(x.size());
    require(n && n<=g.cap);
    for(u32 i=0;i<n;++i) {
        require(x[i].n>=73728 && x[i].n<=frameBits);
        g.host[i].bits=x[i].n;
        std::memcpy(g.host[i].data,x[i].w.data(),(wordCount(x[i].n)+1)*8);
    }
    auto *e=g.e;
    check(cudaEventRecord(e[0]));
    check(cudaMemcpy(g.input,g.host,n*sizeof(Row),cudaMemcpyHostToDevice));
    check(cudaEventRecord(e[1]));
    score<<<dim3(lagCount,n),lagWords>>>(g.input,g.gain);
    best<<<n,256>>>(g.gain,g.rank);
    check(cudaGetLastError());
    check(cudaEventRecord(e[2]));
    check(cudaMemcpy(dst,g.rank,n*sizeof(Lags),cudaMemcpyDeviceToHost));
    check(cudaEventRecord(e[3]));check(cudaEventSynchronize(e[3]));
    float v;
    check(cudaEventElapsedTime(&v,e[0],e[1]));ms.up+=v;
    check(cudaEventElapsedTime(&v,e[1],e[2]));ms.kernel+=v;
    check(cudaEventElapsedTime(&v,e[2],e[3]));ms.down+=v;
}
void lagStop() {
    for(auto e:g.e) check(cudaEventDestroy(e));
    check(cudaFree(g.rank));check(cudaFree(g.gain));check(cudaFree(g.input));check(cudaFreeHost(g.host));g={};
}
} // namespace g4
