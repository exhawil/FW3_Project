#include "alphabet.hpp"
#include <cuda_runtime.h>
#include <string>
namespace g4 {
namespace {
constexpr u32 hypotheses=(maxWidth*(maxWidth+1))/2-1;
struct Row {u32 x[frameBits/32+1],n;};
void check(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(e));
}
__device__ Alphabet rule(u32 i) {
    u32 w=2;
    while(i>=w) {i-=w;++w;}
    return {w,i};
}
__device__ double entropy(double x) {return x<=0?0:x*log2(x);}
__global__ void explore(const Row *rows,float *dest) {
    const u32 i=threadIdx.x,f=blockIdx.y,j=blockIdx.x;
    const Alphabet a=rule(j);
    const u32 span=1u<<a.width,step=a.width*span;
    const Row &row=rows[f];
    float *dst=dest+f*hypotheses+j;
    if(row.n<a.phase+step) {if(i==0) *dst=-1.e10f;return;}
    __shared__ u32 seen[alphabetSize/32],sums[128];
    const u32 total=(row.n-a.phase)/step;
    const u32 tiles=min(total,min(64u,1+8192/span));
    double score=0;
    for(u32 m=0;m<tiles;++m) {
        for(u32 k=i;k<(span+31)/32;k+=128) seen[k]=0;
        __syncthreads();
        const u32 start=a.phase+(m*total/tiles)*step;
        for(u32 k=i;k<span;k+=128) {
            const u32 p=start+k*a.width;
            const u64 x=u64(row.x[p>>5])|(u64(row.x[(p>>5)+1])<<32);
            const u32 w=u32(x>>(p&31))&(span-1);
            atomicOr(&seen[w>>5],1u<<(w&31));
        }
        __syncthreads();
        u32 n=0;
        for(u32 k=i;k<(span+31)/32;k+=128) n+=__popc(seen[k]);
        sums[i]=n;
        for(u32 off=64;off;off/=2) {
            __syncthreads();
            if(i<off) sums[i]+=sums[i+off];
        }
        if(!i) {
            const double r=double(sums[0])/span;
            const double gain=r*1.44269504+2*entropy(1-r)+entropy(r)-(1-r)*log2(r);
            score+=gain*span-2;
        }
        __syncthreads();
    }
    if(!i) *dst=float(score*total/tiles-8);
}
}
void rankAlphabet(std::span<const Tape> x,AlphabetSamples *out) {
    const u32 n=u32(x.size());
    require(n && n<=512);
    std::vector<Row> src(n);
    std::vector<float> scores(n*hypotheses);
    for(u32 i=0;i<n;++i) {
        src[i].n=x[i].n;
        std::memcpy(src[i].x,x[i].w.data(),byteCount(x[i].n));
    }
    Row *rows=nullptr;
    float *result=nullptr;
    check(cudaMalloc(&rows,sizeof(Row)*n));
    check(cudaMalloc(&result,scores.size()*sizeof(float)));
    check(cudaMemcpy(rows,src.data(),n*sizeof(Row),cudaMemcpyHostToDevice));
    explore<<<dim3(hypotheses,n),128>>>(rows,result);
    check(cudaGetLastError());
    check(cudaMemcpy(scores.data(),result,scores.size()*sizeof(float),cudaMemcpyDeviceToHost));
    check(cudaFree(result));check(cudaFree(rows));
    for(u32 i=0;i<n;++i) {
        auto *v=scores.data()+hypotheses*i;
        for(auto &r:out[i].rows) {
            const auto p=std::max_element(v,v+hypotheses);
            u32 w=2,j=u32(p-v);
            while(j>=w) {j-=w;++w;}
            r={{w,j},*p};
            *p=-1.e20f;
        }
    }
}
} // namespace g4
