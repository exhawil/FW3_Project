#include "ast.hpp"
#include "references.hpp"
#include "record_plan.hpp"
#include "similarity.hpp"
#include "body_plan.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
using namespace fw3::ast;
using Buffer = std::vector<Byte>;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)

static void anchor_boundary_tests() {
#if defined(FW3_AST_ANCHOR_AVX2) && !defined(FW3_AST_SCALAR)
    if(detail::wideAnchors())for(Byte key:{Byte(0),Byte(0xff),defaultAnchor}) {
        for(unsigned n=0;n<=1024;++n) {
            Buffer bytes(n+1,Byte(key^1));
            auto p=bytes.data()+1;
            CHECK(!detail::locateAnchor256(p,n,key));
            if(!n)continue;
            p[n-1]=key;
            CHECK(detail::locateAnchor256(p,n,key)==p+n-1);
            const auto first=(n*37u%97u)%n;
            p[first]=key;
            CHECK(detail::locateAnchor256(p,n,key)==p+first);
        }
    }
#endif
    References refs;
    Buffer literals(1100),commands(1100);
    // Exercise all 64 lanes, short final chunks and epoch wrap. The
    // shifted second block must find the same landmark as the first.
    for(Byte anchor:{defaultAnchor,Byte(0x20)})for(unsigned i=0;i<1024;++i) {
        const auto n=std::max(160u,i+16);
        Buffer history(n,0x81),block(n+7,0x83),out(n+7);
        history[i]=anchor;
        std::copy(history.begin(),history.end(),block.begin()+7);
        refs.reset();
        Plan plan{};
        plan.referenceAnchor=anchor;
        refs.selectAnchor(plan);
        CHECK(!refs.split({},history,literals,commands).metadata);
        auto m=refs.split(history,block,literals,commands);
        // A landmark just beyond the first 1024-byte window may
        // fall inside the gap before the next dictionary update.
        if(i+7>=1024)continue;
        CHECK(m.metadata==References::entry && m.literals==7);
        CHECK(References::join(history,Bytes(literals).first(m.literals),
                               Bytes(commands).first(m.metadata),out));
        CHECK(out==block);
    }
}

static void binary_anchor_tests() {
    std::mt19937 rng(886);
    Buffer history(4096),block(4096),literals(4096),commands(4096),restored(4096);
    for(auto* buffer:{&history,&block})
        for(auto& b:*buffer)b=Byte(128+rng()%128);
    for(unsigned i=3;i<history.size();i+=11)history[i]=0;
    history[444]=0x20;
    std::copy_n(history.begin()+100,600,block.begin()+227);
    const auto plan=analyze(history);
    CHECK(plan.referenceAnchor==0x20);
    References refs;
    refs.selectAnchor(plan);
    refs.split({},history,literals,commands);
    auto found=refs.split(history,block,literals,commands);
    CHECK(found.metadata==References::entry && found.literals<=block.size()-600);
    CHECK(References::join(history,Bytes(literals).first(found.literals),
                           Bytes(commands).first(found.metadata),restored));
    CHECK(restored==block);
    refs.reset();
    refs.split({},history,literals,commands);
    CHECK(!refs.split(history,block,literals,commands).metadata);
}

static void aligned_reference_tests() {
    constexpr std::size_t frame=1u<<20;
    Buffer raw(4*frame-1),restored(frame);
    std::array<Byte,10*References::entry> commands{};
    std::mt19937 rng(873);
    for(std::size_t period=1024;period<frame;period*=2) {
        for(std::size_t j=0;j<period;++j)raw[j]=Byte(rng());
        for(std::size_t j=period;j<raw.size();++j)raw[j]=raw[j-period];
        // A late mismatch outside all quick samples must not inherit
        // the preceding period. The last frame is truncated by one byte.
        raw[3*frame-99]^=1;
        References::Aligned<frame> scan(raw);
        CHECK(!scan.split(1,commands).metadata);
        CHECK(!scan.split(SIZE_MAX,commands).metadata);
        const auto needed=References::entry*std::countr_zero(frame/period);
        CHECK(!scan.split(0,Output(commands).first(needed-1)).metadata);
        CHECK(!scan.split(0,commands).metadata);
        References::Aligned<frame> exact(Bytes(raw).first(2*frame));
        CHECK(!exact.split(0,Output(commands).first(needed-1)).metadata);
        auto first=exact.split(0,commands);
        CHECK(first.literals==period && first.metadata==needed);
        CHECK(References::join({},Bytes(raw).first(period),Bytes(commands).first(needed),restored));
        CHECK(std::equal(restored.begin(),restored.end(),raw.begin()));
        auto next=exact.split(frame,commands);
        CHECK(!next.literals && next.metadata==References::entry);
        CHECK(References::join(Bytes(raw).first(frame),{},Bytes(commands).first(next.metadata),restored));
        CHECK(std::equal(restored.begin(),restored.end(),raw.begin()+frame));
        CHECK(!scan.split(2*frame,commands).metadata);
        References::Aligned<frame> partial(Bytes(raw).first(2*frame-1));
        CHECK(partial.split(0,commands).metadata==needed);
        auto tail=partial.split(frame,commands);
        CHECK(!tail.literals && tail.metadata==References::entry);
        CHECK(References::join(Bytes(raw).first(frame),{},Bytes(commands).first(tail.metadata),
                               Output(restored).first(frame-1)));
        CHECK(std::equal(restored.begin(),restored.end()-1,raw.begin()+frame));
    }
    // A matching older frame need not be adjacent.
    for(auto& b:raw)b=Byte(rng());
    std::copy_n(raw.begin(),frame,raw.begin()+2*frame);
    References::Aligned<frame> scan(raw);
    CHECK(!scan.split(frame,commands).metadata);
    auto old=scan.split(2*frame,commands);
    CHECK(!old.literals && old.metadata==References::entry);
    CHECK(References::join(Bytes(raw).first(2*frame),{},Bytes(commands).first(old.metadata),restored));
    CHECK(std::equal(restored.begin(),restored.end(),raw.begin()));
}

