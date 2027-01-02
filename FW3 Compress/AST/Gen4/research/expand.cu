// Format-blind bit insertion search. One CTA per width and 64 KiB tile.
#include <cuda_runtime.h>
#include <cstdint>
#include <cstdio>
#include <cmath>
using U=uint32_t;
using B=uint8_t;
constexpr U tile=65536, cap=64*1024*1024, widths=62;
struct Score {float bias,lag,evidence; U start;};
__device__ U word(const B* p,U i){
    U k=(i>>5)*4, shift=i&31;
    const U* q=reinterpret_cast<const U*>(p+k);
    return __funnelshift_r(q[0],q[1],shift);
}
__device__ float redundancy(U n){
    if(n==0 || n==512)return 1;
    float x=n/512.f;
    return 1+x*log2f(x)+(1-x)*log2f(1-x);
}
__global__ void search(const B* data,U n,Score* out){
    U off=blockIdx.x*tile, bits=min(tile,n-off)*8;
    U w=blockIdx.y+3, k=threadIdx.x, lane=k&31, warp=k>>5;
    Score* dst=out+blockIdx.x*widths+w-3;
    if(bits<520*w){if(!k)*dst={};return;}
    const B* p=data+off;
    __shared__ unsigned short hist[2][8][64];
    // Sixteen runs of 32 words. Keep each run on the same bit grid.
    U a[2],b[2],c[2],d[2];
    #pragma unroll
    for(int i=0;i<2;i++){
        U at=(((bits/w-33)*(warp+i*8)/15)+lane)*w;
        a[i]=word(p,at); b[i]=word(p,at+w)^a[i];
        if(w>32){c[i]=word(p,at+32); d[i]=word(p,at+w+32)^c[i];}
    }
    for(U i=0;i<w;i++){
        U j=i&31;
        U x=__popc(__ballot_sync(~0u,((i<32?a[0]:c[0])>>j)&1))+
            __popc(__ballot_sync(~0u,((i<32?a[1]:c[1])>>j)&1));
        U y=__popc(__ballot_sync(~0u,((i<32?b[0]:d[0])>>j)&1))+
            __popc(__ballot_sync(~0u,((i<32?b[1]:d[1])>>j)&1));
        if(lane==j){hist[0][warp][i]=x;hist[1][warp][i]=y;}
    }
    __syncthreads();
    __shared__ float u[64],v[64];
    if(k<w){
        U x=0,y=0;
        for(int i=0;i<8;i++){x+=hist[0][i][k];y+=hist[1][i][k];}
        u[k]=redundancy(x);v[k]=redundancy(y);
    }
    __syncthreads();
    if(!k){
        float x=0,y=0,edge=-1;U start=0;
        for(U i=0;i<w;i++){
            x+=u[i];y+=v[i];
            U prev=i?i-1:w-1;
            float diff=u[prev]+v[prev]-u[i]-v[i];
            if(diff>edge){edge=diff;start=i;}
        }
        // Score is a ranking statistic, never a claim of saved bytes.
        *dst={x/w,y/w,(x+.5f*y)/w,start};
    }
}
// Find long non-byte periods from exact 64-bit anchors. A single warp
// does not own an anchor. All subtiles vote for the nearest forward copy.
__global__ void periods(const B* data,U n,U* matches){
    U off=blockIdx.x*tile, k=threadIdx.x, len=min(tile,n-off);
    __shared__ U pos[1024];
    for(U i=k;i<1024;i+=256)pos[i]=~0u;
    __syncthreads();
    U at=256*k+19;
    const B* x=data+off;
    if(at+8<=len){
        U v=word(x,at*8);
        if(v && v!=~0u && v!=word(x,at*8+32))atomicMin(pos+((v*0x9e3779b9u)>>22),at);
    }
    __syncthreads();
    U last=blockIdx.y*4096+4096;
    for(U j=blockIdx.y*4096+k;j<last && j+9<=len;j+=256){
        U lo=word(x,8*j), hi=word(x,8*j+32);
        for(U a=1;a<8;a++){
            U v=__funnelshift_r(lo,hi,a);
            U i=pos[(v*0x9e3779b9u)>>22];
            if(i>=j || j-i<8 || word(x,8*i)!=v)continue;
            U d=8*(j-i)+a;
            if(d<=64 || word(x,8*i+32)!=word(x,8*j+32+a))continue;
            atomicMin(matches+blockIdx.x*256+(i>>8),d);
        }
    }
}

static U* matches;
static B *gpu;
static Score *scores;
static cudaEvent_t a,b,c;
#define OK(expr) do{cudaError_t err=(expr);if(err!=cudaSuccess){fprintf(stderr,"%s\n",cudaGetErrorString(err));return -1;}}while(0)
extern "C" __declspec(dllexport) int init4(){
    cudaDeviceProp prop{};OK(cudaGetDeviceProperties(&prop,0));
    printf("GPU %s SM%d.%d\n",prop.name,prop.major,prop.minor);fflush(stdout);
    OK(cudaMalloc(&matches,cap/tile*256*sizeof(U)));OK(cudaMalloc(&gpu,cap+16));OK(cudaMalloc(&scores,cap/tile*widths*sizeof(Score)));
    OK(cudaEventCreate(&a));OK(cudaEventCreate(&b));OK(cudaEventCreate(&c));return 0;
}
extern "C" __declspec(dllexport) int run4(const B* x,U n,Score* out,float* ms,U* nearest){
    if(!gpu||!n||n>cap)return -1;
    U m=(n+tile-1)/tile;
    OK(cudaEventRecord(a));OK(cudaMemcpy(gpu,x,n,cudaMemcpyHostToDevice));
    OK(cudaMemset(gpu+n,0,16));OK(cudaEventRecord(b));
    search<<<dim3(m,widths),256>>>(gpu,n,scores);OK(cudaGetLastError());
    OK(cudaMemset(matches,255,m*256*sizeof(U)));
    periods<<<dim3(m,16),256>>>(gpu,n,matches);OK(cudaGetLastError());OK(cudaEventRecord(c));
    OK(cudaMemcpy(nearest,matches,m*256*sizeof(U),cudaMemcpyDeviceToHost));
    OK(cudaMemcpy(out,scores,m*widths*sizeof(Score),cudaMemcpyDeviceToHost));
    OK(cudaEventElapsedTime(ms,a,b));OK(cudaEventElapsedTime(ms+1,b,c));return 0;
}
#include "bits.hpp"
