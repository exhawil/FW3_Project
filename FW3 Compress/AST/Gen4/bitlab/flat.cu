#include "outside.hpp"
#include "gpu_buffer.cuh"
#include <string>
namespace g4 {
namespace {
constexpr u32 ceiling=std::min(27u,15u+G4_WINDOW);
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
__device__ u64 window(const u64 *x,Address q) {
    const u32 s=u32(q&63);
    return s?slide(x[q>>6],x[(q>>6)+1],s):x[q>>6];
}
// A 1GiB window needs 33-bit positions. Keep the index at 32 bits by
// recording pairs of adjacent starts. The content at lookup disambiguates
// them since a legal seed has at least one transition in its first 32 bits.
__device__ u32 bucket(Address p) {
    return u32(p>>(G4_WINDOW>13?1:0));
}
__device__ Address locate(const u64 *x,u32 token,u64 sample,Address end) {
#if G4_WINDOW>13
    const Address q=Address(token)*2;
    if(q>=end) return q;
    return q+(window(x,q)!=sample);
#else
    return token;
#endif
}
template<bool collect>
__global__ void sampleBits(const u64 *x,u32 *index,Outside *out,u32 first,u32 count,u32 last,u32 bits) {
#if defined(G4_FITTED)
    const u32 tableBits=bits;
#else
    constexpr u32 tableBits=ceiling;
#endif
    const u32 tableSize=1u<<tableBits;
    const u32 row=blockIdx.y,k=blockIdx.x*blockDim.x+threadIdx.x;
    const u32 f=first+row,n=f+1==count?last:frameBits;
    const u32 pos=k*64,w=f*words+k;
    const Address origin=Address(f)*frameBits;
    Address value=0;
    if(pos+64<=n) {
        const u64 a=x[w],b=x[w+1];
        u64 m=triggers(a,b)&(slide(a,b,7)^slide(a,b,34))&~(slide(a,b,22)^slide(a,b,43));
        if(pos+127>n) m&=(1ull<<(n-pos-63))-1;
        while(m) {
            const u32 bit=__ffsll(m)-1;
            const u64 sample=bit?slide(a,b,bit):a;
#if defined(G4_SPAN)
            if(pos+bit+1024<=n) {
                const Address p=origin+pos+bit;
                const u64 t=(sample*0xd1342543de82ef95ull)^(window(x,p+137)*0x9e3779b97f4a7c15ull)^
                            (window(x,p+483)*0xa24baed4963ee407ull)^(window(x,p+960)*0x94d049bb133111ebull);
                const u32 key=2*tableSize+u32((t^(t>>29))>>(64-tableBits));
                if constexpr(!collect) atomicMin(index+key,bucket(p));
                else {
                    const Address q=locate(x,index[key],sample,origin);
                    if(q<origin && window(x,q)==sample && window(x,q+137)==window(x,p+137) &&
                       window(x,q+483)==window(x,p+483) && window(x,q+960)==window(x,p+960)) {
                        value=q+(63-bit)+1;
                        break;
                    }
                }
            }
#endif
#if defined(G4_CONTEXT)
            if(pos+bit+256<=n) {
                const Address p=origin+pos+bit;
                const u64 t=(sample*0xd1342543de82ef95ull)^(window(x,p+64)*0x9e3779b97f4a7c15ull)^
                            (window(x,p+128)*0xa24baed4963ee407ull)^(window(x,p+192)*0x94d049bb133111ebull);
                const u32 key=tableSize+u32((t^(t>>29))>>(64-tableBits));
                if constexpr(!collect) atomicMin(index+key,bucket(p));
                else {
                    const Address q=locate(x,index[key],sample,origin);
                    if(q<origin && window(x,q)==sample && window(x,q+64)==window(x,p+64) &&
                       window(x,q+128)==window(x,p+128) && window(x,q+192)==window(x,p+192)) {
                        value=q+(63-bit)+1;
                        break;
                    }
                }
            }
            if(value) {m&=m-1;continue;}
#endif
            const u32 id=u32(((sample^(sample>>29))*0x9e3779b97f4a7c15ull)>>(64-tableBits));
            if constexpr(!collect) atomicMin(index+id,bucket(origin+pos+bit));
            else {
                const Address q=locate(x,index[id],sample,origin);
                if(q<origin && window(x,q)==sample) {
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
    if constexpr(collect) {
        out[row].loc[k]=u32(value);
#if G4_WINDOW>13
        const u32 high=__ballot_sync(0xffffffff,(value>>32)!=0);
        if(!(k&31)) out[row].high[k>>5]=high;
#endif
    }
}
}
Across::Across(u32 cap):capacity(cap) {
    require(cap && cap<=groupCap);
    try {
        marks=allocateDevice(microBatch*sizeof(Outside));
        check(cudaMallocHost(&host,microBatch*sizeof(Outside)));
#if !defined(G4_FITTED)
        inputBytes=size_t(cap)*byteCount(frameBits)+16;
        slotBytes=(size_t(1)<<ceiling)*4*banks;activeBits=ceiling;
        samples=allocateDevice(inputBytes);
        index=allocateDevice(slotBytes);
#endif
    } catch(...) {
        if(host) cudaFreeHost(host);
        freeDevice(marks,microBatch*sizeof(Outside));
        freeDevice(samples,inputBytes);freeDevice(index,slotBytes);
        throw;
    }
}
Across::~Across() {
    cudaFreeHost(host);freeDevice(marks,microBatch*sizeof(Outside));
    freeDevice(samples,inputBytes);freeDevice(index,slotBytes);
}
void Across::begin(View data) {
    require(data.size() && data.size()<=size_t(capacity)*byteCount(frameBits));
#if defined(G4_FITTED)
    const size_t reserve=std::bit_ceil(data.size());
    activeBits=std::min(ceiling,u32(std::bit_width(reserve)));
    auto grow=[](void *&p,size_t &held,size_t needed) {
        if(needed<=held) return;
        freeDevice(p,held);p=nullptr;held=0;
        p=allocateDevice(needed);held=needed;
    };
    grow(samples,inputBytes,reserve+16);
    grow(index,slotBytes,(size_t(1)<<activeBits)*4*banks);
#endif
    frames=u32((data.size()+byteCount(frameBits)-1)/byteCount(frameBits));
    last=u32((data.size()-size_t(frames-1)*byteCount(frameBits))*8);
    check(cudaMemcpy(samples,data.data(),data.size(),cudaMemcpyHostToDevice));
    check(cudaMemset(static_cast<u8*>(samples)+data.size(),0,16));
    check(cudaMemset(index,0xff,(size_t(1)<<activeBits)*4*banks));
    sampleBits<false><<<dim3(words/128,frames),128>>>(static_cast<u64*>(samples),static_cast<u32*>(index),
                                                   static_cast<Outside*>(marks),0,frames,last,activeBits);
    check(cudaGetLastError());
}
const Outside *Across::batch(u32 first,u32 count) {
    require(count && count<=microBatch && first<frames && count<=frames-first);
    sampleBits<true><<<dim3(words/128,count),128>>>(static_cast<u64*>(samples),static_cast<u32*>(index),
                                                static_cast<Outside*>(marks),first,frames,last,activeBits);
    check(cudaGetLastError());
    check(cudaMemcpy(host,marks,count*sizeof(Outside),cudaMemcpyDeviceToHost));
    return static_cast<Outside*>(host);
}
} // namespace g4