static void paged_reference_tests() {
    constexpr unsigned unit=4096;
    std::mt19937 rng(19563);
    References flat,paged;
    Buffer history(2*unit),block(unit),a(unit),b(unit),ma(unit),mb(unit),restored(unit);
    Buffer arena(5*unit,0);
    std::array<Bytes,2> pages{Bytes(arena).subspan(3*unit,unit),Bytes(arena).first(unit)};
    for(unsigned offset:{0u,1u,256u,2048u,3840u,4095u,4096u}) {
        for(auto& x:history)x=Byte(rng());
        // Force an anchor on either side of the logical page boundary.
        history[256]=history[unit+256]=0x5d;
        std::copy_n(history.begin(),unit,arena.begin()+3*unit);
        std::copy_n(history.begin()+unit,unit,arena.begin());
        std::copy_n(history.begin()+offset,unit,block.begin());
        flat.reset();
        paged.reset();
        for(unsigned j=0;j<3;++j) {
            Bytes input=j==2?Bytes(block):pages[j];
            auto prior=Bytes(history).first(j*unit);
            auto x=flat.split(prior,input,a,ma);
            auto y=paged.splitPages<unit>(std::span<const Bytes>(pages).first(j),input,b,mb);
            CHECK(x.literals==y.literals && x.metadata==y.metadata);
            if(!y.metadata) {CHECK(j!=2);continue;}
            CHECK(std::equal(ma.begin(),ma.begin()+x.metadata,mb.begin()));
            CHECK(std::equal(a.begin(),a.begin()+x.literals,b.begin()));
            CHECK(References::join(prior,Bytes(b).first(y.literals),Bytes(mb).first(y.metadata),restored));
            CHECK(std::equal(input.begin(),input.end(),restored.begin()));
        }
    }
    pages[0]=pages[0].first(unit-1);
    CHECK(!paged.splitPages<unit>(pages,block,b,mb).metadata);
}

static void reference_tests() {
    paged_reference_tests();
    // Last legal source byte is history.size()-1. Reject invalid
    // commands here, independently of any subsequent file digest.
    Buffer window(320,42),resultBytes(160,0);
    Buffer command{0,0,0,160,0,0,160,0,0};
    CHECK(References::join(window,{},command,resultBytes));
    CHECK(resultBytes==Buffer(160,42));
    for(unsigned from:{161u,320u,321u}) {
        command[3]=Byte(from);
        command[4]=Byte(from>>8);
        CHECK(!References::join(window,{},command,resultBytes));
    }
    References refs;
    std::mt19937 rng(631);
    Buffer previous(16384),tmp(previous.size()),meta(previous.size());
    for(auto& x:previous)x=Byte(rng());
    // An unindexed history must remain invisible even after the upper
    // byte of the table rolls over. Check offset zero and repeated wraps.
    previous[0]=0x5d;
    for(unsigned wrap=0;wrap<3;++wrap) {
        refs.reset();
        CHECK(!refs.split({},previous,tmp,meta).metadata);
        for(unsigned j=0;j<255;++j)refs.reset();
        CHECK(!refs.split(previous,previous,tmp,meta).metadata);
    }
    for(unsigned k=0;k<128;++k) {
        refs.reset();
        CHECK(!refs.split({},previous,tmp,meta).metadata);
        Buffer source=previous,restored(source.size());
        for(unsigned j=0;j<k;++j)source[rng()%source.size()]^=Byte(1+rng()%255);
        auto result=refs.split(previous,source,tmp,meta);
        CHECK(result.metadata && result.metadata%References::entry==0);
        auto literals=Bytes(tmp).first(result.literals);
        auto commands=Bytes(meta).first(result.metadata);
        CHECK(References::join(previous,literals,commands,restored));
        CHECK(source==restored);
        CHECK(!References::join(previous,literals,commands.first(commands.size()-1),restored));
        CHECK(!References::join({},literals,commands,restored));
        CHECK(!References::join(previous,literals,commands,Output(restored).first(restored.size()-1)));
        for(auto field:{0,3,6}) {
            auto bad=meta;
            bad[field]=bad[field+1]=bad[field+2]=255;
            CHECK(!References::join(previous,literals,Bytes(bad).first(result.metadata),restored));
        }
    }
    refs.reset();
    Buffer unique(previous.size(),0xff);
    CHECK(!refs.split({},previous,tmp,meta).metadata);
    CHECK(!refs.split(previous,unique,tmp,meta).metadata);
    CHECK(!refs.split(previous,previous,tmp,{}).metadata);

    // Literal prefix, local copy, then a copy sourced in that first copy.
    Buffer chain{0,4,0,0,0,0,0,4,0, 0,0,0,0,4,0,0,4,0};
    Buffer output(3072);
    auto prefix=Bytes(previous).first(1024);
    CHECK(References::join({},prefix,chain,output));
    for(unsigned i=0;i<output.size();++i)CHECK(output[i]==prefix[i%1024]);
    for(auto field:{3u,12u}) {
        auto overlap=chain;
        ++overlap[field];
        CHECK(!References::join({},prefix,overlap,output));
    }
    for(unsigned stride:{1024u,1025u,2047u,4096u,8192u}) {
        Buffer input(previous.size()),restored(input.size());
        for(unsigned i=0;i<input.size();++i)input[i]=previous[i%stride];
        input[0]=input[stride]=0x5d;
        refs.reset();
        auto r=refs.split({},input,tmp,meta);
        CHECK(r.metadata && r.literals<input.size());
        CHECK(References::join({},Bytes(tmp).first(r.literals),Bytes(meta).first(r.metadata),restored));
        CHECK(input==restored);
    }
}

