#include "mirror.hpp"
#include "gpu_buffer.cuh"
namespace g4 {
namespace {
constexpr u32 search=32*33/2, probes=256, depth=10, symbols=1u<<depth;
struct Probe {u64 w[frameBits/64+1];u32 n;};
void ensure(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("turn ")+cudaGetErrorString(e));
}
__device__ u64 wordAt(const Probe &x,u32 p) {
    const auto a=p>>6,b=p&63;
    return __funnelshift_r(u32(x.w[a]>>(b&32)),u32((b&32)?x.w[a+1]:x.w[a]>>32),b);
}
__device__ u32 warpSum(u32 a) {
    for(u32 d=16;d;d>>=1) a+=__shfl_down_sync(0xffffffff,a,d);
    return a;
}
// Estimate the uncertainty remaining after the last depth bits. Do not
// reward a singleton just because training and scoring see the same bit.
__global__ void scan(const Probe *src,int *results) {
    const u32 f=blockIdx.y,t=threadIdx.x,i=blockIdx.x;
    const u32 width=u32((sqrtf(8.f*i+1.f)+1.f)*.5f);
    const u32 phase=i-width*(width-1)/2;
    __shared__ u32 hist[symbols];
    __shared__ int sums[8];
    for(u32 k=t;k<symbols;k+=probes) hist[k]=0;
    __syncthreads();
    const Probe &x=src[f];
    const u32 p=phase+(((x.n-128)*t/probes)/width)*width;
    u64 samples=0;
    if(i==0) samples=wordAt(x,p)|(wordAt(x,p+32)<<32);
    else for(u32 j=0;j<32+depth;j+=width) {
        const u32 unit=__brev(u32(wordAt(x,p+j)))>>(32-width);
        samples|=u64(unit)<<j;
    }
    for(u32 j=0;j<32;++j) {
        const u32 k=u32(samples)&(symbols-1);
        atomicAdd(&hist[k],1+((u32(samples>>depth)&1u)<<16));
        samples>>=1;
    }
    __syncthreads();
    int subtotal=0;
    for(u32 k=t;k<symbols;k+=probes) {
        const u32 a=hist[k];
        const int n=a&65535,skew=int(a>>16)*2-n;
        subtotal+=((skew*skew-n)*int64_t(256))/(n+8);
    }
    const int s=int(warpSum(u32(subtotal)));
    if(!(t&31)) sums[t>>5]=s;
    __syncthreads();
    if(!t) {
        int total=0;
        for(int j=0;j<8;++j) total+=sums[j];
        results[f*search+i]=total;
    }
}
__global__ void choose(const int *scores,ScanResult *out) {
    const u32 f=blockIdx.x,t=threadIdx.x;
    const auto *row=scores+f*search;
    unsigned long long key=0;
    for(u32 i=t;i<search;i+=128) {
        const u32 score=u32(row[i])^0x80000000u;
        key=max(key,(u64(score)<<32)|~i);
    }
    __shared__ unsigned long long best;
    if(!t) best=0;
    __syncthreads();
    for(u32 d=16;d;d>>=1) key=max(key,__shfl_down_sync(0xffffffff,key,d));
    if(!(t&31)) atomicMax(&best,key);
    __syncthreads();
    if(!t) {
        const u32 i=~u32(best);
        const u32 w=u32((sqrtf(8.f*i+1.f)+1.f)*.5f);
        out[f]={{w,i-w*(w-1)/2},row[0],row[i]};
    }
}
}
void scanMirrors(std::span<const Tape> inputs,ScanResult *out) {
    const u32 n=u32(inputs.size());
    require(n && n<=128);
    std::vector<Probe> src(n);
    for(u32 i=0;i<n;++i) {
        require(inputs[i].n>=1024 && inputs[i].n<=frameBits);
        src[i].n=inputs[i].n;
        std::memcpy(src[i].w,inputs[i].w.data(),byteCount(inputs[i].n));
    }
    Device<Probe> gpu(n);Device<int> scores(n*search);Device<ScanResult> best(n);
    ensure(cudaMemcpy(gpu.get(),src.data(),n*sizeof(Probe),cudaMemcpyHostToDevice));
    scan<<<dim3(search,n),probes>>>(gpu.get(),scores.get());ensure(cudaGetLastError());
    choose<<<n,128>>>(scores.get(),best.get());ensure(cudaGetLastError());
    ensure(cudaMemcpy(out,best.get(),n*sizeof(ScanResult),cudaMemcpyDeviceToHost));
}
}
