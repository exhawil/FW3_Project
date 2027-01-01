#include "cmd-weave.hpp"
using namespace streamlab;
static Weave<2,false> model;
static B tmp[maxWire];
static Entry work[maxCmd];
static void enable(Adapter& a){
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);f(4);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);enable(a);enable(b);
    Context src(a),dst(b);Bytes old(capacity),alt(capacity),out(block);
#ifdef CMD_DELTA
    puts("set,frame,part,refkind,trialkind,refbytes,trialbytes,same");
#else
    puts("set,frame,base,tag,trial,newtag,expected,identical,parts,commands");
#endif
    visitFrames(argv[1],[&](const char* name,U i,char* p,size_t n){
        auto x=src.pack(p,n,old.data());
        src.restore(old.data(),x,p,out.data(),n);
        auto y=dst.pack(p,n,alt.data());
        auto k=9+(Byte(old[0])==243?(n+131071)/131072:0);
        U tag=Byte(old[k]),code=Byte(alt[k]);
        if(b.decode(alt.data(),y,out.data(),n,&dst.opt)!=int64_t(n) || memcmp(p,out.data(),n)){
            fprintf(stderr,"restore %s %u %u %u %zu %zu\n",name,i,tag,code,x,y);check(false);
        }
        Input base{(const B*)old.data(),x};
        auto list=parts(base,n);
        std::vector<B> ref;ref.reserve(x+2048);
        auto add=[&](Input data){ref.insert(ref.end(),data.begin(),data.end());};
        U cmds=0;
#ifdef CMD_LADDER
        constexpr U firstTag=236;
static_assert(CMD_LADDER==11 && CMD_TIER==10 && CMD_FOLD==3);
#elif defined(CMD_TIER) && CMD_TIER
        constexpr U firstTag=234;
static_assert(CMD_TIER==10 && CMD_FOLD==3);
#elif defined(CMD_FOLD) && CMD_FOLD>1
        constexpr U firstTag=232;
static_assert(CMD_FOLD==3);
#elif defined(CMD_ECHO_GATE)
        constexpr U firstTag=230;
#elif defined(CMD_ECHO)
        constexpr U firstTag=228;
#elif defined(CMD_PEAK)
        constexpr U firstTag=226;
#else
        constexpr U firstTag=224;
#endif
        if(code==firstTag || code==firstTag+1){
            check((tag==218 && code==firstTag) || (tag==175 && code==firstTag+1));
            add(take(base,k+1));ref.back()=B(code);
            size_t h=0,crc=0;
            auto dc=beginBudget(base.data(),base.size(),&h,&crc);check(dc && !crc);endBudget(dc);
            add(take(base,h));size_t j=0;
            for(bool last=false;!last;){
                auto head=take(base,3);
                U marker=wide::load24(head.data()),kind=(marker>>1)&3;
                last=marker&1;
                auto body=take(base,kind==1?1:marker>>3);
                if(kind!=2){add(head);add(body);continue;}
                check(j<list.size());
                auto& part=list[j++];cmds+=U(part.cmd.size());
                auto len=body.size()-part.src.size();
#ifdef CMD_ECHO_GATE
                auto z=model.selected(tmp,work,part.cmd.data(),U(part.cmd.size()));
#elif defined(CMD_ECHO)
                auto z=model.write<CMD_ECHO>(tmp,work,part.cmd.data(),U(part.cmd.size()));
#else
                auto z=model.write(tmp,work,part.cmd.data(),U(part.cmd.size()));
#endif
                B m[3];wide::store24(m,U((len+z)<<3)|(marker&7));
                add(m);add(body.first(len));add({tmp,z});
            }
            check(j==list.size());add(base);
        }else{check(code==tag);add(base);check(ref.size()==y && !memcmp(ref.data(),alt.data(),y));}
        alt[1]^=1;check(!b.decode(alt.data(),y,out.data(),n,&dst.opt));alt[1]^=1;
        check(!b.decode(alt.data(),y-1,out.data(),n,&dst.opt));
        bool same=ref.size()==y && !memcmp(ref.data(),alt.data(),y);
#ifdef CMD_DELTA
        if(same)return;
        auto payload=[&](Input data){
            check(take(data,k+1).back()==224);
            size_t h=0,crc=0;
            auto dc=beginBudget(data.data(),data.size(),&h,&crc);
            check(dc && !crc);endBudget(dc);take(data,h);return data;
        };
        Input l=payload(ref),r=payload({(const B*)alt.data(),y});
        for(U j=0;;++j){
            U u=U(peek(take(l,3),3)),v=U(peek(take(r,3),3));
            U a=(u>>1)&3,b=(v>>1)&3;
            auto p=take(l,a==1?1:u>>3),q=take(r,b==1?1:v>>3);
            check((u&1)==(v&1));
            printf("%c,%u,%u,%u,%u,%zu,%zu,%d\n",name[1],i,j,a,b,p.size(),q.size(),
                   int(u==v && !memcmp(p.data(),q.data(),p.size())));
            if(u&1)break;
        }
        check(l.size()==128 && r.size()==128);
        printf("%c,%u,65535,4,4,128,128,%d\n",name[1],i,int(!memcmp(l.data(),r.data(),128)));
#else
        printf("%c,%u,%zu,%u,%zu,%u,%zu,%d,%zu,%u\n",name[1],i,x,tag,y,code,ref.size(),int(same),list.size(),cmds);
#endif
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