// Compare the encoded byte planes independently. Symmetric mistakes in
// forward and inverse would pass a round trip alone.
static void check_planes(Filter f,Bytes a,Bytes b) {
    if(f!=Filter::delta1 && f!=Filter::delta2 && f!=Filter::delta2be && f!=Filter::stereo)return;
    const unsigned stride=f==Filter::delta1?1:f==Filter::stereo?4:2;
    const auto count=a.size()/stride;
    unsigned last=0,side=0;
    for(std::size_t i=0;i<count;++i) {
        auto p=a.data()+stride*i;
        unsigned x=p[0];
        if(stride>1)x=f==Filter::delta2be?256u*p[0]+p[1]:256u*p[1]+p[0];
        CHECK(b[i]==Byte(x-last));
        if(stride>1)CHECK(b[count+i]==Byte((x-last)>>8));
        if(stride==4) {
            unsigned s=256u*p[3]+p[2]-x;
            CHECK(b[2*count+i]==Byte(s-side));
            CHECK(b[3*count+i]==Byte((s-side)>>8));
            side=s;
        }
        last=x;
    }
    for(auto i=stride*count;i<a.size();++i)CHECK(a[i]==b[i]);
}

static void edge_tests() {
    const unsigned ids[]={0,1,2,3};
    std::mt19937 rng(105);
    for(unsigned unit:{1u,7u,8u,9u,67u,4096u,65535u}) {
        Buffer data(4*unit);
        for(unsigned k=0;k<32;++k) {
            for(unsigned j=0;j<unit;++j)data[j]=Byte(rng());
            for(unsigned j=1;j<4;++j)std::copy_n(data.begin(),unit,data.begin()+j*unit);
            unsigned h=unit,t=0;
            if(k) {
                h=k==1?0:rng()%unit;
                t=k==2?0:rng()%(unit-h);
                data[2*unit+h]^=1;
                data[4*unit-1-t]^=1;
            }
            auto e=commonEdges(std::span<const unsigned>(ids),[&](auto j){return Bytes(data).subspan(j*unit,unit);});
            CHECK(e.head==h && e.tail==t);
            auto original=data;
            CHECK(e.transform(data,unit,false));
            auto n=e.length(data.size(),unit);
            CHECK(n==unit+3*(unit-h-t));
            std::fill(data.begin()+n,data.end(),0);
            CHECK(e.transform(data,unit,true)&&data==original);
        }
    }
    Buffer b(64);
    SharedEdges invalid{8,9};
    CHECK(!invalid.transform(b,16,true));
    CHECK(!invalid.length(64,0)&&!invalid.length(64,21));
}

