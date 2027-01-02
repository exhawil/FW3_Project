#include "finder.hpp"
#include <cuda_runtime.h>
#include <cstdio>
#include <string>

namespace g4 {
namespace {
struct Input {u64 w[words+1];u32 n;};
struct Device {
    Input *pack{},*input{};
    Index *out{};
    u32 limit{};
    cudaEvent_t stamps[4]{};
} g;
void check(cudaError_t code) {
    if(code!=cudaSuccess) throw std::runtime_error(std::string("CUDA ")+cudaGetErrorString(code));
}
template<bool emit>
__global__ void discover(const Input *src,Index *dst) {
    const u32 f=blockIdx.y;
    const u32 k=blockIdx.x*blockDim.x+threadIdx.x;
    const Input &in=src[f];
    Index &ix=dst[f];
    const u32 p=k*64;
    u64 found=0;
    if(p+32<=in.n) {
        const u64 x=in.w[k],y=in.w[k+1];
        const u32 count=in.n-31-p;
        u64 mask=triggers(x,y)&(count>=64?~0ull:((1ull<<count)-1));
        while(mask) {
            const u32 j=__ffsll(mask)-1, val=seed(x,y,j);
            u32 *addr=ix.first+slot(val);
            if constexpr(!emit) atomicMin(addr,p+j);
            else {
                const u32 a=*addr;
                if(a<p+j && seed(in.w[a>>6],in.w[(a>>6)+1],a&63)==val) found|=1ull<<j;
            }
            mask&=mask-1;
        }
    }
    if constexpr(emit) ix.match[k]=found;
}
}
void gpuStart(u32 capacity) {
    require(capacity && capacity<=512 && !g.limit);
    cudaDeviceProp prop{};
    int idx=0;
    check(cudaGetDevice(&idx));check(cudaGetDeviceProperties(&prop,idx));
    std::printf("gpu=%s capacity=%u deviceBytes=%zu\n",prop.name,capacity,capacity*(sizeof(Input)+sizeof(Index)));
    check(cudaMallocHost(&g.pack,capacity*sizeof(Input)));
    check(cudaMalloc(&g.input,capacity*sizeof(Input)));
    check(cudaMalloc(&g.out,capacity*sizeof(Index)));
    for(auto &e:g.stamps) check(cudaEventCreate(&e));
    g.limit=capacity;
}
void gpuIndex(std::span<const Tape> frames,Index *dst,GpuTimes &times) {
    const u32 count=u32(frames.size());
    require(count && count<=g.limit);
    for(u32 i=0;i<count;++i) {
        auto &s=g.pack[i];
        s.n=frames[i].n;
        std::memcpy(s.w,frames[i].w.data(),(wordCount(s.n)+1)*sizeof(u64));
    }
    auto *e=g.stamps;
    check(cudaEventRecord(e[0]));
    check(cudaMemcpy(g.input,g.pack,count*sizeof(Input),cudaMemcpyHostToDevice));
    check(cudaEventRecord(e[1]));
    check(cudaMemset(g.out,0xff,count*sizeof(Index)));
    dim3 grid(words/128,count);
    discover<false><<<grid,128>>>(g.input,g.out);
    discover<true><<<grid,128>>>(g.input,g.out);
    check(cudaGetLastError());
    check(cudaEventRecord(e[2]));
    check(cudaMemcpy(dst,g.out,count*sizeof(Index),cudaMemcpyDeviceToHost));
    check(cudaEventRecord(e[3]));check(cudaEventSynchronize(e[3]));
    float x;
    check(cudaEventElapsedTime(&x,e[0],e[1]));times.upload+=x;
    check(cudaEventElapsedTime(&x,e[1],e[2]));times.search+=x;
    check(cudaEventElapsedTime(&x,e[2],e[3]));times.download+=x;
}
void gpuStop() {
    for(auto e:g.stamps) check(cudaEventDestroy(e));
    check(cudaFree(g.out));check(cudaFree(g.input));check(cudaFreeHost(g.pack));g={};
}
} // namespace g4
