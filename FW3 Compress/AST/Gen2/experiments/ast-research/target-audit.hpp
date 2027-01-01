// Development diagnostics. The gain estimates are collected independently
// of encoding. Never compare candidate outputs to choose a shipping mode.
namespace addrAudit {
struct Samples{
    struct Tags{
        std::array<uint32_t,4096> table{};
        unsigned hits=0;
        void add(uint32_t x){
            auto& key=table[(x*2654435761u)>>20];
            hits+=(key==x+1);
            key=x+1;
        }
    };
    Tags before,after;
    unsigned active=0,total=0,pair=0,local=0;
    void read(Input frame,Input map){
        for(size_t i=0,tile=0;i<frame.size();i+=16384,++tile){
            if(!(map[tile/8]&(1u<<(tile%8))))continue;
            ++active;
            auto len=std::min(size_t(16384),frame.size()-i);
            for(unsigned w=0;w<4;++w){
                size_t j=i+len*w/4,stop=j+std::min(size_t(96),len/4);
                for(;j<stop && j+6<=i+len;++j){
                    auto x=frame[j],m=frame[j+1];
                    bool rip=(x==0x89 || x==0x8b || x==0x8d || x==0xff) && (m&199)==5;
                    if(!rip && (x&254)!=232)continue;
                    const auto arg=j+1+rip;
                    uint32_t disp;std::memcpy(&disp,frame.data()+arg,4);
                    if(disp+(1u<<24)<(2u<<24)){
                        ++total;pair+=rip;local+=disp+4096<8192;
                        before.add(disp&0x1ffffff);
                        after.add(uint32_t(disp+arg+4)&0x1ffffff);
                    }
                    j=arg+3;
                }
            }
        }
    }
};
}
static int targetAudit(int argc,char** argv){
    Codec codec;
    std::vector<Byte> input(limit),out(limit),buf(limit+limit/8);
    puts("file,block,raw,active,operands,rip,near,disp_hits,target_hits,base,filter,longer,sparser,both");
    for(int file=2;file<argc;++file){
        std::ifstream f(argv[file],std::ios::binary);
        expect(bool(f));
        for(unsigned block=0;;++block){
            f.read((char*)input.data(),limit);
            const auto n=size_t(f.gcount());
            if(!n){expect(f.eof());break;}
            auto src=Input(input).first(n);
            addrAudit::Samples profile;
            std::array<Byte,32> map{};
            if(selectProfile(src)==74 && targets::choose(466,src,map,25))profile.read(src,map);
            printf("%d,%u,%zu,%u,%u,%u,%u,%u,%u",file-2,block,n,profile.active,profile.total,
                   profile.pair,profile.local,profile.before.hits,profile.after.hits);
            for(unsigned mode:{420,545,546,547,534}){
                auto bytes=codec.pack(mode,src,buf);
                expect((buf[0]==243)==(mode!=420 && profile.active>0));
                std::fill(out.begin(),out.end(),Byte(0xcd));
                codec.unpack(Input(buf).first(bytes),Output(out).first(n),mode);
                expect(!std::memcmp(src.data(),out.data(),n));
                printf(",%zu",bytes);
            }
            puts("");
        }
    }
    return 0;
}
