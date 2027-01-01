#define wmain bench_main
#include "bench.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv){
  auto x=input(argv[1]);std::vector<U> tab(1<<17);
  puts("frame,total,weight,repeated,distant,unaligned,largest,range4k,range16k,range64k");
  for(size_t off=0;off<x.size();off+=frame){
    auto p=x.data()+off;size_t n=std::min(frame,x.size()-off);
    std::fill(tab.begin(),tab.end(),0);
    unsigned repeat=0,distant=0,mis=0,big=0,s4=0,s16=0,s64=0,last=0;
    for(U i=0;i+16<=n;++i){
      auto h=key(p+i)*0x9e3779b185ebca87ULL;
      if(h>>60 || key(p+i)==key(p+i+1))continue;
      auto& slot=tab[(h>>43)&131071];auto j=slot;slot=i+1;
      if(!j)continue;
      --j;
      if(std::memcmp(p+i,p+j,16))continue;
      U a=i,b=i+16;
      while(a>last && a>i-j && p[a-1]==p[a-1-(i-j)])--a;
      while(b<n && p[b]==p[b-(i-j)])++b;
      if(b-a<1024)continue;
      U length=b-a;
      last=b;repeat+=length;big=std::max(big,length);
      if(i-j>=131072)distant+=length;
      if((i-j)%64)mis+=length;
      if(length>=4096)s4+=length;
      if(length>=16384)s16+=length;
      if(length>=65536)s64+=length;
      i=b-1;
    }
    printf("%zu,%zu,%u,%u,%u,%u,%u,%u,%u,%u\n",off/frame,n,weight({p,n})/U(n),repeat,distant,mis,big,s4,s16,s64);
  }
  return 0;
}
