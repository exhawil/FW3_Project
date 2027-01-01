namespace operandTest {
static constexpr unsigned first=491,last=544;
static void verify(){
    std::vector<Byte> src(16384),ref(16384),out(16384);
    unsigned state=1;
    for(size_t n=0;n<=1024;++n){
        size_t len=n<512?n:16384-(n%128);
        auto raw=Output(src).first(len),a=Output(ref).first(len),b=Output(out).first(len);
        for(auto& v:raw){
            state=1664525*state+1013904223;
            constexpr Byte pool[]={232,233,137,139,141,255,5,37,69,0,0,0,0,255,255,255};
            v=n%3==2?Byte(state>>24):pool[state>>28];
        }
        for(size_t j=n%64;j+6<len;j+=123){
            raw[j]=n%2?0xe8:0x8d;raw[j+1]=5;
            raw[j+4]=0;raw[j+5]=255;
        }
        auto offset=(n%256)*16384;
        std::copy(raw.begin(),raw.end(),a.begin());
        targets::scan<false,2,0,false,false>(a,offset);
        for(unsigned mode=first;mode<=last;++mode){
            std::copy(raw.begin(),raw.end(),b.begin());
            targets::operand::process<false>(mode,b,offset);
            expect(!std::memcmp(a.data(),b.data(),len));
            targets::operand::process<true>(mode,b,offset);
            expect(!std::memcmp(raw.data(),b.data(),len));
        }
    }
}
template<unsigned first,unsigned last>
static int run(const fs::path& root){
    std::vector<Byte> src(limit),ref(limit),out(limit);
    std::array<Byte,32> mask{};
    puts("block,active,trial,mode,forward_us,inverse_us");
    for(unsigned i=0;i<16;++i){
        std::ifstream f(root/"02-medium"/("000"+std::to_string(i%4)+".bin"),std::ios::binary|std::ios::ate);
        expect(bool(f));size_t length=size_t(f.tellg());expect(length>=limit);
        f.seekg((length-limit)*(i/4)/3);
        expect(bool(f.read((char*)src.data(),limit)));
        targets::choose(466,src,mask);
        ref=src;targets::apply<false>(466,mask,ref);
        unsigned active=0;
        for(auto v:mask)active+=std::popcount(v);
        auto measure=[&]<bool inverse>(unsigned mode){
            auto start=Clock::now();
            for(unsigned tile=0;tile<256;++tile)if(mask[tile/8]&(1u<<(tile%8))){
                auto at=tile*16384;
                targets::operand::process<inverse>(mode,Output(out).subspan(at,16384),at);
            }
            return std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        };
        constexpr unsigned count=last-first+2+(first>=517);
        for(unsigned t=0;t<7;++t)for(unsigned j=0;j<count;++j){
            auto slot=(j+t*(count%7?7:5)+i*3)%count;
            unsigned mode=!slot?488:first>=517 && slot==1?507:first+slot-1-(first>=517);
            out=src;auto a=measure.template operator()<false>(mode);
            expect(out==ref);
            auto b=measure.template operator()<true>(mode);
            expect(out==src);
            printf("%u,%u,%u,%u,%.3f,%.3f\n",i,active,t,mode,a,b);
        }
    }
    return 0;
}
}

#ifdef _WIN32
namespace operandTest {
static int guard(){
    SYSTEM_INFO info{};GetSystemInfo(&info);
    const size_t page=info.dwPageSize,cap=16384;
    expect(page && cap%page==0);
    auto memory=static_cast<Byte*>(VirtualAlloc(nullptr,cap+page*2,MEM_RESERVE,PAGE_NOACCESS));
    expect(memory!=nullptr);
    struct Cleanup{Byte* p;~Cleanup(){VirtualFree(p,0,MEM_RELEASE);}} release{memory};
    Byte* base=memory+page;
    expect(VirtualAlloc(base,cap,MEM_COMMIT,PAGE_READWRITE)==base);
    std::vector<Byte> src(cap),ref(cap);
    size_t cases=0;
    unsigned seed=17;
    for(size_t n=0;n<=cap;++n){
        if(n>512 && n<cap-512 && n%127)continue;
        for(unsigned shape=0;shape<5;++shape){
            for(size_t k=0;k<n;++k){
                seed=seed*1664525+1013904223;
                src[k]=Byte(seed>>24);
            }
            constexpr Byte example[]={0xe8,0x8b,5,0xe9,0,0xff,5,0x8d,5,0xff,255};
            if(shape==1)for(size_t k=0;k<n;++k)src[k]=example[(k+n)%sizeof(example)];
            if(shape>=2)for(size_t k=n%64;k+6<=n;k+=shape==2?6:shape==3?63:64){
                src[k]=shape==3?0xe9:0x8b;src[k+1]=5;src[k+4]=0;src[k+5]=255;
            }
            auto origin=((n+shape)%256)*cap;
            std::memcpy(ref.data(),src.data(),n);
            targets::scan<false,2,0,false,false>(Output(ref).first(n),origin);
            for(auto mode:{507,534})for(auto ptr:{base,base+cap-n}){
                auto data=Output(ptr,n);
                std::memset(base,0xcd,cap);
                std::memcpy(ptr,src.data(),n);
                targets::operand::process<false>(mode,data,origin);
                expect(!std::memcmp(ptr,ref.data(),n));
                targets::operand::process<true>(mode,data,origin);
                expect(!std::memcmp(ptr,src.data(),n));
                expect(std::all_of(base,ptr,[](Byte x){return x==0xcd;}));
                expect(std::all_of(ptr+n,base+cap,[](Byte x){return x==0xcd;}));
                ++cases;
            }
        }
    }
    printf("guarded_cases=%zu\n",cases);
    return 0;
}
}
#endif
