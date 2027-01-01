#include "stream.hpp"
#include "duo_win.hpp"
#include <random>
#include <cstdio>
using namespace ast3;
using Bytes=std::vector<B>;
static void linkedChecks(Api& api){
    constexpr size_t n=2u<<20,cut=900013;
    Bytes src(n*3),wire((header+room)*3),out(n*3);
    std::mt19937 rng(5753);
    for(size_t i=0;i<src.size();i+=4)put(src.data()+i,U(rng()&0x00ffffff));
    std::memcpy(src.data()+n+127,src.data()+269,cut);
    std::memcpy(src.data()+3*n-cut,src.data()+n+127,cut);
    Job jobs[3]{};
    for(size_t i=0;i<3;++i){
        jobs[i].raw=View(src).subspan(i*n,n);
        jobs[i].packet=Out(wire).subspan(i*(header+room),header+room);
        jobs[i].restored=Out(out).subspan(i*n,n);
    }
    unsigned rejected=0;
    uint64_t first=0;
    for(unsigned width:{1,2,7,20}){
        Pool<DuoBase> pool(width,api);
        pool.run(jobs,Dense,true);
        need(jobs[1].wire()[11]==Linked && jobs[2].wire()[11]==Linked);
        uint64_t digest=0;
        for(auto& j:jobs)digest=hash(j.wire(),digest);
        if(width==1)first=digest;
        need(first==digest);
        pool.run(jobs,Islands,false);need(src==out);
        Bytes owned=src;
        for(size_t i=0;i<3;++i){
            auto& job=jobs[i];
            job.disposable=Out(owned).subspan(i*n,n);
            job.raw=job.disposable;
        }
        pool.run(jobs,Dense,true);
        need(owned!=src);
        uint64_t inplace=0;
        for(size_t i=0;i<3;++i){
            inplace=hash(jobs[i].wire(),inplace);
            jobs[i].raw=View(src).subspan(i*n,n);jobs[i].disposable={};
        }
        need(inplace==first);
        std::fill(out.begin(),out.end(),0x11);
        pool.run(jobs,Islands,false);need(src==out);
        auto packet=jobs[1].wire();
        auto end=packet.last(24);
        auto reject=[&](U pos,U value){
            auto old=load(end.data()+pos);
            put(end.data()+pos,value);
            seal(packet,Linked,n,packet.size()-header);
            bool failed=false;
            try{pool.run(jobs,Islands,false);}catch(const std::runtime_error&){failed=true;}
            need(failed);++rejected;
            put(end.data()+pos,old);
            seal(packet,Linked,n,packet.size()-header);
        };
        reject(0,load(end.data())^1);
        reject(8,0);reject(8,2);reject(8,cohort);
        reject(12,UINT32_MAX);reject(12,load(end.data()+12)+1);
        reject(16,UINT32_MAX);reject(16,load(end.data()+16)+1);
        reject(20,0);reject(20,UINT32_MAX);
        std::fill(out.begin(),out.end(),0xcc);
        pool.run(jobs,Islands,false);need(src==out);
    }
    printf("linked round trips widths 1 2 7 20 verified, rejected %u, recovered\n",rejected);
}
static void bundleChecks(Api& api){
    constexpr U n=512u<<10;
    std::mt19937 rng(358399);
    Bytes src(n*4),out(n*4),wire((header+room)*4),copy(n),aux(header+room);
    for(auto& c:src)c=B(rng());
    // Exercise empty, unaligned, adjacent and overlapping move ranges.
    for(U t=0;t<512;++t){
        Links links;
        U count=2+t%3;
        for(U i=0;i<count;++i){
            U len=32768+rng()%32768;
            U start=i*(n/count)+(t%7==0?0:rng()%(n/count-len));
            if(i+1==count && t%4==0)start=n-len;
            if(i==1 && t%9==0)start=links.spans[0].dst+links.spans[0].length;
            if(i==2 && start<links.spans[1].dst+links.spans[1].length)
                start=links.spans[1].dst+links.spans[1].length;
            links.offer({1,0,start,len},n);
        }
        need(links.count==count);
        links.validate(n);
        Gaps g(links,n);
        std::memcpy(copy.data(),src.data(),n);
        g.shift(copy.data(),false);
        for(U i=0;i<g.count;++i){
            auto [from,to,len]=g.r[i];
            need(!std::memcmp(src.data()+from,copy.data()+g.offset+to,len));
        }
        g.shift(copy.data(),true);
        for(U i=0;i<count;++i){
            auto b=links.spans[i];std::memcpy(copy.data()+b.dst,src.data()+b.dst,b.length);
        }
        need(!std::memcmp(copy.data(),src.data(),n));
    }
    Engine<DuoBase> coder(api);
    Job jobs[4]{};
    for(U i=0;i<4;++i){
        auto& j=jobs[i];
        j.raw=View(src).subspan(n*i,n);
        j.packet=Out(wire).subspan((header+room)*i,header+room);
        j.restored=Out(out).subspan(n*i,n);
        if(i<2){
            j.length=coder.encode(j.raw,j.packet,probe(j.raw),true,&j.skip);
            continue;
        }
        Links links;
        for(U k=0;k<4;++k){
            Borrow b{1+(k%2),110001*k,116003*k,47003};
            std::memcpy(src.data()+n*i+b.dst,src.data()+n*(i-b.back)+b.src,b.length);
            links.offer(b,n);
        }
        j.length=coder.link(j.raw,j.packet,links);
        std::memcpy(copy.data(),j.raw.data(),n);
        need(j.length==coder.link(copy,aux,links,copy) && !std::memcmp(aux.data(),j.wire().data(),j.length));
    }
    unsigned rejected=0;
    for(unsigned width:{1,2,7,20}){
        Pool<DuoBase> pool(width,api);
        auto packet=jobs[2].wire();
        auto end=packet.last(76);
        auto reject=[&](U offset,U value){
            auto old=load(end.data()+offset);
            put(end.data()+offset,value);seal(packet,Bundle,n,packet.size()-header);
            bool failed=false;
            try{pool.run(jobs,Islands,false);}catch(const std::runtime_error&){failed=true;}
            need(failed);++rejected;
            put(end.data()+offset,old);seal(packet,Bundle,n,packet.size()-header);
        };
        reject(0,load(end.data())^1);
        reject(8,0);reject(8,3);reject(12,n);reject(12,1);reject(16,1);
        reject(20,UINT32_MAX);reject(28,UINT32_MAX);reject(32,47002);
        reject(36,0);reject(48,UINT32_MAX);reject(72,0);reject(72,1);reject(72,5);
        for(U i=0;i<24;++i){
            std::fill(out.begin(),out.end(),B(i));
            pool.run(jobs,Islands,false);need(out==src);
        }
    }
    printf("512 gap layouts, 96 multi-source restores, %u rejected bundles, recovery ok\n",rejected);
}
static void extendedChecks(Api& api){
    constexpr U n=512u<<10;
    std::mt19937 rng(730001);
    Bytes raw(3*n),out(3*n),wire((header+room)*3),tmp(n),aux(header+room);
    for(auto& v:raw)v=B(rng());
    Engine<DuoBase> coder(api);
    Job jobs[3]{};
    for(U i=0;i<3;++i){
        auto& j=jobs[i];
        j.raw=View(raw).subspan(i*n,n);
        j.packet=Out(wire).subspan((header+room)*i,header+room);
        j.restored=Out(out).subspan(i*n,n);
        if(i==0){j.length=coder.encode(j.raw,j.packet,probe(j.raw),true,&j.skip);continue;}
        Links links;
        for(U k=0;k<16;++k){
            Borrow b{1u+(i==2 && k%2),k*31097,k*32768,4096+U(rng()%12000)};
            if(k==0)b.length=4096;
            std::memcpy(raw.data()+i*n+b.dst,raw.data()+(i-b.back)*n+b.src,b.length);
            links.offer<16>(b,n);
        }
        need(links.count==16);
        j.length=coder.link(j.raw,j.packet,links);
        std::memcpy(tmp.data(),j.raw.data(),n);
        need(j.length==coder.link(tmp,aux,links,tmp) && !std::memcmp(aux.data(),j.wire().data(),j.length));
    }
    auto p=jobs[1].wire();
    auto t=p.last(268);
    U rejects=0;
    for(auto width:{1,2,7,20}){
        Pool<DuoBase> pool(width,api);
        auto reject=[&](U at,U value){
            auto old=load(t.data()+at);
            put(t.data()+at,value);seal(p,Bundle,n,p.size()-header);
            bool bad=false;
            try{pool.run(jobs,Islands,false);}catch(const std::runtime_error&){bad=true;}
            need(bad);++rejects;
            put(t.data()+at,old);seal(p,Bundle,n,p.size()-header);
        };
        for(U i=0;i<16;++i){
            reject(8+16*i,2);reject(12+16*i,n-2);
            reject(16+16*i,i?0:UINT32_MAX);reject(20+16*i,4095);
        }
        reject(264,17);reject(264,UINT32_MAX);
        for(U i=0;i<12;++i){
            std::fill(out.begin(),out.end(),B(i));
            pool.run(jobs,Islands,false);need(out==raw);
        }
    }
    puts("16 references, 48 dependent restores verified");
    need(rejects==264);
    puts("264 malformed extended packets rejected and recovered");
}
struct Reader{
    View view;
    uint64_t left()const{return view.size();}
    void read(Out buf,bool=false){
        need(buf.size()<=view.size());
        std::memcpy(buf.data(),view.data(),buf.size());
        view=view.subspan(buf.size());
    }
};
struct SlowSink {
    Bytes data;
    size_t calls=0,fail=0,delay=1;
    void write(View bytes){
        ++calls;
        if(calls==delay)std::this_thread::sleep_for(std::chrono::milliseconds(32));
        if(calls==fail)throw std::logic_error("injected write failure");
        data.insert(data.end(),bytes.begin(),bytes.end());
    }
};
static void streamChecks(Api& api){
    Bytes data(groupBytes+3*frame+33);
    std::mt19937 rng(6617);
    for(size_t i=0;i<frame;++i)data[i]=B(rng());
    for(size_t i=frame;i<groupBytes;i+=frame)std::memcpy(data.data()+i,data.data(),frame);
    std::fill(data.begin()+groupBytes,data.end(),0x29);
    // The second group needs more independent slots than the first.
    data[groupBytes+frame+23]=3;
    data[groupBytes+2*frame+17]=31;
    Pool<DuoBase> team(7,api);
    auto pass=[&](int failure){
        Reader input{data};SlowSink archive;
        archive.delay=4;
        if(failure==1)archive.fail=archive.delay;
        auto stats=pack(input,archive,team);
        need(!input.left() && stats.reused==19);
        Reader compressed{archive.data};SlowSink output;
        if(failure==2)output.fail=1;
        output.data.reserve(data.size());
        unpack(compressed,output,team);
        need(!compressed.left() && output.data==data);
    };
    for(int i:{1,2}){
        bool rejected=false;
        try{pass(i);}catch(const std::logic_error& e){rejected=std::string_view(e.what())=="injected write failure";}
        need(rejected);
    }
    pass(0);
    puts("delayed output, write exceptions on both paths, aliases, partial tail and reuse verified");
}
static void phaseChecks(Api& api){
    // Force a phase error in each group. The first job collapses to a tiny
    // packet, while every full group still has enough data to relocate.
    Bytes data(2*groupBytes+7*frame+23);
    uint64_t state=31;
    for(size_t i=0;i<data.size();++i){
        state^=state<<13;state^=state>>7;state^=state<<17;
        data[i]=B(state>>21);
    }
    for(size_t off=0;off<data.size();off+=groupBytes)
        std::memset(data.data()+off,0,frame);
    Pool<DuoBase> pool(7,api);
    Reader input{data};
    SlowSink ref;ref.delay=0;ref.data.reserve(data.size());
    pack(input,ref,pool);
    struct Verify {
        View remain;
        size_t bytes=0,calls=0;
        bool alignDirect()const{return true;}
        void write(View x){
            need(x.size()<=remain.size() && !std::memcmp(x.data(),remain.data(),x.size()));
            remain=remain.subspan(x.size());
            bytes+=x.size();
        }
        void sendPacket(Out padded){
            if(++calls==1)std::this_thread::sleep_for(std::chrono::milliseconds(32));
            auto x=padded.subspan(page);
            need(uintptr_t(x.data())%page==bytes%page);
            std::memset(padded.data(),0xcc,page);
            write(x);
        }
    } dst{ref.data};
    Reader next{data};
    pack(next,dst,pool);
    need(!next.left() && dst.remain.empty() && dst.calls>=47);
    puts("multi-group relocation, padded prefix overwrite and byte-identical output verified");
}
static void regionChecks(Api& api){
    Bytes data(groupBytes);
    std::mt19937 rng(1240);
    for(size_t i=0;i<data.size();i+=4)put(data.data()+i,U(rng()));
    auto first=Out(data).first(frame);
    need(!regionalCut(first).end);
    for(size_t i=0;i<groupBytes;i+=frame){
        for(size_t j=i+6*grain;j<i+7*grain;j+=4)data[j]=0;
    }
    auto cut=regionalCut(first);
    need(cut.begin==6*grain && cut.end==7*grain);
    for(size_t i=0;i<frame;i+=grain){
        auto x=first.subspan(i,grain);
        U hits=0;
        for(size_t k=0;k<16;++k){
            auto p=x.data()+k*(grain-128)/15;
            for(size_t j=0;j<32;++j)hits+=!p[j]||p[j]==p[j+4];
        }
        need(hits==regionalSignal<16>(x));
    }
    Batch batch;
    for(auto n:{groupBytes,groupBytes-1,frame+1,grain*7+1,grain*4-1}){
        Counts stats;batch.plan<true>(Out(data).first(n),stats);
        need(batch.count<=slots && batch.count==batch.jobs.size());
        if(n==groupBytes)need(batch.count==slots);
        size_t size=0;
        for(auto& j:batch.jobs){
            need(j.raw.data()==data.data()+size && j.raw.size() && j.raw.size()<=frame);
            size+=j.raw.size();
        }
        need(size==n);
    }
    Pool<DuoBase> team(7,api);
    Reader input{data};SlowSink archive;archive.delay=0;
    auto stats=pack<true>(input,archive,team);need(stats.cuts && !input.left());
    Reader compressed{archive.data};SlowSink output;output.delay=0;
    unpack(compressed,output,team);need(!compressed.left() && output.data==data);
    puts("regional split, 48-slot saturation, partial tails, SIMD agreement and complete file verified");
}
static void alternateChecks(Api& api){
    regionChecks(api);
    phaseChecks(api);
    Bytes source(4*groupBytes);
    for(size_t i=0;i<source.size()/frame;++i)
        std::memset(source.data()+i*frame,int(i+1),frame);
    // One reference to the first lane from a spare tail, and a
    // reference to the first spare lane in the final group.
    std::memcpy(source.data()+39*frame,source.data()+20*frame,frame);
    std::memcpy(source.data()+79*frame,source.data()+78*frame,frame);
    Pool<DuoBase> team(7,api);
    Reader input{source};SlowSink archive;
    auto stats=pack(input,archive,team);
    need(!input.left() && stats.reused==2);
    struct Verify{
        View remaining;
        size_t calls=0,fail=0;
        void write(View x){
            ++calls;
            if(calls==10 || calls==20)std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if(calls==fail)throw std::logic_error("tail write");
            need(x.size()<=remaining.size() && !std::memcmp(x.data(),remaining.data(),x.size()));
            remaining=remaining.subspan(x.size());
        }
    };
    for(size_t fail:{20,0}){
        Reader src{archive.data};Verify dst{source,0,fail};
        bool caught=false;
        try{unpack(src,dst,team);}catch(const std::logic_error& e){caught=std::string_view(e.what())=="tail write";}
        need(caught==(fail!=0));
        if(!fail)need(!src.left() && dst.remaining.empty() && dst.calls==32);
    }
    puts("alternating final write spans, aliases, delayed failure and reuse verified");
}
static void landmarkChecks(){
    std::mt19937 rng(3241);
    std::array<B,65> v{};
    for(size_t i=0;i<4096;++i){
        for(auto& b:v)b=B(rng());
        auto p=v.data()+(i%33);
        if(i<32){std::fill_n(p,32,0);p[i]=0xa5;}
        if(i==32)std::fill_n(p,32,0xff);
        U k=0;
        for(U j=1;j<32;++j)if((p[j]^0xa5)<(p[k]^0xa5))k=j;
        need(Scout::landmark(p)==k);
    }
    puts("4096 scalar and SIMD sample checks ok");
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==2);Api api(argv[1]);Engine<DuoBase> codec(api);
    std::mt19937 rng(50321);
    Bytes wire(header+room),raw(frame),result(frame);
    unsigned totals[7]{},rejects=0;
    auto bad=[&](View p,Out y){
        try{codec.decode(p,y);}catch(const std::runtime_error&){++rejects;return;}
        throw std::runtime_error("accepted corrupt packet");
    };
    auto roundtrip=[&](size_t n,int expected=-1){
        View x(raw.data(),n);Out y(result.data(),n);
        size_t skip=0;
        auto z=codec.encode(x,wire,probe(x),true,&skip);
        auto encoded=Out(wire).subspan(skip,z);
        auto rec=read(encoded);
        ++totals[rec.kind];
        if(expected!=-1 && expected!=rec.kind){
            std::fprintf(stderr,"route %d != %d at %zu\n",rec.kind,expected,n);need(false);
        }
        std::fill(y.begin(),y.end(),0xcd);
        codec.decode(encoded,y);
        need(!std::memcmp(x.data(),y.data(),n));
        for(auto i:{size_t(0),size_t(4),size_t(11),size_t(15),size_t(20),z/2,z-1}){
            encoded[i]^=32;bad(encoded,y);encoded[i]^=32;
        }
        bad(encoded.first(z-1),y);
        if(n)bad(encoded,y.first(n-1));
        if(rec.kind==Pages || rec.kind==Repair || rec.kind==Cycle || rec.kind==Linear){
            auto p=encoded.subspan(header);
            // Recompute the outer checksum to exercise the actual parser.
            if(rec.kind==Pages){
                put(p.data()+15,uint16_t(65535));
            }else if(rec.kind==Repair)put(p.data()+8,U(0));
            else p.back()^=1;
            seal(wire,rec.kind,U(n),p.size());bad(encoded,y);
        }
        return z;
    };
    for(size_t i=0;i<frame;++i)raw[i]=B(1+16*(i%16));
    auto a=roundtrip(frame,Cycle);
    auto b=codec.encode(raw,wire,{},false);codec.decode(View(wire).first(b),result);need(raw==result);
    printf("balanced16 bytes %zu control %zu\n",a,b);
    for(auto d:{1u,3u,7u,31u,257u,4099u,65536u}){
        for(size_t i=0;i<frame;++i)raw[i]=i>=d?raw[i-d]:B(rng());
        roundtrip(frame-3,Cycle);
        raw[153669]^=0x55;raw[frame-19]^=0xaa;
        roundtrip(frame,Repair);
    }
    for(size_t i=0;i<frame;i+=4)put(raw.data()+i,U(0xffffffffu-31917u*U(i/4)));
    roundtrip(frame,Linear);
    raw[13327]^=1;roundtrip(frame);
    for(auto text:{false,true}){
        for(size_t i=0;i<frame;++i)
            raw[i]=(i/page)%2?raw[i-page]:B(rng()%(text?26:256));
        roundtrip(frame-21,Pages);
        for(size_t i=page;i<frame;++i)raw[i]=raw[i%page];
        raw[15]^=1;roundtrip(frame);
    }
    for(auto& v:raw)v=B(rng());
    for(size_t offset=0;offset<64;++offset){
        for(size_t tail:{0u,1u,31u,63u,1009u,1023u}){
            auto n=131072+tail;
            auto x=View(raw).subspan(63-offset,n);
            auto y=Out(result).subspan(offset,n);
            result[offset+n]=0x99;
            if(offset)result[offset-1]=0x66;
            need(materialize(x,y)==hash(x) && !std::memcmp(x.data(),y.data(),n));
            need(result[offset+n]==0x99 && (!offset || result[offset-1]==0x66));
        }
    }
    puts("384 direct alignments and tails ok");
    for(size_t i=0;i<520;++i)roundtrip(i,Raw);
    for(auto n:{4095u,4096u,4097u,65535u,65536u,65537u,131071u,131072u,131073u,U(frame-1u),U(frame)})
        roundtrip(n);
    for(int i=0;i<200;++i){
        U n=64+rng()%262144,d=1+rng()%std::min(65536u,n/2);
        for(U j=0;j<n;++j)raw[j]=j<d?B(rng()):raw[j-d];
        for(int m=0;m<i%9;++m)raw[rng()%n]^=B(1+rng()%254);
        roundtrip(n);
    }
    for(size_t i=0;i<frame;++i)raw[i]=B('A'+rng()%23);
    roundtrip(frame,Duo);
    for(auto total:totals)need(total>0);
    printf("Duo %u raw %u cycle %u linear %u pages %u repair %u direct %u rejected %u\n",
        totals[0],totals[1],totals[2],totals[3],totals[4],totals[5],totals[6],rejects);
    for(unsigned w:{1,2,7,20}){
        Pool<DuoBase> pool(w,api);
        Job job{raw,wire,result};
        for(int i=0;i<2;++i){
            pool.run({&job,1},Islands,true);job.wire()[0]^=1;
            try{pool.run({&job,1},Islands,false);return 2;}catch(const std::runtime_error&){}
            job.wire()[0]^=1;pool.run({&job,1},Islands,false);need(raw==result);
        }
        pool.run({},Ordered,true);
    }
    puts("worker failure recovery ok");linkedChecks(api);bundleChecks(api);extendedChecks(api);streamChecks(api);alternateChecks(api);landmarkChecks();return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
