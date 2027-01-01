// Experimental frame transcoder. All methods are private and file
// lengths are supplied externally, as for the other 4 MiB adapters.
#include "cmd-state.hpp"
#undef XXH_NO_XXH3
#undef XXH_VERSION_RELEASE
#undef XXH_NOESCAPE
#define XXH_INLINE_ALL
#include "../../build/_deps/engine_xxhash-src/xxhash.h"
using Output=std::span<Byte>;
constexpr size_t limit=block;
static void expect(bool ok){check(ok);}
#include "relocate.hpp"
#include "targets.hpp"
using namespace streamlab;
using Buffer=std::vector<B>;
using Engine=Codec<29,8,4>;
static Engine codec;
static Codec<29,8,4,true> future;
static Entry temp[maxCmd];
static Cmd commands[maxCmd];
struct Triple{U l,m,d;};
static Triple compact[maxCmd];
static B packed[maxWire],stock[131080];
static std::unique_ptr<ZSTD_DCtx,decltype(&ZSTD_freeDCtx)> ctx(ZSTD_createDCtx(),ZSTD_freeDCtx);
static void append(Buffer& v,Input s){v.insert(v.end(),s.begin(),s.end());}
static size_t head(Input src,size_t n){
    check(!src.empty() && (src[0]==151 || src[0]==243));
    size_t h=10+(src[0]==243?(n+131071)/131072:0);
    check(src.size()>=h);return h;
}
static size_t header(Input data){
    ZSTD_frameHeader h{};
    check(ZSTD_getFrameHeader(&h,data.data(),data.size())==0 && !h.checksumFlag && !h.dictID);
    return h.headerSize;
}
template<bool ahead=false>static Buffer recode(Input data,size_t n,const std::vector<Part>& sections){
    Buffer out;out.reserve(data.size()+16384);
    append(out,take(data,head(data,n)));
    bool priv=out.back()==218;
    check(priv || out.back()==175);out.back()=B((priv?220:221)+(ahead?2:0));
    append(out,take(data,header(data)));
    size_t i=0;
    for(bool last=false;!last;){
        auto marker=take(data,3);U code=wide::load24(marker.data());last=code&1;
        U k=(code>>1)&3;check(k<3);
        auto body=take(data,k==1?1:code>>3);
        if(k<2){append(out,marker);append(out,body);continue;}
        check(i<sections.size());auto& part=sections[i++];
        size_t l=body.size()-part.src.size();
        check(l<body.size() && part.src.data()==body.data()+l);
        U bytes=ahead?future.encode(packed,temp,part.cmd.data(),U(part.cmd.size())):
                      codec.encode(packed,temp,part.cmd.data(),U(part.cmd.size()));
        check(bytes<=maxWire && l+bytes<(1u<<21));
        B id[3];wide::store24(id,U((l+bytes)<<3)|(code&7));
        append(out,id);append(out,body.first(l));append(out,{packed,bytes});
    }
    check(i==sections.size() && data.size()==(priv?128u:0u));
    append(out,data);return out;
}
#ifdef CMD_SPLIT
struct Timers{
    double literals=0,commands=0,copy=0,transform=0,digest=0;
    Clock::time_point t;
    void mark(double& v){
        auto now=Clock::now();v+=std::chrono::duration<double,std::micro>(now-t).count();t=now;
    }
};
static Timers ticks;
#endif
template<U method=0>static void decode(Input src,Output dst){
    auto prefix=take(src,head(src,dst.size()));
    auto priv=prefix.back()==(method>=4?222:220);check(priv || prefix.back()==(method>=4?223:221));
    if(priv){
        check(src.size()>=128);reader.open(src.last(128).data());src=src.first(src.size()-128);
    }
    take(src,header(src));
    check(!ZSTD_isError(ZSTD_decompressBegin(ctx.get())));
    size_t pos=0;
    auto copy=[&](Input a){
        check(a.size()<=dst.size()-pos);
        if(!a.empty())std::memcpy(dst.data()+pos,a.data(),a.size());
        pos+=a.size();
    };
    for(bool last=false;!last;){
        U marker=U(peek(take(src,3),3));last=marker&1;
        U kind=(marker>>1)&3,n=marker>>3;
        if(kind==0){copy(take(src,n));continue;}
        if(kind==1){
            check(n<=dst.size()-pos);
            std::memset(dst.data()+pos,take(src,1)[0],n);pos+=n;continue;
        }
        check(kind==2);
#ifdef CMD_SPLIT
        ticks.t=Clock::now();
#endif
        auto body=take(src,n);size_t ll=0;
        if(priv && body.size()>=3 && (wide::load24(body.data())&WIDE_MARK)==WIDE_MARK){
            auto z=reader.read<5,2>(literals,ll,body.data(),body.size());take(body,z);
        }else{
            // Reuse the standard literals decoder and its table history
            // by terminating this one block with zero stock sequences.
            U tag=U(peek(body,1)),mode=tag&3,fmt=(tag>>2)&3;
            size_t h=mode<2?(fmt==1?2:fmt==3?3:1):(fmt<2?3:fmt+2);
            auto bits=peek(body,h);
            size_t z=h+(mode==0?bits>>(h==1?3:4):mode==1?1:bits>>(h*4+2));
            check(z<sizeof stock);auto lit=take(body,z);
            std::memcpy(stock,lit.data(),z);stock[z]=0;
            ll=ZSTD_decompressBlock(ctx.get(),literals,131072,stock,z+1);
            check(ll<=131072);
        }
        Input lit{literals,ll};
#ifdef CMD_SPLIT
        ticks.mark(ticks.literals);
#endif
        auto begin=pos;
        auto execute=[&](U j,U l,U m,U d){
            if constexpr(method>=2){
                if(l<=16 && m<=16 && d>=16 && l<=lit.size() && d<=pos+l && dst.size()-pos>=32){
                    // All literals reside in a 2*128 KiB+1 padded array.
                    std::memcpy(dst.data()+pos,lit.data(),16);pos+=l;lit=lit.subspan(l);
                    std::memcpy(dst.data()+pos,dst.data()+pos-d,16);pos+=m;
                    return;
                }
            }
            copy(take(lit,l));
            check(d && d<=pos && m<=dst.size()-pos);
            if(m<=d){
                std::memcpy(dst.data()+pos,dst.data()+pos-d,m);pos+=m;
            }else if constexpr(method>=2){
                if(d==1){std::memset(dst.data()+pos,dst[pos-1],m);pos+=m;}
                else while(m){
                    U len=std::min(d,m);
                    std::memcpy(dst.data()+pos,dst.data()+pos-d,len);pos+=len;m-=len;d*=2;
                }
            }else for(U k=0;k<m;++k){dst[pos]=dst[pos-d];++pos;}
        };
#ifdef CMD_CHUNK
        if constexpr(method>=5){
            constexpr U stride=method==5?maxCmd:method==6?maxCmd:1u<<(method-7+5);
            auto flush=[&](U count){
                for(U j=0;j<count;++j){
                    if constexpr(method==5){
                        auto& c=commands[j];execute(j,c.literal,c.match,c.distance);
                    }else{
                        auto& c=compact[j];execute(j,c.l,c.m,c.d);
                    }
                }
            };
            U used=0;
            auto save=[&](U i,U l,U m,U d){
                if constexpr(method==5){
                    commands[i].literal=l;commands[i].match=m;commands[i].distance=d;
                }else if constexpr(method==6)compact[i]={l,m,d};
                else{
                    compact[used++]={l,m,d};
                    if(used==stride){flush(stride);used=0;}
                }
            };
            U count=future.expand<true>(body.data(),U(body.size()),save);
            check(count<=maxCmd);flush(method<=6?count:used);
        }else
#endif
#ifdef CMD_SPLIT
        if constexpr(method==5){
            auto save=[](U i,U l,U m,U d){
                commands[i].literal=l;commands[i].match=m;commands[i].distance=d;
            };
            U count=future.expand<true>(body.data(),U(body.size()),save);
            check(count<=maxCmd);ticks.mark(ticks.commands);
            for(U j=0;j<count;++j){
                auto& c=commands[j];execute(j,c.literal,c.match,c.distance);
            }
            ticks.mark(ticks.copy);
        }else
#endif
        if constexpr(method==0){
            U count=codec.decode(commands,body.data(),U(body.size()));check(count<=maxCmd);
            for(U j=0;j<count;++j){
                auto& c=commands[j];execute(j,c.literal,c.match,c.distance);
            }
        }else if constexpr(method==4){
            check(future.expand<true>(body.data(),U(body.size()),execute)<=maxCmd);
#ifdef CMD_SPLIT
            ticks.mark(ticks.commands);
#endif
        }else{
            check(codec.expand<(method>=3)>(body.data(),U(body.size()),execute)<=maxCmd);
        }
        copy(lit);check(pos-begin<=131072);
    }
    check(src.empty() && pos==dst.size());
#ifdef CMD_SPLIT
    ticks.t=Clock::now();
#endif
    if(prefix[0]==243)targets::apply<true>(466,prefix.subspan(9,prefix.size()-10),dst);
#ifdef CMD_SPLIT
    ticks.mark(ticks.transform);
#endif
    auto digest=XXH3_64bits(dst.data(),dst.size());
    for(U i=0;i<8;++i)check(B(digest>>(i*8))==prefix[i+1]);
#ifdef CMD_SPLIT
    ticks.mark(ticks.digest);
#endif
}
static void measure(Context& base,U set,U id,char* input,size_t n){
    static Bytes a(capacity),out(block);
    auto bytes=base.pack(input,n,a.data());
    base.restore(a.data(),bytes,input,out.data(),n);
    Input old{(B*)a.data(),bytes};U tag=old[head(old,n)-1];
    if(tag!=218 && tag!=175){
        check(tag==139);
#if defined(CMD_SPLIT) || defined(CMD_CHUNK)
        return;
#else
        printf("%u,%u,%zu,%u,%zu,%zu,%zu,0,0,0,0,0\n",set,id,n,tag,bytes,bytes,bytes);return;
#endif
    }
    auto list=parts(old,n);
    auto candidate=recode(old,n,list);
    auto ahead=recode<true>(old,n,list);
    check(ahead.size()==candidate.size());
    Output result{(B*)out.data(),n};
#ifdef CMD_CHUNK
    constexpr auto funcs=std::array{decode<4>,decode<5>,decode<6>,decode<7>,decode<9>,decode<11>,decode<13>};
    constexpr U ways=funcs.size()+1;
    for(int t=-1;t<4;++t)for(U j=0;j<ways;++j){
        U mode=(id+3*(t+1)+j)%ways;
        std::memset(out.data(),0xcd,n);
        auto start=Clock::now();
        if(mode)funcs[mode-1](ahead,result);
        else check(base.a.decode(a.data(),bytes,out.data(),n,&base.opt)==int64_t(n));
        auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        check(!memcmp(out.data(),input,n));
        printf("%u,%u,%d,%u,%zu,%.3f\n",set,id,t,mode,ahead.size(),elapsed);
    }
#elif defined(CMD_SPLIT)
    for(int t=-1;t<4;++t)for(int j=0;j<2;++j){
        U mode=(id+t+j+1)%2;ticks={};
        std::memset(out.data(),0xcd,n);
        auto start=Clock::now();
        if(mode)decode<5>(ahead,result);else decode<4>(ahead,result);
        auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        check(!memcmp(out.data(),input,n));
        printf("%u,%u,%d,%u,%zu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n",set,id,t,mode,ahead.size(),
               elapsed,ticks.literals,ticks.commands,ticks.copy,ticks.transform,ticks.digest);
    }
#else
    auto timed=[&](U alt){
        std::memset(out.data(),0xcd,n);
        auto start=Clock::now();
        if(alt==2)decode<4>(ahead,result);
        else if(alt==1)decode<3>(candidate,result);
        else check(base.a.decode(a.data(),bytes,out.data(),n,&base.opt)==int64_t(n));
        auto finish=Clock::now();
        check(!memcmp(out.data(),input,n));
        return std::chrono::duration<double,std::micro>(finish-start).count();
    };
    double ms[3][3];
    for(int t=-1;t<3;++t)for(int j=0;j<3;++j){
        int k=(id+t+j+1)%3;
        auto val=timed(k);if(t>=0)ms[k][t]=val;
    }
    for(auto& row:ms)std::sort(row,row+3);
    auto reject=[&](Input data){
        try{decode<4>(data,result);}catch(const std::runtime_error&){return;}
        check(false);
    };
    ahead[1]^=1;reject(ahead);ahead[1]^=1;
    reject(Input(ahead).first(ahead.size()-1));reject(candidate);
    printf("%u,%u,%zu,%u,%zu,%zu,%zu,%zu,%.3f,%.3f,3,%.3f\n",set,id,n,tag,bytes,candidate.size(),
           std::min(bytes,candidate.size()),list.size(),ms[0][1],ms[2][1],ms[1][1]);
#endif
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=3 && ctx && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter lib(argv[2]);Context base(lib);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib.lib,name));check(f);f(4);
    }
#ifdef CMD_CHUNK
    puts("set,frame,trial,mode,alt,elapsed");
#elif defined(CMD_SPLIT)
    puts("set,frame,trial,mode,alt,elapsed,literals,commands,copy,transform,digest");
#else
    puts("set,frame,raw,tag,base,alt,best,parts,old_us,new_us,rejected,original");
#endif
    if(argc==3)visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        measure(base,U(name[1]-'0'),i,p,n);
    });
    else for(int j=3;j<argc;++j){
        std::ifstream f(fs::path(argv[j]),std::ios::binary|std::ios::ate);check(bool(f));
        size_t left=size_t(f.tellg());f.seekg(0);Bytes v(block);
        for(U i=0;left;++i){
            size_t n=std::min(left,block);check(n>=4096 && bool(f.read(v.data(),n)));
            measure(base,j-2,i,v.data(),n);left-=n;
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
