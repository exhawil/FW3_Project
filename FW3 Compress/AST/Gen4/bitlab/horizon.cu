#include "horizon.hpp"
#include "gpu_buffer.cuh"
namespace g4 {
namespace {
constexpr u32 stride=64,cell=128,columns=512;
constexpr u32 chunks=frameBits/stride, signs=frameBits/cell, phase=cell/stride;
constexpr u32 packSize=signs/32+1;
static_assert(chunks==words && cell==128);
struct Code {u32 sequence[phase][packSize];};
void ensure(cudaError_t e) {
    if(e!=cudaSuccess) throw std::runtime_error(std::string("horizon ")+cudaGetErrorString(e));
}
// Coarse comparisons are deliberately independent of a shared contiguous
// string. A bit inserted near one end affects only a few local margins.
__global__ void convert(const u64 *src,Code *result) {
    const u32 f=blockIdx.y,k=blockIdx.x*blockDim.x+threadIdx.x;
    const auto x=src+f*words;
    for(u32 i=0;i<phase;++i) {
        const u32 p=phase*k+i;
        const u32 ones=__popcll(x[p])+__popcll(p+1<words?x[p+1]:0ull);
#if defined(G4_CENTER)
        const auto code=__ballot_sync(0xffffffff,32*ones>=__reduce_add_sync(0xffffffff,ones));
#else
        const auto code=__ballot_sync(0xffffffff,ones>=64);
#endif
        if(!(k&31)) result[f].sequence[i][k>>5]=code;
        if(k==0) result[f].sequence[i][signs/32]=0;
    }
}
__device__ u64 maxWarp(u64 key) {
    for(u32 d=16;d;d>>=1) key=max(key,__shfl_down_sync(0xffffffff,key,d));
    return key;
}
constexpr u32 fan=64;
struct Ask {u32 signal[columns/32];};
__global__ void samples(const u64 *x,Ask *queries) {
    const u32 k=blockIdx.x,f=blockIdx.y,t=threadIdx.x;
    const int step=512+slope(k);
    const auto a=x+f*words;
    const u32 center=originProbe(k);
    const u32 p=center+((int(t)-int(columns/2))*step)/4;
    const u32 stop=center+((int(t)+1-int(columns/2))*step)/4;
    int count=0;
    for(u32 q=p;q<stop;) {
        const u32 len=min(stop-q,64-(q&63));
        count+=__popcll((a[q>>6]>>(q&63))&(~0ull>>(64-len)));
        q+=len;
    }
#if defined(G4_CENTER)
    const u32 total=__reduce_add_sync(0xffffffff,count);
    const u32 marks=__ballot_sync(0xffffffff,u32(count)*u32(8*step)>=total*(stop-p));
#else
    const u32 marks=__ballot_sync(0xffffffff,2*count>=int(stop-p));
#endif
    if(!(t&31)) queries[f*probes+k].signal[t>>5]=marks;
}
#if defined(G4_BIN)
constexpr u32 depth=G4_BIN,keys=1u<<depth,keyMask=keys-1;
static_assert(depth>=12 && depth<=24);
#ifndef G4_SKIP
#define G4_SKIP 16
#endif
constexpr u32 hop=G4_SKIP,landmarks=1+(columns-depth)/hop;
#if defined(G4_RADIUS2)
constexpr u32 neighbors=depth+1+depth*(depth-1)/2;
#else
constexpr u32 neighbors=depth+1;
#endif
struct Bin {u32 head,count;};
// Quotient out the exact bit position. Index a short sequence of local
// majority decisions every 64 bits, not the original words themselves.
__global__ void listMarks(const Code *code,Bin *map,u32 *link) {
    const auto f=blockIdx.y,q=blockIdx.x*blockDim.x+threadIdx.x;
    if(q>chunks-depth*phase) return;
    const auto row=code[f].sequence[q%phase]+q/phase/32;
    const u32 key=__funnelshift_r(row[0],row[1],(q/phase)&31)&keyMask;
    const u32 index=f*chunks+q;
    auto &bucket=map[key];
    atomicAdd(&bucket.count,1);
    link[index]=atomicExch(&bucket.head,index+1);
}
__device__ u32 perturb(u32 j) {
    if(!j) return 0;
    if(j<=depth) return 1u<<(j-1);
    j-=depth+1;
    u32 bit=1;
    while(j>=bit) {j-=bit;++bit;}
    return (1u<<bit)|(1u<<j);
}
__global__ void lookup(const Code *code,const Ask *queries,const Bin *map,
                       const u32 *link,Horizon *result,u32 maxChain,
                       u32 history,u32 base,const u8 *eligible) {
    const auto k=blockIdx.x,f=blockIdx.y+history,t=threadIdx.x;
    if(!f || (eligible && !eligible[f])) return;
    const auto a=queries[f*probes+k].signal;
    u64 best=0;
    for(u32 j=t;j<landmarks*neighbors;j+=blockDim.x) {
        const u32 at=(j/neighbors)*hop;
        const auto x=a[at/32],y=at/32+1<columns/32?a[at/32+1]:0;
        const u32 key=(__funnelshift_r(x,y,at&31)&keyMask)^perturb(j%neighbors);
        const auto head=map[key];
        // Saturated lists are rejected in full, independent of insertion order.
        if(head.count>maxChain) continue;
        for(u32 l=head.head;l;l=link[l-1]) {
            const u32 ref=(l-1)/chunks;
            if(ref>=f) continue;
            const u32 q=(l-1)%chunks-at*phase;
            if(q>chunks-columns*phase) continue;
            const auto row=code[ref].sequence[q%phase]+q/phase/32;
            const u32 r=(q/phase)&31;
            u32 d=0;
#pragma unroll
            for(u32 p=0;p<columns/32;++p)
                d+=__popc(a[p]^__funnelshift_r(row[p],row[p+1],r));
            const u32 pos=ref*chunks+q;
            best=max(best,(u64(columns-d)<<32)|~pos);
        }
    }
    __shared__ u64 tmp[8];
    best=maxWarp(best);
    if(!(t&31)) tmp[t>>5]=best;
    __syncthreads();
    if(t<32) {
        best=maxWarp(t<8?tmp[t]:0ull);
        if(t==0 && best) {
            const auto q=~u32(best);
            result[f].hit[k]={base+q/chunks,(q%chunks)*stride+columns*cell/2,u32(best>>32)};
        }
    }
}
#endif
__global__ void find(const Code *code,const Ask *queries,u64 *sums,u32 length) {
    const u32 f=blockIdx.y,k=blockIdx.z,t=threadIdx.x;
    const auto a=queries[f*probes+k].signal;
    u64 best=0;
    for(u32 i=blockIdx.x;i<min(f,length);i+=fan) {
        const auto &b=code[f-1-i];
        for(u32 q=t;q<=chunks-columns*phase;q+=blockDim.x) {
            const auto row=b.sequence[q%phase]+q/phase/32;
            const u32 r=(q/phase)&31;
            u32 d=0;
#pragma unroll
            for(u32 j=0;j<columns/32;++j)
                d+=__popc(a[j]^__funnelshift_r(row[j],row[j+1],r));
            const auto pos=(f-1-i)*chunks+q;
            best=max(best,(u64(columns-d)<<32)|~pos);
        }
    }
    __shared__ u64 local[8];
    best=maxWarp(best);
    if(!(t&31)) local[t>>5]=best;
    __syncthreads();
    if(t<32) {
        best=maxWarp(t<8?local[t]:0ull);
        if(!t) sums[(f*probes+k)*fan+blockIdx.x]=best;
    }
}
__global__ void choose(const u64 *sums,Horizon *res) {
    const u32 f=blockIdx.x,k=blockIdx.y,t=threadIdx.x;
    const auto p=sums+(f*probes+k)*fan;
    const u64 best=maxWarp(max(p[t],p[t+32]));
    if(t==0 && best) {
        const auto q=~u32(best);
        res[f].hit[k]={q/chunks,(q%chunks)*stride+columns*cell/2,u32(best>>32)};
    }
}
// Refine each rough affine match directly against the device input. Scores
// for nearby displacements are combined to tolerate changing edit signs.
__global__ void narrow(const u64 *x,const Alignment *a,SideMap *out) {
    const u32 j=blockIdx.y,p=blockIdx.x*1024,t=threadIdx.x;
    const auto h=a[j];
    const int center=int(h.q)+(int(p)-int(h.p))*512/(512+h.step);
    if(center < -512 || center>int(frameBits)+512) return;
    const auto left=x+h.ref*words+h.shift,right=x+h.current*words;
    const u32 back=p?512:0;
    const int base=center-512;
    __shared__ int corr[1024];
    __shared__ u64 score[8];
    for(u32 k=t;k<1024;k+=blockDim.x) {
        const int q=base+int(k);
        int sum=0;
        if(q>=int(back) && q+1024<=int(frameBits)) {
            const u32 source=u32(q)-back,s=source&63;
            const auto start=left+(source>>6);
            int d=0;
#pragma unroll
            for(u32 i=0;i<16;++i) {
                const u64 word=s?(start[i]>>s)|(start[i+1]<<(64-s)):start[i];
                d+=__popcll(word^right[(p-back)/64+i]);
            }
            sum=1024-2*d;
        }
        corr[k]=sum;
    }
    __syncthreads();
    u64 best=0;
    for(u32 k=t+7;k<1024-7;k+=blockDim.x) {
        const int q=base+int(k);
        if(q<int(back) || q+1024>int(frameBits)) continue;
        int value=8*corr[k];
        for(int r=1;r<=7;++r) value+=(8-r)*(corr[k+r]+corr[k-r]);
        if(value>0) best=max(best,(u64(value)<<32)|~u32(q));
    }
    best=maxWarp(best);
    if(!(t&31)) score[t>>5]=best;
    __syncthreads();
    if(t<32) {
        best=maxWarp(t<8?score[t]:0ull);
        if(!t && best) out[j].tile[blockIdx.x]={~u32(best),u32(best>>32)};
    }
}
#if defined(G4_DPATH)
// A warp represents 32 alternative dictionary cursors. Keep a backpointer
// per state and per 16-bit interval. Independent 1024-bit strips allow
// concurrent traceback without any atomics in the recurrence.
__global__ void trellis(const u64 *input,const Alignment *a,SideMap *maps) {
    constexpr u32 mask=0xffffffff,penalty=G4_TRELLIS,nearby=(penalty+1)/2;
    const u32 z=blockIdx.y,t=threadIdx.x,lane=t&31,warp=t>>5;
    const u32 tile=blockIdx.x*4+warp;
    const auto h=maps[z].tile[tile];
    if(!h.score) return;
    const u32 p=tile*1024;
    const u32 base=min(frameBits-1024-15,max(16u,h.q))-16;
    const auto pair=a[z];
    const auto x=reinterpret_cast<const u16*>(input+pair.current*words);
    const auto y=reinterpret_cast<const u32*>(input+pair.ref*words+pair.shift);
    __shared__ u8 prev[4][64][32];
    u32 best=0,cost=0;
#pragma unroll 4
    for(u32 j=0;j<64;++j) {
        const u32 pos=base+j*16+lane;
        const u32 w=pos>>5;
        const u32 bits=__funnelshift_r(y[w],y[w+1],pos&31);
        const u32 d=__popc((bits^x[p/16+j])&65535u);
        const u32 upper=__shfl_up_sync(mask,cost,1)+nearby;
        const u32 lower=__shfl_down_sync(mask,cost,1)+nearby;
        u32 value=(best>>5)+penalty,old=best&31;
        if(cost<value) {value=cost;old=lane;}
        if(lane && upper<value) {value=upper;old=lane-1;}
        if(lane<31 && lower<value) {value=lower;old=lane+1;}
        prev[warp][j][lane]=u8(old);
        cost=value+d;
        const u32 entry=(cost<<5)|lane;
#if defined(G4_MONOTONE)
        // The 16-bit step can reuse up to 16 old bits or skip ahead.
        // Only transitions that start before the preceding start are cut.
        u32 prefix=entry;
#pragma unroll
        for(u32 k=1;k<=16;k*=2) {
            const auto left=__shfl_up_sync(mask,prefix,k);
            if(lane>=k) prefix=min(prefix,left);
        }
        best=__shfl_sync(mask,prefix,j==63?31u:min(31u,lane+16));
#else
        best=__reduce_min_sync(mask,entry);
#endif
    }
    __syncwarp();
    if(!lane) {
        u32 state=best&31;
        for(u32 j=64;j>0;--j) {
            maps[z].lane[tile][j-1]=u8(state);
            state=prev[warp][j-1][state];
        }
    }
}
#endif
}
void refine(const Across &data,std::span<const Alignment> a,std::span<SideMap> results) {
    if(a.empty()) return;
    const u32 n=u32(a.size());
    require(a.size()==results.size() && n<=data.frames);
    for(auto &s:a) require(s.ref<s.current && s.current<data.frames &&
        (s.current+1<data.frames || data.last==frameBits) && s.q<frameBits && s.p<frameBits &&
        s.step>=-128 && s.step<=128 && s.shift<words && (!s.shift || s.ref+1<s.current));
    Device<Alignment> input(n);Device<SideMap> out(n);
    ensure(cudaMemcpy(input.get(),a.data(),a.size_bytes(),cudaMemcpyHostToDevice));
    ensure(cudaMemset(out.get(),0,results.size_bytes()));
    narrow<<<dim3(frameBits/1024,n),256>>>(static_cast<const u64*>(data.samples),input.get(),out.get());
    ensure(cudaGetLastError());
#if defined(G4_DPATH)
    trellis<<<dim3(frameBits/4096,n),128>>>(static_cast<const u64*>(data.samples),input.get(),out.get());
    ensure(cudaGetLastError());
#endif
    ensure(cudaMemcpy(results.data(),out.get(),results.size_bytes(),cudaMemcpyDeviceToHost));
}
void horizons(const Across &data,std::span<Horizon> ranks,std::span<const u8> eligible) {
    require(data.samples && ranks.size()==data.frames);
    require(eligible.empty() || eligible.size()==data.frames);
    const u32 n=data.frames-(data.last<frameBits);
    if(!n) return;
    Device<Code> code(n);
    Device<Horizon> out(n);
    ensure(cudaMemset(out.get(),0,n*sizeof(Horizon)));
    convert<<<dim3(signs/128,n),128>>>(static_cast<const u64*>(data.samples),code.get());
    ensure(cudaGetLastError());
    Device<Ask> queries(size_t(n)*probes);
    samples<<<dim3(probes,n),columns>>>(static_cast<const u64*>(data.samples),queries.get());
    ensure(cudaGetLastError());
#if defined(G4_BIN)
    Device<u8> active(n);
    if(!eligible.empty()) ensure(cudaMemcpy(active.get(),eligible.data(),n,cudaMemcpyHostToDevice));
#if defined(G4_SLICES)
    constexpr u32 limit=G4_SLICES;
    static_assert(limit>128 && limit<=groupCap);
#else
    constexpr u32 limit=groupCap;
#endif
    Device<Bin> map(keys);Device<u32> link(std::min(n,limit)*chunks);
    for(u32 start=0;start<n;) {
        const auto history=std::min(start,128u);
        const auto base=start-history;
        const auto held=std::min(n-base,limit);
        const auto end=base+held;
        if(eligible.empty() || std::any_of(eligible.begin()+start,eligible.begin()+end,[](u8 b){return b!=0;})) {
            ensure(cudaMemset(map.get(),0,keys*sizeof(Bin)));
            listMarks<<<dim3(chunks/128,held),128>>>(code.get()+base,map.get(),link.get());
            ensure(cudaGetLastError());
            lookup<<<dim3(probes,held-history),256>>>(code.get()+base,queries.get()+size_t(base)*probes,
                map.get(),link.get(),out.get()+base,32+4*(held*chunks/keys),history,base,eligible.empty()?nullptr:active.get()+base);
            ensure(cudaGetLastError());
        }
        start=end;
    }
#else
    Device<u64> tmp(size_t(n)*probes*fan);
    find<<<dim3(fan,n,probes),256>>>(code.get(),queries.get(),tmp.get(),128);
    ensure(cudaGetLastError());
    choose<<<dim3(n,probes),32>>>(tmp.get(),out.get());
#endif
    ensure(cudaGetLastError());
    ensure(cudaMemcpy(ranks.data(),out.get(),n*sizeof(Horizon),cudaMemcpyDeviceToHost));
#if defined(G4_PROPAGATE)
    spread(ranks.first(n));
#endif
}
}
