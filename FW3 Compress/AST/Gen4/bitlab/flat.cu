#include "outside.hpp"
#include <cuda_runtime.h>
#include <string>
namespace g4 {
namespace {
constexpr u32 tableBits=15+G4_WINDOW;
constexpr u32 tableSize=1u<<tableBits;
#if defined(G4_SPAN)
constexpr u32 banks=3;
#elif defined(G4_CONTEXT)
constexpr u32 banks=2;
#else
constexpr u32 banks=1;
#endif
void check(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("flat ")+cudaGetErrorString(e));
}
__device__ u64 window(const u64 *x,u32 q) {
    const u32 s=q&63;
    return s?slide(x[q>>6],x[(q>>6)+1],s):x[q>>6];
}
template<bool collect>
__global__ void sampleBits(const u64 *x,u32 *index,Outside *out,u32 first,u32 count,u32 last) {
    const u32 row=blockIdx.y,k=blockIdx.x*blockDim.x+threadIdx.x;
    const u32 f=first+row,n=f+1==count?last:frameBits;
    const u32 pos=k*64,w=f*words+k;
    u32 value=0;
    if(pos+64<=n) {
        const u64 a=x[w],b=x[w+1];
        u64 m=triggers(a,b)&(slide(a,b,7)^slide(a,b,34))&~(slide(a,b,22)^slide(a,b,43));
        if(pos+127>n) m&=(1ull<<(n-pos-63))-1;
        while(m) {
            const u32 bit=__ffsll(m)-1;
            const u64 sample=bit?slide(a,b,bit):a;
#if defined(G4_SPAN)
            if(pos+bit+1024<=n) {
                const u32 p=f*frameBits+pos+bit;
                const u64 t=(sample*0xd1342543de82ef95ull)^(window(x,p+137)*0x9e3779b97f4a7c15ull)^
                            (window(x,p+483)*0xa24baed4963ee407ull)^(window(x,p+960)*0x94d049bb133111ebull);
                const u32 key=2*tableSize+u32((t^(t>>29))>>(64-tableBits));
                if constexpr(!collect) atomicMin(index+key,p);
                else {
                    const u32 q=index[key];
                    if(q<f*frameBits && window(x,q)==sample && window(x,q+137)==window(x,p+137) &&
                       window(x,q+483)==window(x,p+483) && window(x,q+960)==window(x,p+960)) {
                        value=q+(63-bit)+1;
                        break;
                    }
                }
            }
#endif
#if defined(G4_CONTEXT)
            if(pos+bit+256<=n) {
                const u32 p=f*frameBits+pos+bit;
                const u64 t=(sample*0xd1342543de82ef95ull)^(window(x,p+64)*0x9e3779b97f4a7c15ull)^
                            (window(x,p+128)*0xa24baed4963ee407ull)^(window(x,p+192)*0x94d049bb133111ebull);
                const u32 key=tableSize+u32((t^(t>>29))>>(64-tableBits));
                if constexpr(!collect) atomicMin(index+key,p);
                else {
                    const u32 q=index[key];
                    if(q<f*frameBits && window(x,q)==sample && window(x,q+64)==window(x,p+64) &&
                       window(x,q+128)==window(x,p+128) && window(x,q+192)==window(x,p+192)) {
                        value=q+(63-bit)+1;
                        break;
                    }
                }
            }
            if(value) {m&=m-1;continue;}
#endif
            const u32 id=u32(((sample^(sample>>29))*0x9e3779b97f4a7c15ull)>>(64-tableBits));
            if constexpr(!collect) atomicMin(index+id,f*frameBits+pos+bit);
            else {
                const u32 q=index[id];
                if(q<f*frameBits && window(x,q)==sample) {
                    // All 64-bit matches beginning in this word contain its last bit.
                    // Returning the corresponding dictionary position needs no offset.
                    value=q+(63-bit)+1;
#if !defined(G4_CONTEXT)
                    break;
#endif
                }
            }
            m&=m-1;
        }
    }
    if constexpr(collect) out[row].loc[k]=value;
}
}
Across::Across(u32 cap):capacity(cap) {
    require(cap && cap<=groupCap);
    check(cudaMalloc(&samples,size_t(cap)*byteCount(frameBits)+16));
    check(cudaMalloc(&marks,microBatch*sizeof(Outside)));
    check(cudaMallocHost(&host,microBatch*sizeof(Outside)));
    check(cudaMalloc(&index,size_t(tableSize)*4*banks));
}
Across::~Across() {cudaFreeHost(host);cudaFree(samples);cudaFree(marks);cudaFree(index);}
void Across::begin(View data) {
    require(data.size() && data.size()<=size_t(capacity)*byteCount(frameBits));
    frames=u32((data.size()+byteCount(frameBits)-1)/byteCount(frameBits));
    last=u32((data.size()-size_t(frames-1)*byteCount(frameBits))*8);
    check(cudaMemcpy(samples,data.data(),data.size(),cudaMemcpyHostToDevice));
    check(cudaMemset(static_cast<u8*>(samples)+data.size(),0,16));
    check(cudaMemset(index,0xff,size_t(tableSize)*4*banks));
    sampleBits<false><<<dim3(words/128,frames),128>>>(static_cast<u64*>(samples),static_cast<u32*>(index),
                                                   static_cast<Outside*>(marks),0,frames,last);
    check(cudaGetLastError());
}
const Outside *Across::batch(u32 first,u32 count) {
    require(count && count<=microBatch && first<frames && count<=frames-first);
    sampleBits<true><<<dim3(words/128,count),128>>>(static_cast<u64*>(samples),static_cast<u32*>(index),
                                                static_cast<Outside*>(marks),first,frames,last);
    check(cudaGetLastError());
    check(cudaMemcpy(host,marks,count*sizeof(Outside),cudaMemcpyDeviceToHost));
    return static_cast<Outside*>(host);
}
} // namespace g4
