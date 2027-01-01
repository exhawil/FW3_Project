// Profile components separately. Never mutate the history before decode finishes.
namespace inverseProfile {
struct Counts{
    size_t active=0,bytes=0,windows=0,empty=0,single=0,multiple=0,hit=0,pairs=0,
           rejected=0,overlap=0,cross=0;
    void survey(Input s){
        ++active;bytes+=s.size();
        size_t next=0;
        for(size_t b=0;b<s.size();b+=64){
            ++windows;
            unsigned count=0;
            for(auto i=b;i<std::min(b+64,s.size()) && i+5<=s.size();++i){
                auto op=s[i];
                bool pair=(op==0x8b || op==0x8d || op==0x89 || op==0xff) &&
                          (s[i+1]&199)==5 && i+6<=s.size();
                if(!pair && (op&254)!=232)continue;
                if(i<next){++overlap;continue;}
                next=i+5+pair;
                ++hit;++count;pairs+=pair;
                rejected+=Byte(s[next-1]+1)>1;
                cross+=next>b+64;
            }
            empty+=count==0;single+=count==1;multiple+=count>1;
        }
    }
};
static int run(const fs::path& root){
    Codec codec;
    std::vector<Byte> src(610000000),out(limit),buf(limit+limit/8);
    size_t at=0;
    for(unsigned j=0;j<1000;++j){
        char name[32];std::snprintf(name,sizeof(name),"%04u.bin",j);
        std::ifstream f(root/"02-medium"/name,std::ios::binary|std::ios::ate);
        expect(bool(f));auto n=size_t(f.tellg());expect(n<=src.size()-at);
        f.seekg(0);expect(bool(f.read((char*)src.data()+at,n)));at+=n;
    }
    expect(at==src.size());
    puts("block,mode,raw,packed,tiles,active,windows,empty,single,multiple,hits,pairs,rejected,overlap,cross,trial,core_us,inverse_us,hash_us,whole_us");
    auto us=[](auto d){return std::chrono::duration<double,std::micro>(d).count();};
    for(size_t pos=0;pos<at;pos+=limit)for(auto mode:{420u,488u}){
        auto raw=Input(src).subspan(pos,std::min(limit,at-pos));
        auto n=codec.pack(mode,raw,buf);
        auto dst=Output(out).first(raw.size());
        bool active=buf[0]==243;
        auto extra=active?targets::mapBytes(466,raw.size()):0;
        expect((active || buf[0]==151) && buf[9+extra]==175);
        auto map=Input(buf).subspan(9,extra);
        Counts a;
        for(int t=-1;t<3;++t){
            std::fill(dst.begin(),dst.end(),Byte(0xcd));
            auto start=Clock::now();
            auto bytes=checked(ZSTD_decompressDCtx(codec.dec.get(),dst.data(),dst.size(),
                                                    buf.data()+10+extra,n-10-extra));
            auto core=Clock::now();
            expect(bytes==raw.size());
            if(t==-1 && active)for(size_t i=0,j=0;i<dst.size();i+=16384,++j){
                if(map[j/8]&(1u<<(j%8)))a.survey(dst.subspan(i,std::min(size_t(16384),dst.size()-i)));
            }
            if(active)targets::apply<true>(466,map,dst);
            auto inv=Clock::now();
            auto digest=XXH3_64bits(dst.data(),dst.size());
            auto hash=Clock::now();
            for(unsigned k=0;k<8;++k)expect(Byte(digest>>(8*k))==buf[1+k]);
            expect(!std::memcmp(dst.data(),raw.data(),bytes));
            std::fill(dst.begin(),dst.end(),Byte(0xcd));
            auto b=Clock::now();codec.unpack(Input(buf).first(n),dst,mode);auto e=Clock::now();
            expect(!std::memcmp(dst.data(),raw.data(),bytes));
            if(t>=0)printf("%zu,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%d,%.3f,%.3f,%.3f,%.3f\n",
                pos/limit,mode,bytes,n,a.active,a.bytes,a.windows,a.empty,a.single,a.multiple,a.hit,a.pairs,
                a.rejected,a.overlap,a.cross,t,us(core-start),us(inv-core),us(hash-inv),us(e-b));
        }
    }
    return 0;
}
}