static void repeat_plan_tests() {
    RepeatPlan p;
    p.append(0,128,256);
    p.append(64,320,128);
    CHECK(p.covered()==320 && p.runs()[1].source==128 && p.end()==448);
    p.truncate(360);
    CHECK(p.covered()==232 && p.end()==360);
    p.truncate(160);
    CHECK(p.runs().empty() && !p.covered());
    std::mt19937 rng(291);
    References refs;
    // A shifted body where only a line boundary supplies a common anchor.
    for(unsigned offset=0;offset<32;++offset) {
        Buffer prior(1024,1),current(1024,3),lit(1024),cmd(1024),restored(1024);
        for(unsigned j=0;j<480;++j)prior[100+j]=Byte(20+j%59);
        prior[190+offset]=10;
        std::copy_n(prior.begin()+100,480,current.begin()+117);
        refs.reset();
        refs.split<256,14>({},prior,lit,cmd,p);
        auto m=refs.split<256,14>(prior,current,lit,cmd,p);
        CHECK(m.metadata && m.literals<=544);
        CHECK(References::join(prior,Bytes(lit).first(m.literals),
                               Bytes(cmd).first(m.metadata),restored) && current==restored);
    }
    refs.reset();
    {
        RepeatPlan small;
        small.append<32>(0,48,33);
        small.truncate<32>(80);
        CHECK(small.covered()==32);
        small.truncate<32>(79);
        CHECK(!small.covered());
        Buffer raw(8192),tmp(raw.size()),cmd(raw.size()),restored(raw.size());
        std::mt19937 runRng(58);
        for(auto& b:raw)b=Byte(runRng());
        std::fill(raw.begin()+113,raw.begin()+701,0);
        std::copy_n(raw.begin()+1024,2048,raw.begin()+4096);
        raw[1024]=raw[4096]=0x5d;
        for(unsigned i=0;i<260;++i) {
            refs.reset();
            auto m=refs.split<256,4>({},raw,tmp,cmd,p);
            CHECK(m.metadata && References::join({},Bytes(tmp).first(m.literals),
                  Bytes(cmd).first(m.metadata),restored) && raw==restored);
            CHECK(!p.runs().empty() && p.runs()[0].length==587);
            for(auto r:p.runs()) {
                CHECK(r.source<r.destination && r.destination+r.length<=m.literals);
                CHECK(!std::memcmp(tmp.data()+r.source,tmp.data()+r.destination,r.length));
            }
        }
        refs.reset();
    }
    {
        Buffer periodic(65536),lit(periodic.size()),commands(periodic.size());
        for(std::size_t i=0;i<periodic.size();++i)periodic[i]=Byte((i%233)%79);
        refs.split({},periodic,lit,commands,p);
        CHECK(p.runs().size()==1 && p.runs()[0].destination==233);
        CHECK(p.covered()==periodic.size()-233);
        Recipe recipe=Recipe::store;
        RepeatSession session;
        session.plan.append(0,233,periodic.size()-233);
        CHECK(session.select(periodic.size(),recipe).size()==1 && recipe==Recipe::match);
        periodic[32000]^=42;
        refs.reset();
        refs.split({},periodic,lit,commands,p);
        for(auto r:p.runs())
            CHECK(!std::memcmp(periodic.data()+r.source,periodic.data()+r.destination,r.length));
    }
    Buffer history(4096),block(8192),literals(block.size()),commands(block.size()),out(block.size());
    for(auto& b:history)b=Byte(rng());
    for(unsigned pass=0;pass<64;++pass) {
        refs.reset();
        refs.split({},history,literals,commands);
        std::copy(history.begin(),history.end(),block.begin());
        auto stride=160+pass*9;
        for(unsigned j=4096;j<block.size();++j)
            block[j]=j<4096+stride?Byte(rng()):block[j-stride];
        block[4100]=0x5d;
        for(unsigned j=4100+stride;j<block.size();j+=stride)block[j]=0x5d;
        auto m=refs.split(history,block,literals,commands,p);
        CHECK(m.metadata && References::join(history,Bytes(literals).first(m.literals),
            Bytes(commands).first(m.metadata),out) && block==out);
        for(auto r:p.runs()) {
            CHECK(r.source<r.destination && r.destination+r.length<=m.literals);
            CHECK(!std::memcmp(literals.data()+r.source,literals.data()+r.destination,r.length));
        }
        if(pass==0)CHECK(p.covered()>3000);
        refs.reset();
        refs.split({},history,literals,commands);
        refs.split(history,block,literals,{},p);
        CHECK(p.runs().empty());
    }
}

static void prepared_tests() {
    std::mt19937 rng(921);
    auto compare=[](Bytes data,std::size_t prefix) {
        PreparedBlock first{};
        auto rank=prepareFirst(data,prefix,first);
        auto expected=analyze(data.first(std::min(data.size(),prefix)));
        auto full=analyze(data);
        CHECK(rank.kind==expected.kind && rank.filter==expected.filter &&
              rank.format==expected.format && rank.sampled==expected.sampled);
        CHECK(first.length==data.size() && first.recipe==full.recipe() &&
              first.filter==full.filter && first.format==Byte(full.format));
        if(first.recipe==Recipe::match && data.size()>=4)
            CHECK(!std::memcmp(&first.seed.word,data.data(),4));
    };
    for(unsigned i=0;i<1024;++i) {
        Buffer data(i<512?i:1024+rng()%8192);
        for(auto& b:data)b=Byte(rng());
        if(i%3==0)std::fill_n(data.begin(),std::min<std::size_t>(1024,data.size()),Byte('a'));
        if(i%3==1 && data.size()>1024)std::fill(data.begin()+1024,data.end(),0);
        compare(data,1024);
        compare(data,i%384);
    }
    Buffer pe(4096);
    pe[0]='M';pe[1]='Z';pe[61]=8;pe[2048]='P';pe[2049]='E';
    CHECK(identify(pe)==Format::pe && identify(Bytes(pe).first(1024))==Format::unknown);
    compare(pe,1024);
}

