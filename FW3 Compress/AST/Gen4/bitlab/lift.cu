#include "lift.hpp"
#include "gpu_buffer.cuh"
#include <string>
namespace g4 {
namespace {
constexpr u32 count=32*33/2-1, samples=256;
struct Input {u64 w[frameBits/64+1];u32 n;};
void check(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("lift ")+cudaGetErrorString(e));
}
__device__ u32 take(const Input &x,u32 offset) {
    const u32 p=offset>>6,k=offset&63;
    return u32((x.w[p]>>k)|(k?x.w[p+1]<<(64-k):0));
}
__device__ u32 sum(u32 v) {
    for(u32 d=16;d;d>>=1) v+=__shfl_down_sync(0xffffffff,v,d);
    return v;
}
__global__ void costs(const Input *inputs,LiftRank *out) {
    const u32 index=blockIdx.x,c=blockIdx.y,f=blockIdx.z,t=threadIdx.x;
    const u32 i=index+1,w=u32((sqrtf(8.f*i+1.f)+1.f)*.5f),phase=i-w*(w-1)/2;
    const u32 lag=c%4+1,kind=c/4,d=lag*w;
    const auto &x=inputs[f];
    const u32 start=phase+(kind==2?2:1)*d;
    __shared__ u32 bins[33];
    __shared__ u32 total[8];
    if(t<33) bins[t]=0;
    __syncthreads();
    const u32 n=(x.n-start)/w;
    const u32 p=start+((t*n)/samples)*w;
    const u32 v=foldBits(take(x,p),take(x,p-d),kind==2?take(x,p-2*d):0,w,kind);
    const u32 len=32-__clz(v);
    const u32 m=__match_any_sync(0xffffffff,len);
    if((t&31)==__ffs(m)-1) atomicAdd(&bins[len],__popc(m));
    const u32 bits=sum(len?len-1:0);
    if(!(t&31)) total[t>>5]=bits;
    __syncthreads();
    if(t<32) {
        float H=0;
        for(u32 j=t;j<=w;j+=32) {
            const u32 q=bins[j];
            if(q) H+=q*(8.f-log2f(float(q)))+.72f;
        }
        for(u32 d=16;d;d>>=1) H+=__shfl_down_sync(0xffffffff,H,d);
        if(!t) {
            for(u32 j=0;j<8;++j) H+=total[j];
            const float price=start+float(n)*H/samples;
            out[(f*12+c)*count+index]={{w,phase,lag,kind},price};
        }
    }
}
__global__ void reduce(const LiftRank *matrix,LiftSet *out) {
    const u32 f=blockIdx.y,c=blockIdx.x,t=threadIdx.x;
    const LiftRank *row=matrix+(f*12+c)*count;
    unsigned long long key=~0ull;
    for(u32 k=t;k<count;k+=128) key=min(key,(u64(__float_as_uint(row[k].cost))<<32)|k);
    __shared__ unsigned long long winner;
    if(t==0) winner=~0ull;
    __syncthreads();
    for(u32 d=16;d;d>>=1) key=min(key,__shfl_down_sync(0xffffffff,key,d));
    if(!(t&31)) atomicMin(&winner,key);
    __syncthreads();
    if(t==0) out[f].best[c]=row[u32(winner)];
}
}
void rankLift(std::span<const Tape> x,LiftSet *out) {
    const u32 n=u32(x.size());
    require(n>=1 && n<=128);
    std::vector<Input> src(n);
    for(u32 i=0;i<n;++i) {
        require(x[i].n>=1024 && x[i].n<=frameBits);
        src[i].n=x[i].n;
        std::memcpy(src[i].w,x[i].w.data(),byteCount(x[i].n));
    }
    Device<Input> buf_inputs(n);auto *inputs=buf_inputs.get();
    Device<LiftRank> buf_matrix(n*12*count);auto *matrix=buf_matrix.get();
    Device<LiftSet> buf_ranked(n);auto *ranked=buf_ranked.get();
    check(cudaMemcpy(inputs,src.data(),n*sizeof(Input),cudaMemcpyHostToDevice));
    costs<<<dim3(count,12,n),samples>>>(inputs,matrix);
    check(cudaGetLastError());
    reduce<<<dim3(12,n),128>>>(matrix,ranked);
    check(cudaGetLastError());
    check(cudaMemcpy(out,ranked,n*sizeof(LiftSet),cudaMemcpyDeviceToHost));
}
}
