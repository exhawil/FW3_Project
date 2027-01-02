#include "outside.hpp"
#include <cuda_runtime.h>
#include <string>
namespace g4 {
namespace {
struct Row {u64 x[words+1];u32 n;};
void check(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("across ")+cudaGetErrorString(e));
}
__device__ u64 get(const Row &row,u32 p) {
    const u32 k=p>>6,s=p&63;
    return s?slide(row.x[k],row.x[k+1],s):row.x[k];
}
constexpr u32 buckets=1u<<(15+G4_WINDOW);
template<bool collect>
__global__ void search(const Row *rows,u32 *table,Outside *out) {
    const u32 f=blockIdx.y,k=blockIdx.x*blockDim.x+threadIdx.x;
    const Row &x=rows[f];
    const u32 p=64*k;
    Mark token=0;
    if(p+64<=x.n) {
        const u64 a=x.x[k],b=x.x[k+1];
        u64 m=triggers(a,b)&(slide(a,b,7)^slide(a,b,34))&~(slide(a,b,22)^slide(a,b,43));
        if(p+127>x.n) m&=(1ull<<(x.n-p-63))-1;
        while(m) {
            const u32 bit=__ffsll(m)-1;
            const u64 word=bit?slide(a,b,bit):a;
            const u32 key=u32(((word^(word>>29))*0x9e3779b97f4a7c15ull)>>(49-G4_WINDOW));
            if constexpr(!collect) atomicMin(table+key,f*frameBits+p+bit);
            else {
                const u32 q=table[key];
                if(q<f*frameBits && get(rows[q/frameBits],q%frameBits)==word) {
                    token=(Mark(bit)<<extBits)|(q+1);
                    break;
                }
            }
            m&=m-1;
        }
    }
    if constexpr(collect) out[f].loc[k]=token;
}
}
Across::Across(u32 cap):capacity(cap) {
    require(cap>0 && cap<=groupCap);
    check(cudaMallocHost(&pack,cap*sizeof(Row)));check(cudaMallocHost(&host,cap*sizeof(Outside)));
    check(cudaMalloc(&samples,cap*sizeof(Row)));check(cudaMalloc(&marks,cap*sizeof(Outside)));
    check(cudaMalloc(&index,buckets*sizeof(u32)));
}
Across::~Across() {cudaFreeHost(host);cudaFreeHost(pack);cudaFree(samples);cudaFree(marks);cudaFree(index);}
const Outside *Across::run(std::span<const Tape> x) {
    const u32 n=u32(x.size());
    require(n && n<=capacity);
    auto rows=static_cast<Row*>(pack);
    for(u32 i=0;i<n;++i) {
        rows[i].n=x[i].n;
        std::memcpy(rows[i].x,x[i].w.data(),(wordCount(x[i].n)+1)*8);
    }
    check(cudaMemcpy(samples,pack,n*sizeof(Row),cudaMemcpyHostToDevice));
    check(cudaMemset(index,0xff,buckets*4));
    const dim3 grid(words/128,n);
    search<false><<<grid,128>>>(static_cast<Row*>(samples),static_cast<u32*>(index),static_cast<Outside*>(marks));
    search<true><<<grid,128>>>(static_cast<Row*>(samples),static_cast<u32*>(index),static_cast<Outside*>(marks));
    check(cudaGetLastError());
    check(cudaMemcpy(host,marks,n*sizeof(Outside),cudaMemcpyDeviceToHost));
    return static_cast<Outside*>(host);
}
} // namespace g4