static void body_tests() {
    Buffer band(65,0);
    for(unsigned i=0;i<=64;++i) {
        if(i<64)band[i+1]=0xad;
        for(bool simd:{false,true})CHECK(body::anchor(band.data()+1,simd)==i);
        if(i<64)band[i+1]=0;
    }
    // Different lengths, different headers, identical shifted interior.
    std::mt19937 rng(316);
    Buffer a(8192),b(8201);
    for(auto& x:a)x=Byte((rng()&15)*16+2);
    a[1045]=13;
    std::copy(a.begin()+100,a.end()-100,b.begin()+107);
    std::vector<Buffer> data{a,b};
    auto view=[&](std::size_t i)->Bytes{return data.at(i);};
    CHECK(planBodies(2,view,32768,4,3).links==0);
    CHECK(planBodies(2,view,32768,4,7).links==1);
    CHECK(planBodies(2,view,32768,4,8).links==1);
    auto shifted=planBodies(2,view,32768,4);
    CHECK(shifted.links==1 && shifted.detailed==2);
    auto single=planBodies(1,view,32768,4);
    CHECK(single.screened==1 && !single.probes && single.ends.back()==1);
    // A repeated sample within one file and a table collision cannot promote it.
    std::vector<body::Screen> samples(3);
    samples[0].keys[0]=samples[0].keys[1]=1;
    samples[1].keys[2]=257;
    CHECK(body::candidates(samples)==Buffer({0,0,0}));
    samples[2].keys[3]=1;
    CHECK(body::candidates(samples)==Buffer({1,0,1}));
    CHECK(planBodies(2,view,16384,4,7).links==0);
    CHECK(planBodies(2,view,32768,1,7).links==0);
    // No screening signature is needed for an exact interior header.
    // The 8-byte key alone, or a group without room, must not link files.
    {
        Buffer x(8192),y(8192);
        std::mt19937 gen(740);
        for(auto& c:x)c=Byte(gen());
        for(auto& c:y)c=Byte(gen());
        auto pair=[&](std::size_t id)->Bytes{return id?y:x;};
        std::copy_n(x.begin()+1024,8,y.begin()+1024);
        CHECK(planBodies(2,pair,16384,2,15).links==0);
        std::copy_n(x.begin()+1024,512,y.begin()+1024);
        for(auto stage:{15,16}) {
            CHECK(planBodies(2,pair,16384,2,stage).links==1);
            CHECK(planBodies(2,pair,16384,1,stage).links==0);
            CHECK(planBodies(2,pair,16383,2,stage).links==0);
        }
    }
    CHECK(planBodies(0,view,32768,4).ends.empty());
    try {planBodies(2,view,8192,4);CHECK(false);}catch(const std::length_error&) {}
    for(unsigned n:{0u,1u,7u,8u,127u,159u,160u,383u,384u,4096u,8193u,16384u})
        data.emplace_back(n,0);
    for(unsigned i=0;i<200;++i) {
        Buffer file(rng()%8193);
        for(auto& x:file)x=Byte(rng());
        data.push_back(file);
        if(i%4==0)data.push_back(file);
    }
    {
        Buffer fill(256,0);
        CHECK(body::estimate(fill)==0);
        for(unsigned i=0;i<fill.size();++i)fill[i]=Byte(i%16);
        CHECK(body::estimate(fill)==0);
        for(unsigned i=0;i<fill.size();++i)fill[i]=Byte(i);
        CHECK(body::estimate(fill)==247);
        CHECK(body::estimate(Bytes(fill).first(63))==0);
    }
    for(unsigned stage=1;stage<=19;++stage) {
        auto p=planBodies(data.size(),view,16384,7,stage);
        std::vector<bool> seen(data.size());
        std::size_t pos=0;
        for(auto end:p.ends) {
            CHECK(pos<end && end-pos<=7 && end<=data.size());
            std::size_t size=0,begin=pos;
            while(pos<end) {
                auto id=p.order.at(pos++);
                CHECK(!seen.at(id));
                seen[id]=true;
                size+=view(id).size();
                if(view(id).size()>8192)CHECK(end-begin==1);
            }
            CHECK(size<=16384);
        }
        CHECK(pos==data.size() && pos==p.order.size());
        if(stage==6 || stage==7) {
            auto scalar=planBodies(data.size(),view,16384,7,5);
            CHECK(p.ends==scalar.ends && p.order==scalar.order && p.probes==scalar.probes);
        }
        if(stage==7)CHECK(p.restoreCost.size()==p.ends.size());
    }
    data.resize(2112);
    for(std::size_t i=220;i<data.size();++i)data[i]=data[i%201];
    auto one=planBodies(data.size(),view,16384,7,8,1);
    auto many=planBodies(data.size(),view,16384,7,8,20);
    CHECK(one.order==many.order && one.ends==many.ends);
    CHECK(one.restoreCost==many.restoreCost && one.probes==many.probes);
    one=planBodies(data.size(),view,16384,7,9,1);
    many=planBodies(data.size(),view,16384,7,9,20);
    CHECK(one.order==many.order && one.ends==many.ends);
    CHECK(one.restoreCost==many.restoreCost && one.detailed==many.detailed);
    CHECK(one.detailed && one.screened && one.probes==many.probes);
    auto prepared=planBodies(data.size(),view,16384,7,10,20,4096);
    CHECK(one.order==prepared.order && one.ends==prepared.ends && one.probes==prepared.probes);
    CHECK(prepared.restoreCost==one.restoreCost && prepared.first.size()==data.size());
    for(auto stage:{15,16,17,18,19}) {
        auto serial=planBodies(data.size(),view,32768,7,stage,1,4096);
        auto parallel=planBodies(data.size(),view,32768,7,stage,20,4096);
        CHECK(serial.order==parallel.order && serial.ends==parallel.ends);
        CHECK(serial.links==parallel.links && serial.probes==parallel.probes);
    }
    for(std::size_t id=0;id<data.size();++id) {
        auto block=view(id).first(std::min<std::size_t>(4096,data[id].size()));
        auto expected=analyze(block);
        const auto& first=prepared.first[id];
        CHECK(first.length==block.size() && first.format==Byte(expected.format));
        CHECK(first.filter==expected.filter && first.recipe==expected.recipe());
    }
}

