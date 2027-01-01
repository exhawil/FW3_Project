#include "cmd-weave.hpp"
#include "pulse-meta.hpp"
using namespace streamlab;
static Weave<2,false> writer;
static B encoded[maxWire],trial[maxWire],back[maxWire];
static Entry tmp[maxCmd];
struct Models{
    U ll[36],ml[2][53],off[4][23];
};
static Models original,checked;
struct Stats{W bits=0,packed=0,enc=0,dec=0;U changed=0;};
static Source source(const B* p,U bytes){
    check(bytes>8 && p[bytes-1]);
    return {p+8,(bytes-9)*8u+std::bit_width(p[bytes-1])-1};
}
template<U mode>static U put(B* p,U raw,const Models& m){
    std::memcpy(p,encoded,8+raw/8);
    Stack out{p+8,raw/8,raw&7,encoded[8+raw/8]&((1u<<(raw&7))-1)};
    meta::encode<mode,36>(out,m.ll);
    for(auto& t:m.ml)meta::encode<mode,53>(out,t);
    for(auto& t:m.off)meta::encode<mode,23>(out,t);
    return out.finish()+8;
}
template<U mode>static bool get(Source& src,Models& m){
    for(U i=4;i-->0;)if(!meta::decode<mode,23>(src,m.off[i]))return false;
    for(U i=2;i-->0;)if(!meta::decode<mode,53>(src,m.ml[i]))return false;
    return meta::decode<mode,36>(src,m.ll);
}
template<U mode>static void test(U raw,U bytes,Stats& t){
    auto begin=Clock::now();
    U z=put<mode>(trial,raw,original);
    auto mid=Clock::now();
    auto input=source(trial,z);
    U start=input.bits;
    bool ok=get<mode>(input,checked);
    auto end=Clock::now();
    check(ok && input.bits==raw && !memcmp(&original,&checked,sizeof(Models)));
    if constexpr(!mode)check(z==bytes && !memcmp(encoded,trial,z));
    // Rebuild every original packet from the candidate's payload and
    // decoded counts, including the original stop bit and alignment.
    check(!memcmp(trial,encoded,8+raw/8));
    check(!((trial[8+raw/8]^encoded[8+raw/8])&((1u<<(raw&7))-1)));
    U b=put<0>(back,raw,checked);
    check(b==bytes && !memcmp(back,encoded,b));
    t.bits+=start-raw;t.packed+=z;t.changed+=z<bytes;
    t.enc+=std::chrono::duration_cast<std::chrono::nanoseconds>(mid-begin).count();
    t.dec+=std::chrono::duration_cast<std::chrono::nanoseconds>(end-mid).count();
}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,parts,bytes,bits,smaller,enc,dec");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        constexpr auto fn=std::array{test<0>,test<1>,test<2>,test<3>,test<4>,test<5>,test<6>,test<7>};
        Stats stat[fn.size()]{};U k=i;
        for(auto& p:all){
            U z=writer.write(encoded,tmp,p.cmd.data(),U(p.cmd.size()));
            check(z<=maxWire);
            if(p.cmd.empty()){for(auto& t:stat)t.packed+=z;continue;}
            auto src=source(encoded,z);
            check(get<0>(src,original));
            for(U j=0;j<fn.size();++j){
                U v=(k+j)%fn.size();
                fn[v](src.bits,z,stat[v]);
            }
            ++k;
        }
        for(U j=0;j<fn.size();++j){
            auto t=stat[j];
            printf("%u,%u,%u,%zu,%llu,%llu,%u,%llu,%llu\n",s,i,j,all.size(),t.packed,t.bits,t.changed,t.enc,t.dec);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
