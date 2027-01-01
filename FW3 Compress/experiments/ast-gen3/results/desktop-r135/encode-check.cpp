#define wmain benchmark
#include "resident.cpp"
#include "encode.hpp"
#undef wmain
#include <random>
struct Guard {
    B* base;
    size_t capacity;
    Out v;
    explicit Guard(size_t n){
        capacity=(n+page-1)&~(page-1);
        base=(B*)VirtualAlloc(nullptr,capacity+2*page,MEM_COMMIT|MEM_RESERVE,PAGE_NOACCESS);
        need(base!=nullptr);
        DWORD old;
        need(VirtualProtect(base+page,capacity,PAGE_READWRITE,&old));
        v={base+page+capacity-n,n};
    }
    void protect(){DWORD old;need(VirtualProtect(base+page,capacity,PAGE_READONLY,&old));}
    ~Guard(){VirtualFree(base,0,MEM_RELEASE);}
};
int wmain()try{
    unsigned restored=0,damage=0;
    size_t aliases=0;
    auto dll=fs::absolute(L"FW3Ast.dll");
    std::mt19937 random(83);
    for(unsigned workers:{1,20}){
        RouteApi api(dll.c_str(),true,workers>1),reader(dll.c_str(),false,workers>1);
        Pool<RouteBase> enc(workers,api),dec(workers,reader);
        for(size_t n:{0u,1u,64u,95u,96u,513u,4096u,32768u,131071u,131072u,131073u,
                     4194303u,4194304u,4194305u,8388625u,83886081u}){
            Vec x(n),packet(n+n/8+65536);
            for(size_t i=0;i<n;++i)x[i]=i>=frame && n>2*frame?x[i-frame]:B(random()%(n>=131072?256:8));
            Output dst(packet);
            In src{x};
            auto counts=pack(src,dst,enc);aliases+=counts.reused;
            packet.resize(packet.size()-dst.data.size());
            Guard immutable(n+1);
            auto original=immutable.v.last(n);
            if(n)std::memcpy(original.data(),x.data(),n);
            immutable.protect();
            Guard exact(packet.size());
            auto size=resident::compress(original,exact.v,enc);
            need(size==packet.size() && !std::memcmp(packet.data(),exact.v.data(),packet.size()));
            auto rejectPack=[&](View src,Out target){
                try{resident::compress(src,target,enc);}
                catch(const std::runtime_error&){++damage;return;}
                throw std::logic_error("accepted overlapping or short destination");
            };
            if(n)rejectPack(View(exact.v).first(1),exact.v);
            rejectPack(original,exact.v.first(packet.size()-1));
            Guard coded(packet.size()),output(n+1);
            std::memcpy(coded.v.data(),packet.data(),packet.size());
            coded.protect();
            auto y=output.v.last(n);
            auto stats=resident::restore(coded.v,y,dec);
            need(stats.reused==counts.reused && std::equal(y.begin(),y.end(),x.begin()));
            ++restored;
            auto reject=[&](View a,Out b){
                try{resident::restore(a,b,dec);}
                catch(const std::runtime_error&){++damage;return;}
                fprintf(stderr,"n=%zu tried=%u\n",n,damage);throw std::logic_error("accepted bad or overlapping input");
            };
            reject(coded.v,output.v);
            reject(coded.v.first(packet.size()-1),y);
            if(n){
                reject(coded.v.first(22),y);
                reject(coded.v,y.first(n-1));
                Vec overlap(std::max(n,packet.size())+1);
                std::memcpy(overlap.data(),packet.data(),packet.size());
                reject(View(overlap).first(packet.size()),Out(overlap).subspan(1,n));
                std::memcpy(overlap.data()+1,packet.data(),packet.size());
                if(n>1)reject(View(overlap).subspan(1,packet.size()),Out(overlap).first(n));
                else resident::restore(View(overlap).subspan(1,packet.size()),Out(overlap).first(n),dec);
                for(size_t p:{size_t(0),size_t(8),size_t(16),size_t(20),packet.size()-9}){
                    packet[p]^=128;
                    reject(packet,y);
                    packet[p]^=128;
                }
                auto headerPos=16+12+4*load(packet.data()+16);
                if(packet.size()<10000){
                    for(size_t i=headerPos;i<packet.size();++i){
                        packet[i]^=1;reject(packet,y);packet[i]^=1;
                    }
                }
            }
            resident::restore(coded.v,y,dec);
            need(std::equal(y.begin(),y.end(),x.begin()));
            ++restored;
        }
    }
    need(aliases);
    printf("restored=%u aliases=%zu rejected=%u\n",restored,aliases,damage);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
