// Offline counterfactual. Unmodified R56 packet vs. compacting verified
// arbitrary byte runs from the same frame, then coding the residue with Duo.
#define wmain bench_entry
#include "bench.cpp"
#undef wmain
static Links discover(View x,std::vector<U>& table,U gap){
    std::fill(table.begin(),table.end(),0u);
    Links found;auto p=x.data();U n=U(x.size()),end=0;
    if(n<262144)return found;
    for(U i=0;i+16<=n;++i){
        auto bits=key(p+i);
        auto h=bits*0x9e3779b185ebca87ULL;
        if((h>>60) || bits==key(p+i+1))continue;
        auto& cell=table[(h>>40)&0xfffff];
        U prev=cell;cell=i+1;
        if(!prev || i<end)continue;
        U j=prev-1,d=i-j;
        if(d<gap || key(p+j)!=bits || key(p+j+8)!=key(p+i+8))continue;
        U a=i,b=i+16;
        auto lo=std::max(d,end);
        while(a-lo>=8 && key(p+a-8)==key(p+a-d-8))a-=8;
        while(a>lo && p[a-1]==p[a-d-1])--a;
        while(b+8<=n && key(p+b)==key(p+b-d))b+=8;
        while(b<n && p[b]==p[b-d])++b;
        end=b;
        if(b-a>=1024)found.offer<16>({0,a-d,a,b-a},n);
    }
    return found;
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==3);
    Api api(argv[1]);
    Bytes source=input(argv[2]),wire(header+room),restored(frame),tmp(frame),payload(room);
    std::vector<U> tab(1<<20);
    Engine<DuoBase> w(api);
    puts("id,n,weight,structured,base,tag,gap,count,removed,largest,distance,moved,body,method,estimated");
    for(size_t pos=0;pos<source.size();pos+=frame){
        auto x=View(source).subspan(pos,std::min(frame,source.size()-pos));
        auto y=Out(restored).first(x.size());
        auto plan=probe(x);size_t skip=0;
        auto baseline=w.encode(x,wire,plan,true,&skip);
        auto packet=View(wire).subspan(skip,baseline);
        w.decode(packet,y);
        need(!std::memcmp(x.data(),y.data(),x.size()));
        for(U gap:{4096u,131072u}){
            Links f=discover(x,tab,gap);
            if(!f.count)continue;
            Gaps gaps(f,U(x.size()));
            auto largest=*std::max_element(f.spans.begin(),f.spans.begin()+f.count,
                [](auto a,auto b){return a.length<b.length;});
            size_t n=x.size()-f.length;
            for(U k=0;k<gaps.count;++k){
                auto [from,to,len]=gaps.r[k];
                if(len)std::memcpy(tmp.data()+to,x.data()+from,len);
            }
            auto z=w.base.pack(View(tmp).first(n),payload);
            auto left=y.subspan(gaps.offset,n);
            w.base.unpack(View(payload).first(z),left);
            need(!std::memcmp(tmp.data(),left.data(),n));
            gaps.shift(y.data(),true);
            for(U k=0;k<f.count;++k){
                auto a=f.spans[k];
                slide(y,a.dst,a.dst-a.src,a.length);
            }
            need(!std::memcmp(y.data(),x.data(),x.size()));
            printf("%zu,%zu,%zu,%d,%zu,%d,%u,%u,%u,%u,%u,%zu,%zu,%d,%zu\n",
                pos/frame,x.size(),weight(x)/x.size(),int(Scout::structured(x)),baseline,packet[11],
                gap,f.count,f.length,largest.length,largest.dst-largest.src,n-gaps.r[gaps.pivot].len,
                z,payload[9],header+12+12*f.count+std::min(n,z));
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