static void history_record_tests() {
    {
        RecordHistory group;
        Buffer prior,source(2048);
        for(std::size_t i=0;i<source.size();++i)source[i]=Byte(i*13);
        auto append=[&](const Buffer& data) {
            auto p=group.plan(prior,data);
            prior.insert(prior.end(),data.begin(),data.end());
            return p;
        };
        append(source);
        for(unsigned i=1;i<23;++i)append(Buffer(2048-i,Byte(i)));
        auto shorter=source;
        shorter.erase(shorter.begin()+480,shorter.begin()+520);
        const auto d=append(shorter).delta;
        CHECK(d.before==480 && d.from==0 && d.after==1528 && d.suffixFrom==520);
        // No sample or boundary may survive into a new scheduler window.
        prior.clear();
        append(Buffer(2048,11));
        append(Buffer(2025,13));
        auto miss=append(shorter);
        CHECK(miss.kind==RecordKind::normal && !miss.delta.before && !miss.delta.after);
        prior.clear();
        append(source);
        append(Buffer(2025,11));
        auto prefix=source;
        prefix.resize(2008);
        auto hit=append(prefix);
        CHECK(hit.kind==RecordKind::previous && hit.offset==0);
        // Identical samples and final 16 bytes do not prove a prefix.
        prior.clear();
        append(source);
        append(Buffer(2025,11));
        prefix[800]^=1;
        CHECK(append(prefix).kind==RecordKind::normal);
    }
    {
        Buffer old(2048);
        for(std::size_t i=0;i<old.size();++i)old[i]=Byte(i);
        Buffer history(71,0);
        history.insert(history.end(),old.begin(),old.end());
        auto edited=old;
        edited.erase(edited.begin()+512,edited.begin()+522);
        auto d=recordPlan(history,edited,old.size()).delta;
        CHECK(d.from==71 && d.before==512 && d.after==1526 && d.suffixFrom==593);
        edited[512]^=128;
        edited[672]^=128;
        CHECK(!recordPlan(history,edited,old.size()).delta.middle);
        edited[672]^=128;
        edited[673]^=128;
        d=recordPlan(history,edited,old.size()).delta;
        CHECK(d.middle==160 && d.firstLiterals==1 && d.after==1364);
        edited[1000]^=128;
        d=recordPlan(history,edited,old.size()).delta;
        CHECK(!d.middle && !d.before && !d.after);
        auto prefix=recordPlan(history,Bytes(old).first(2000),old.size());
        CHECK(prefix.kind==RecordKind::previous && prefix.offset==71);
        CHECK(recordPlan({},edited,old.size()).kind==RecordKind::normal);
    }
    Buffer original(1024,41);
    original[5]=19;
    for(unsigned i:{0u,15u,16u,159u,160u,512u,863u,864u,1007u,1008u,1023u}) {
        auto changed=original;
        changed[i]^=1;
        auto plan=recordPlan(original,changed);
        CHECK(plan.kind==RecordKind::normal);
        const auto d=plan.delta;
        if(i<16 || (i>=160 && i<=863) || i>=1008) {
            CHECK(d.before==(i<160?0:i) && d.after==(i>863?0:1023-i));
        } else CHECK(!d.before && !d.after);
        auto history=changed;
        history.insert(history.end(),original.begin(),original.end());
        plan=recordPlan(history,changed);
        CHECK(plan.kind==RecordKind::previous && !plan.offset && !plan.delta.before && !plan.delta.after);
    }
    auto field=original;
    field[320]^=1;
    field[335]^=1;
    CHECK(recordPlan(original,field).delta.after==688);
    field[336]^=1;
    CHECK(!recordPlan(original,field).delta.after);
    for(unsigned n:{0u,1u,4u,5u,16u,17u,63u,10000u}) {
        Buffer data(n,42);
        if(n>4)data[1]=17;
        Buffer history;
        for(std::size_t i=0;i<historyRecords;++i) {
            auto candidate=data;
            if(i && n>4)candidate[n-2]=Byte(80+i);
            history.insert(history.end(),candidate.begin(),candidate.end());
            const auto plan=recordPlan(history,data);
            if(n<=4)CHECK(plan.kind==RecordKind::tiny);
            else if(i+1<historyRecords) {
                CHECK(plan.kind==RecordKind::previous && plan.offset==0);
                Buffer result(n);
                CHECK(restoreRepeat(history,plan.offset,result) && result==data);
            } else CHECK(plan.kind==(n<=16?RecordKind::tiny:RecordKind::normal));
        }
        if(n>4) {
            // Every candidate matches the three initial samples. Changing
            // the mismatch position must never manufacture a reference.
            for(unsigned i=0;i<n;++i) {
                if(n>100 && i>32 && i<n-32)continue;
                auto miss=data;
                miss[i]^=1;
                CHECK(!repeatOffset(history,miss));
            }
        }
    }
    Buffer same(17,9);
    CHECK(recordPlan(same,same).kind==RecordKind::uniform);
}

