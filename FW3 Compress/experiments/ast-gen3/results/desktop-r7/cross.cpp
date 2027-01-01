#define wmain bench_main
#include "bench.cpp"
#undef wmain
int wmain(int argc,wchar_t** argv){
  auto x=input(argv[1]);std::vector<U> tab(1<<22);
  puts("frame,weight,repeat,large,peak,pair,offset,from,distance,diverse,head,tail");
  for(size_t g=0;g<x.size();g+=20*frame){
    std::fill(tab.begin(),tab.end(),0);
    auto p=x.data()+g;
    for(U off=0;off<std::min(x.size()-g,20*frame);off+=frame){
      U n=std::min(frame,x.size()-g-off),last=off;
      U repeat=0,large=0,peak=0,src=0,dst=0,ch=0,head=0,tail=0;
      for(U i=off;i+16<=off+n;++i){
        auto h=key(p+i)*0x9e3779b185ebca87ULL;
        if(h>>58 || key(p+i)==key(p+i+1))continue;
        auto& slot=tab[(h>>36)&((1<<22)-1)];
        if(!slot || slot>off || i<last)continue;
        auto j=slot-1;
        if(std::memcmp(p+i,p+j,16))continue;
        U a=i,b=i+16;
        while(a>last && a>i-j && p[a-1]==p[a-1-(i-j)])--a;
        while(b<off+n && b-(i-j)<off && p[b]==p[b-(i-j)])++b;
        if(b-a<2048)continue;
        U length=b-a;
        last=b;repeat+=length;
        if(length>peak){peak=length;dst=a;src=a-(i-j);}
        if(length>=32768)large+=length;
        if(a==off)head=length;
        if(b==off+n)tail=length;
        if(weight({p+a,length})<5*length)ch+=length;
        i=b-1;
      }
      for(U i=off;i+16<=off+n;++i){
        auto h=key(p+i)*0x9e3779b185ebca87ULL;
        if(h>>58 || key(p+i)==key(p+i+1))continue;
        tab[(h>>36)&((1<<22)-1)]=i+1;
      }
      printf("%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",(g+off)/frame,weight({p+off,n})/n,repeat,large,peak,U((g+src)/frame),dst%U(frame),src%U(frame),dst-src,ch,head,tail);
    }
  }
  return 0;
}
