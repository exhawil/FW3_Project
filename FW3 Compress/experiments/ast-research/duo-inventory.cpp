// Existing DUO 214 frames only. Inspect all sections including raw fallback.
#include "budget-parse.hpp"
#ifdef WIDE_BENCH
#include "wide-bench.hpp"
#endif
using namespace wire;
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    Adapter lib(argv[2]);Context ctx(lib);
    auto train=(void(*)(unsigned))GetProcAddress(lib.lib,"setDuo");
    check(train!=nullptr);train(2);
    Bytes packet(capacity),out(block);
    std::vector<Byte> tok(131072),side(131072);
#ifdef WIDE_BENCH
    check(SetProcessAffinityMask(GetCurrentProcess(),1));
    puts("frame,part,raw,packed,trial,mode,us");
#else
    puts("frame,raw,packed,tag,part,type,wire,tokens,tbytes,escapes,ebytes,pairs,literals,commands,tail");
#endif
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]!='2')return;
        size_t bytes=ctx.pack(p,n,packet.data());
        ctx.restore(packet.data(),bytes,p,out.data(),n);
        Input all{(const Byte*)packet.data(),bytes};
        auto head=10+(all[0]==243?(n+131071)/131072:0);
        check(all[head-1]==214);
        auto dict=all.last(193);
        bool pair[256]{};
        for(unsigned j=0;j<64;++j){
            Byte id=dict[1+3*j];check(id!=dict[0] && !pair[id]);pair[id]=true;
        }
        auto data=all.subspan(head,bytes-head-193);size_t h=0,crc=0;
        auto dc=beginBudget(data.data(),data.size(),&h,&crc);check(dc && !crc);endBudget(dc);
        take(data,h);
        unsigned part=0;
        for(bool last=false;!last;){
            auto code=peek(take(data,3),3);
            unsigned kind=unsigned((code>>1)&3);
            check(kind<3);last=code&1;
            auto size=kind==1?1:code>>3;
            auto body=take(data,size);
            size_t main=0,mt=0,ex=0,et=0,match=0,tail=0,commands=0;
            if(kind==2){
                auto section=[&](auto& dest,size_t& raw,size_t& wire){
                    raw=peek(take(body,3),3);wire=peek(take(body,3),3);
                    check(raw<=dest.size() && wire<=raw);
                    auto src=take(body,wire);
                    check(budgetOpen(dest.data(),raw,src.data(),wire)==raw);
                };
                section(tok,main,mt);section(side,ex,et);
                size_t used=0;
                for(size_t j=0;j<main;++j){used+=tok[j]==dict[0];match+=pair[tok[j]];}
                check(used==ex && main+match<=131072);
                commands=body.size();check(commands);
                if(mt!=main && mt>1){
                    size_t seg=(main+3)/4;
                    check(main>=seg*3);tail=4*seg-main;
                }
            }
#ifdef WIDE_BENCH
            if(kind==2)measure(i,part,dict,Input(tok).first(main),Input(side).first(ex));
#else
            printf("%u,%zu,%zu,%u,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",
                   i,n,bytes,all[0],part,kind,size+3+(part?0:head+h+193),main,mt,ex,et,match,main+match,commands,tail);
#endif
            ++part;
        }
        check(data.empty());
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