int main() {
    anchor_boundary_tests();
    binary_anchor_tests();
    aligned_reference_tests();
    history_record_tests();
    prepared_tests();
    repeat_plan_tests();
    body_tests();
    {
        using Sizes=std::vector<std::uint64_t>;
        using Ends=std::vector<std::size_t>;
        CHECK(historyEnds({},8,3).empty());
        CHECK(historyEnds(Sizes{4,3,3,2,1,1},8,3)==Ends({1,4,6}));
        CHECK(historyEnds(Sizes{4,4,4,4,4},8,3)==Ends({2,4,5}));
        CHECK(historyEnds(Sizes{0,0,0,0},8,3)==Ends({3,4}));
        CHECK(historyEnds(Sizes{3,2,1,1},8,3)==Ends({2,4}));
        try {historyEnds(Sizes{9},8,3);CHECK(false);}catch(const std::length_error&) {}
        try {historyEnds(Sizes{0},8,0);CHECK(false);}catch(const std::invalid_argument&) {}
    }
    edge_tests();
    reference_tests();
    Buffer archive(4096,0);
    archive[0]='P';archive[1]='K';archive[2]=3;archive[3]=4;
    CHECK(analyze(archive).recipe()==Recipe::sparse_search);
    CHECK(analyze(Bytes(archive).first(32)).recipe()==Recipe::match);
    archive[0]=0;
    CHECK(analyze(archive).recipe()!=Recipe::sparse_search);
    std::mt19937 rng(734);
    unsigned count = 0;
    for (unsigned n = 0; n <= 4096; ++n) {
        Buffer a(n), b(n), c(n);
        for (auto& x : a) x = Byte(rng());
        for (unsigned i = 0; i+4 < n; i += 23) {
            a[i] = Byte(232+(rng()&1));
            a[i+4] = Byte(0u-(rng()&1));
        }
        CHECK(analyze(a).sampled <= 4352);
        for (unsigned id = 0; id <= unsigned(Filter::last); ++id) {
            CHECK(forward(Filter(id),a,b));
            check_planes(Filter(id),a,b);
            CHECK(inverse(Filter(id),b,c));
            if (a != c) std::fprintf(stderr,"n=%u id=%u\n",n,id);
            CHECK(a == c);
            if(Filter(id)==Filter::branch) {
                CHECK(forward(Filter::branch,c,c) && c==b);
                CHECK(inverse(Filter::branch,c,c) && c==a);
            }
            ++count;
        }
    }
    Buffer a(65536), b(a.size());
    CHECK(!forward(Filter(255),a,b));
    CHECK(!inverse(Filter::branch,a,Output(b).first(1)));
    CHECK(analyze(a).kind == Kind::repetitive);
    for (auto& x : a) x = Byte(rng());
    CHECK(analyze(a).kind == Kind::dense);
    for (auto& x : a) x = Byte('a'+rng()%26);
    CHECK(analyze(a).kind == Kind::text);
    for (unsigned i = 1; i < a.size(); i += 2) a[i] = 0;
    CHECK(analyze(a).filter == Filter::split2);
    for (unsigned w : {2,4,8}) {
        std::uint64_t v = 0;
        for (unsigned i = 0; i < a.size(); i += w) {
            v += 1+rng()%7;
            for (unsigned j=0; j<w; ++j) a[i+j] = Byte(v >> (8*j));
        }
        CHECK(analyze(a).filter == (w==2 ? Filter::delta2 : w==4 ? Filter::delta4 : Filter::delta8));
    }
    for (unsigned w : {3,4}) {
        for (unsigned i = 0; i < a.size(); ++i) a[i] = Byte(60*(i%w) + (i/w)%55);
        CHECK(analyze(a,Format::pe).filter == Filter::none);
        CHECK(analyze(a).filter == (w==3 ? Filter::rgb : Filter::rgba));
    }
    for (unsigned i=0; i<a.size(); ++i) a[i]=Byte("\xed\x95\x9c\xea\xb8\x80"[i%6]);
    CHECK(analyze(a).kind==Kind::text);
    for (unsigned i=0;i<a.size();++i) a[i]=i<a.size()*3/4 ? Byte('T') : Byte(rng());
    CHECK(analyze(a).kind==Kind::mixed);
    // Overlapping opcode candidates once changed the decoder's skip count.
    Buffer nested{0xe8,0xe9,0xff,0xff,0xfe,0,0,0}, packed(8), restored(8);
    CHECK(forward(Filter::branch,nested,packed));
    CHECK(inverse(Filter::branch,packed,restored) && restored==nested);
    for (auto& x : a) x = 0xff;
    a[0]='M'; a[1]='Z';
    CHECK(identify(a)==Format::unknown);
    a[60]=64; a[61]=a[62]=a[63]=0;
    a[64]='P'; a[65]='E'; a[66]=a[67]=0;
    CHECK(identify(a)==Format::pe);
    for (unsigned i = 80; i+5 < a.size(); i += 10) a[i]=0xe8;
    CHECK(analyze(a).filter==Filter::branch);
    CHECK(analyze(a,Format::compound).filter==Filter::branch);
    const Byte ole[] = {0xd0,0xcf,0x11,0xe0,0xa1,0xb1,0x1a,0xe1};
    CHECK(identify(ole)==Format::compound);
    // Validate the wire bytes independently of the SIMD inverse.
    for (auto& x : a) x=Byte(rng());
    for (auto f : {Filter::split2,Filter::split4,Filter::delta4}) {
        CHECK(forward(f,a,b));
        const unsigned width=f==Filter::split2 ? 2 : 4;
        std::uint32_t previous=0;
        for (unsigned i=0;i<a.size()/width;++i) {
            std::uint32_t word=0;
            for (unsigned k=0;k<width;++k) word|=std::uint32_t(a[i*width+k])<<(8*k);
            auto v=f==Filter::delta4 ? word-previous : word;
            for (unsigned k=0;k<width;++k) CHECK(b[k*(a.size()/width)+i]==Byte(v>>(8*k)));
            previous=word;
        }
    }
    for (unsigned offset=0;offset<64;++offset) {
        Buffer src(100,0x90), expected=src, out(100);
        expected[offset]=src[offset]=0xe9;
        for (unsigned i=1;i<=4;++i) expected[offset+i]=src[offset+i]=0;
        expected[offset+1]=Byte(offset+5);
        CHECK(forward(Filter::branch,src,out) && out==expected);
        CHECK(inverse(Filter::branch,out,out) && out==src);
    }
    Buffer wav(1024);
    auto put = [&](unsigned i,const char* tag) {
        for (unsigned k=0;k<4;++k) wav[i+k]=Byte(tag[k]);
    };
    put(0,"RIFF"); put(8,"WAVE"); put(12,"JUNK"); wav[16]=1;
    put(22,"fmt "); wav[26]=16; wav[30]=1; wav[32]=2; wav[42]=4; wav[44]=16;
    CHECK(identify(wav)==Format::stereo16);
    CHECK(analyze(wav).kind==Kind::audio);
    wav[32]=1; wav[42]=2;
    CHECK(analyze(wav).filter==Filter::delta2);
    for (unsigned i=12;i<46;++i) CHECK(identify(Bytes(wav).first(i))==Format::wave);
    wav[19]=0xff;
    CHECK(identify(wav)==Format::wave);
    for (unsigned i=0;i<8;++i) wav[i]=Byte("\x89PNG\r\n\x1a\n"[i]);
    CHECK(analyze(wav).filter==Filter::none);
    for (bool big : {false,true}) {
        Buffer t(16384);
        t[0]=t[1]=big ? 'M' : 'I';
        auto field=[&](unsigned pos,unsigned width,unsigned x) {
            for (unsigned i=0;i<width;++i) t[pos+(big ? width-1-i : i)]=Byte(x>>(8*i));
        };
        field(2,2,42); field(4,4,8); field(8,2,1);
        field(10,2,258); field(12,2,3); field(14,4,1); field(18,2,16);
        CHECK(identify(t)==(big ? Format::gray16be : Format::gray16));
        CHECK(analyze(t).filter==Filter::none);
        for (unsigned i=32;i<t.size();++i) t[i]=Byte(i);
        CHECK(analyze(t).filter==(big ? Filter::delta2be : Filter::delta2));
        for (unsigned n=4;n<22;++n) CHECK(identify(Bytes(t).first(n))==Format::tiff);
        field(8,2,3); field(14,4,3); field(18,4,64);
        for (unsigned i=0;i<3;++i) field(64+2*i,2,8);
        field(22,2,277); field(24,2,3); field(26,4,1); field(30,2,3);
        field(34,2,284); field(36,2,3); field(38,4,1); field(42,2,1);
        CHECK(identify(t)==Format::rgb8);
        field(42,2,2);
        CHECK(identify(t)==Format::planar8);
        field(18,4,0xffffffffu);
        CHECK(identify(t)==Format::tiff);
        field(4,4,0xffffffffu);
        CHECK(identify(t)==Format::tiff);
    }
    Buffer mask(65536);
    mask[0]='B'; mask[1]='M'; mask[14]=40; mask[28]=32;
    CHECK(analyze(mask).filter==Filter::none);
    for (unsigned i=54;i<mask.size();++i) mask[i]=Byte(i);
    CHECK(analyze(mask).filter==Filter::rgba);
    Buffer icu(65536);
    for (auto& x:icu) x=Byte(rng());
    icu[2]=0xda; icu[3]=0x27;
    for (unsigned i=0;i<4;++i) icu[12+i]=Byte("CmnD"[i]);
    for (unsigned i=17;i<icu.size();i+=2) icu[i]=Byte(i%11);
    CHECK(identify(icu)==Format::icu);
    CHECK(analyze(icu).filter==Filter::split2);
    std::printf("%u round trips OK\n",count);
}
