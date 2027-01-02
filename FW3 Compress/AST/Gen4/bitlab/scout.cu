#include "scout.hpp"
#include "gpu_buffer.cuh"
#include <string>
namespace g4 {
namespace {
struct Row {u32 data[marks+2],n;};
void check(cudaError_t x) {
    if(x!=cudaSuccess) throw std::runtime_error(std::string("CUDA scout ")+cudaGetErrorString(x));
}
__device__ u64 look(const Row &x,u32 p) {
    const u32 k=p>>5,s=p&31;
    const u64 word=u64(x.data[k])|(u64(x.data[k+1])<<32);
    return s?(word>>s)|(u64(x.data[k+2])<<(64-s)):word;
}
template<bool record>
__global__ void scan(const Row *rows,u32 *tables,Hits *result,Policy policy) {
    const u32 f=blockIdx.y,k=blockIdx.x*blockDim.x+threadIdx.x;
    const Row &x=rows[f];
    const u32 p=32*k,span=policy.width+policy.hole;
    u32 hit=0,quality=0;
    if(p+span<=x.n) {
        u32 *table=tables+slotCount*f;
        const u64 word=u64(x.data[k])|(u64(x.data[k+1])<<32);
        u32 active=trigger(word,policy.level);
        if(x.n-p-span<31) active&=(1u<<(x.n-p-span+1))-1;
        while(active) {
            const u32 bit=__ffs(active)-1;
            active&=active-1;
            const u64 slice=span<=32?word>>bit:look(x,p+bit);
            const u32 key=seedKey(slice,policy),j=bucket(key);
            if constexpr(!record) {
                atomicMin(&table[j],p+bit);
            } else {
                const u32 a=table[j];
                if(a>=p+bit) continue;
                const u64 ref=look(x,a);
                if(seedKey(ref,policy)!=key) continue;
                const u64 right=look(x,p+bit)^ref;
                u32 q=right?__ffsll(right)-1:64;
                if(policy.hole && q<policy.width)
                    q+=min(32u,u32(__popcll(~right)));
                if(a>=32) q+=__clz(u32(look(x,p+bit-32)^look(x,a-32)));
                if(q>quality) {hit=(bit<<20)|(a+1);quality=q;}
            }
        }
    }
    if constexpr(record) result[f].v[k]=hit;
}
}
Scout::Scout(u32 n) {
    require(n && n<=256);
    capacity=n;
    try {
        check(cudaMallocHost(&packed,n*sizeof(Row)));
        check(cudaMallocHost(&delivery,n*sizeof(Hits)));
#if defined(G4_PIPE)
        check(cudaMallocHost(&other,n*sizeof(Hits)));
#endif
        input=allocateDevice(n*sizeof(Row));
        tables=allocateDevice(n*slotCount*sizeof(u32));
        output=allocateDevice(n*sizeof(Hits));
        for(auto &v:clock) {
            cudaEvent_t e;check(cudaEventCreate(&e));v=e;
        }
    } catch(...) {release();throw;}
}
void Scout::release() noexcept {
    if(packed) cudaFreeHost(packed);
    if(delivery) cudaFreeHost(delivery);
#if defined(G4_PIPE)
    if(other) cudaFreeHost(other);
#endif
    freeDevice(input,capacity*sizeof(Row));
    freeDevice(tables,capacity*slotCount*sizeof(u32));
    freeDevice(output,capacity*sizeof(Hits));
    for(auto e:clock) if(e) cudaEventDestroy(static_cast<cudaEvent_t>(e));
}
Scout::~Scout() {release();}
const Hits *Scout::run(std::span<const Tape> x,Policy rule,GpuTimes &tm) {
    require(rule.width>=24 && rule.width<=32 && rule.level<=4 && rule.hole<=24);
    const u32 n=u32(x.size());
    require(n>0 && n<=capacity);
    auto *rows=static_cast<Row*>(packed);
#if defined(G4_PIPE)
    std::swap(delivery,other);
#endif
    for(u32 i=0;i<n;++i) {
        rows[i].n=x[i].n;
        std::memcpy(rows[i].data,x[i].w.data(),byteCount(x[i].n));
        std::memset(reinterpret_cast<u8*>(rows[i].data)+byteCount(x[i].n),0,8);
    }
    cudaEvent_t e[4];
    for(u32 i=0;i<4;++i) e[i]=static_cast<cudaEvent_t>(clock[i]);
    check(cudaEventRecord(e[0]));
    check(cudaMemcpy(input,packed,n*sizeof(Row),cudaMemcpyHostToDevice));
    check(cudaEventRecord(e[1]));
    check(cudaMemset(tables,0xff,n*slotCount*sizeof(u32)));
    const dim3 grid(marks/128,n);
    scan<false><<<grid,128>>>(static_cast<Row*>(input),static_cast<u32*>(tables),static_cast<Hits*>(output),rule);
    scan<true><<<grid,128>>>(static_cast<Row*>(input),static_cast<u32*>(tables),static_cast<Hits*>(output),rule);
    check(cudaGetLastError());
    check(cudaEventRecord(e[2]));
    check(cudaMemcpy(delivery,output,n*sizeof(Hits),cudaMemcpyDeviceToHost));
    check(cudaEventRecord(e[3]));check(cudaEventSynchronize(e[3]));
    float ms;
    check(cudaEventElapsedTime(&ms,e[0],e[1]));tm.upload+=ms;
    check(cudaEventElapsedTime(&ms,e[1],e[2]));tm.search+=ms;
    check(cudaEventElapsedTime(&ms,e[2],e[3]));tm.download+=ms;
    return static_cast<Hits*>(delivery);
}
}
