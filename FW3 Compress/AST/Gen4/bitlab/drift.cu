#include "drift.hpp"
#include "gpu_buffer.cuh"
namespace g4 {
namespace {
#ifndef G4_VOTE_BITS
#define G4_VOTE_BITS 17
#endif
constexpr u32 depth=G4_VOTE_BITS,table=1<<depth,slots=frameBits>>8;
#if defined(G4_FAILSOFT)
constexpr u32 localFloor=144,globalFloor=16;
#elif defined(G4_THIN_VOTE)
constexpr u32 localFloor=32,globalFloor=32;
#else
constexpr u32 localFloor=80,globalFloor=80;
#endif
struct Row {u64 w[frameBits/64+2];u32 n;};
struct Hist {
    u32 head[table],count[slots];
#if defined(G4_MOVING)
    u32 band[localBins][slots];
#endif
};
void ensure(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("drift ")+cudaGetErrorString(e));
}
template<bool fill> __global__ void vote(const Row *input,Hist *work) {
    const u32 f=blockIdx.y,t=blockIdx.x*blockDim.x+threadIdx.x;
    const auto &x=input[f];auto &h=work[f];
    const u32 p=t*32;
    if(p+depth>x.n) return;
    const u64 z=(x.w[t>>1]>>(32*(t&1)))|((t&1)?x.w[(t>>1)+1]<<32:0);
    const u32 top=min(32u,x.n-p-depth+1);
#if defined(G4_THIN_VOTE)
    u32 active=u32(z^(z>>11));
#if G4_THIN_VOTE>=2
    active&=u32((z>>3)^(z>>15));
#endif
    if(top<32) active&=(1u<<top)-1;
    while(active) {
        const u32 b=__ffs(active)-1;
        active&=active-1;
#else
    for(u32 b=0;b<top;++b) {
#endif
        const auto key=u32(z>>b)&(table-1);
        if constexpr(fill) atomicMin(h.head+key,p+b);
        else {
            const u32 q=h.head[key];
            if(q<p+b) {
                const u32 j=(p+b-q)>>8;
                atomicAdd(&h.count[j],1);
#if defined(G4_MOVING)
                atomicAdd(&h.band[p>>14][j],1);
#endif
            }
        }
    }
}
__device__ u64 maxKey(u64 key,u64 *share) {
    for(u32 d=16;d;d>>=1) key=max(key,__shfl_down_sync(0xffffffff,key,d));
    const auto t=threadIdx.x;
    if(!(t&31)) share[t>>5]=key;
    __syncthreads();
    if(!t) {
        for(u32 j=1;j<blockDim.x/32;++j) share[0]=max(share[0],share[j]);
    }
    __syncthreads();
    const u64 best=share[0];
    __syncthreads();
    return best;
}
__global__ void dominant(const Row *input,const Hist *work,PathMap *output) {
    const u32 f=blockIdx.x,t=threadIdx.x;
    __shared__ u64 cache[32];
    const auto *r=work[f].count;
#if defined(G4_MOVING)
    if(blockIdx.y) r=work[f].band[blockIdx.y-1];
#endif
    const u32 n=input[f].n>>8;
    u32 chosen=0,peak=0;
    for(u32 pass=0;pass<2;++pass) {
        u64 key=0;
        for(u32 j=t+1;j+1<n;j+=blockDim.x) {
            if(pass && j+12>=chosen && j<=chosen+12) continue;
            const u32 score=r[j-1]+2*r[j]+r[j+1];
            key=max(key,(u64(score)<<32)|~j);
        }
        key=maxKey(key,cache);
        if(!pass) {chosen=~u32(key);peak=u32(key>>32);}
        else if(!t) {
            auto &location=blockIdx.y?output[f].local[blockIdx.y-1]:output[f].initial;
            location={chosen*256+128,peak-u32(key>>32),peak};
        }
    }
}
__device__ u64 at(const Row &row,u32 q) {
    const u32 i=q>>6,s=q&63;
    return s?(row.w[i]>>s)|(row.w[i+1]<<(64-s)):row.w[i];
}
__global__ void local(const Row *input,PathMap *output) {
    const u32 f=blockIdx.y,t=threadIdx.x,center=blockIdx.x*1024;
    const auto &r=input[f];
    auto hint=output[f].initial;
#if defined(G4_MOVING)
    const auto bin=output[f].local[center>>14];
    if(bin.excess>=localFloor) hint=bin;
#endif
    if(hint.excess<globalFloor || center+512>r.n || center<hint.distance) return;
    __shared__ int corr[1024];
    __shared__ u64 cache[32];
    const u32 base=hint.distance>512?hint.distance-512:16;
    const u32 p=center-512;
    for(u32 k=t;k<1024;k+=blockDim.x) {
        const auto d=base+k;
        int hits=0;
        if(p>=d) {
            for(u32 j=0;j<16;++j) hits+=__popcll(r.w[(p>>6)+j]^at(r,p-d+64*j));
            hits=1024-2*hits;
        }
        corr[k]=hits;
    }
    __syncthreads();
    u64 key=0;
    for(u32 k=t+7;k<1024-7;k+=blockDim.x) {
        int value=8*corr[k];
        for(int j=1;j<=7;++j) value+=(8-j)*(corr[k+j]+corr[k-j]);
        if(value>0) key=max(key,(u64(value)<<32)|~k);
    }
    key=maxKey(key,cache);
    if(!t && key) output[f].track[blockIdx.x]={base+~u32(key),int(key>>32)};
}
}
struct DriftBatch::State {
    u32 count;
    Device<Row> buf;
    Device<Hist> tmp;
    Device<PathMap> out;
    explicit State(u32 n):count(n),buf(n),tmp(n),out(n) {}
};
DriftBatch::DriftBatch(std::span<const Tape *const> src) {
    if(src.empty()) return;
    const u32 n=u32(src.size());require(n && n<=128);
    std::vector<Row> data(n);
    for(u32 i=0;i<n;++i) {
        require(src[i]->n>=32768 && src[i]->n<=frameBits);
        data[i].n=src[i]->n;std::memcpy(data[i].w,src[i]->w.data(),byteCount(src[i]->n));
    }
    active=std::make_unique<State>(n);
    auto &buf=active->buf;auto &tmp=active->tmp;auto &out=active->out;
    ensure(cudaMemcpy(buf.get(),data.data(),n*sizeof(Row),cudaMemcpyHostToDevice));
    ensure(cudaMemset(tmp.get(),0xff,n*sizeof(Hist)));
    ensure(cudaMemset2D(reinterpret_cast<u8*>(tmp.get())+offsetof(Hist,count),sizeof(Hist),0,sizeof(Hist)-offsetof(Hist,count),n));
    ensure(cudaMemset(out.get(),0,n*sizeof(PathMap)));
    vote<true><<<dim3(frameBits/32/128,n),128>>>(buf.get(),tmp.get());
    ensure(cudaGetLastError());
    vote<false><<<dim3(frameBits/32/128,n),128>>>(buf.get(),tmp.get());
    ensure(cudaGetLastError());
#if defined(G4_MOVING)
    dominant<<<dim3(n,localBins+1),256>>>(buf.get(),tmp.get(),out.get());
#else
    dominant<<<n,256>>>(buf.get(),tmp.get(),out.get());
#endif
    ensure(cudaGetLastError());
    local<<<dim3(tracks,n),256>>>(buf.get(),out.get());
    ensure(cudaGetLastError());
}
DriftBatch::~DriftBatch()=default;
void DriftBatch::finish(std::span<PathMap> map) {
    if(!active) {require(map.empty());return;}
    require(map.size()==active->count);
    ensure(cudaMemcpy(map.data(),active->out.get(),map.size_bytes(),cudaMemcpyDeviceToHost));
    active.reset();
}
void findDrift(std::span<const Tape> src,PathMap *map) {
    std::vector<const Tape*> rows;
    for(const auto &x:src) rows.push_back(&x);
    DriftBatch running(rows);running.finish({map,rows.size()});
}
}
