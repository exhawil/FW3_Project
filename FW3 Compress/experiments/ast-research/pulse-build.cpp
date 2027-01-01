#include "cmd-weave.hpp"
#include "pulse-order.hpp"
using namespace streamlab;
static Weave<2,false> codec;
static Entry tmp[maxCmd];
static B wireBuf[maxWire];
using Map=std::array<uint16_t,256>;
static Map maps[7],expected[7];
template<U opt,U k>inline void rebuild(Map& dst,const State<8,4>& t){
    U head=0;
    B labels[256];U offsets[k];
    for(U i=0;i<k;++i){
        U n=t.count[i];
        if(!n)continue;
        if constexpr(opt==0){
            offsets[i]=head;
            for(U j=0;j<n;++j)labels[order::reverse(head++)]=B(i);
        }else{
            if constexpr(opt&8){
                // An aligned dyadic input interval becomes an arithmetic
                // progression when the eight position bits are reversed.
                if(!((n|head)&(n-1))){
                    U step=256>>std::countr_zero(n),first=256+order::reverse(head);
                    for(U j=0;j<n;++j)dst[head+j]=uint16_t(first+step*j);
                    head+=n;continue;
                }
            }
            order::enumerate<opt&7>(head,n,[&](U rank,U slot){
                dst[head+rank]=uint16_t(256+slot);
            });
            head+=n;
        }
    }
    if constexpr(opt==0)for(U j=0;j<256;++j)dst[offsets[labels[j]]++]=uint16_t(256+j);
}
template<U opt>static void run(){
    rebuild<opt,36>(maps[0],codec.ll);
    for(U i=0;i<2;++i)rebuild<opt,53>(maps[1+i],codec.ml[i]);
    for(U i=0;i<4;++i)rebuild<opt,23>(maps[3+i],codec.off[i]);
}
int wmain(int argc,wchar_t** argv)try{
    puts("set,frame,mode,sections,repeats,ns");
    each(argc,argv,[](U s,U i,size_t,size_t,const auto& all){
        constexpr auto methods=std::array{run<0>,run<1>,run<2>,run<4>,run<5>,run<8>,run<12>};
        constexpr U count=U(methods.size()),repeats=8;
        W times[count]{};U n=0;
        for(auto& p:all){
            if(p.cmd.empty())continue;
            check(codec.write(wireBuf,tmp,p.cmd.data(),U(p.cmd.size()))<=maxWire);
            auto save=[](U k,const auto& t){std::copy_n(t.enc.index,256,expected[k].data());};
            save(0,codec.ll);
            for(U j=0;j<2;++j)save(1+j,codec.ml[j]);
            for(U j=0;j<4;++j)save(3+j,codec.off[j]);
            for(U j=0;j<count;++j){
                U opt=(j+i+n)%count;
                std::memset(maps,0,sizeof(maps));
                auto fn=methods[opt];
                auto start=Clock::now();
                for(U z=0;z<repeats;++z)fn();
                auto stop=Clock::now();
                times[opt]+=std::chrono::duration_cast<std::chrono::nanoseconds>(stop-start).count();
                check(!memcmp(expected,maps,sizeof(maps)));
            }
            ++n;
        }
        for(U j=0;j<count;++j)printf("%u,%u,%u,%u,%u,%llu\n",s,i,j,n,repeats,times[j]);
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
