from pathlib import Path
import sys
exec(Path(__file__).with_name('prior.py').read_text())
root=Path(sys.argv[1]).resolve()
p=root/'range-rank.hpp'
s=p.read_text().replace('template<U mode>struct Fast{','template<U mode,class Item=Cmd>struct Fast{')
s=s.replace('Cmd* cmds,U count','Item* cmds,U count').replace('auto [l,m,r]=*p;', 'auto [l,m,r]=Cmd(*p);')
assert s.count('Item* cmds')==2
p.write_text(s)
p=root/'cmd-native.cpp'
s=p.read_text()
at='extern "C" size_t commandRead('
assert s.count(at)==1
s=s.replace(at,r'''static unsigned selection;
extern "C" __declspec(dllexport) void AstTrial(unsigned n){selection=n;}
template<U kind>struct Word{
    W bits;
    void put(U l,U m,U r,U& fail){
        fail|=((l|m)>>20)|(r>>24);
        if constexpr(kind==1)bits=l|(W(m)<<20)|(W(r)<<40);
        if constexpr(kind==2)bits=r|(W(l)<<24)|(W(m)<<44);
        if constexpr(kind==3)bits=l|(W(r)<<20)|(W(m)<<44);
    }
    operator Cmd()const{
        if constexpr(kind==1)return {U(bits)&0xfffff,U(bits>>20)&0xfffff,U(bits>>40)};
        if constexpr(kind==2)return {U(bits>>24)&0xfffff,U(bits>>44),U(bits)&0xffffff};
        return {U(bits)&0xfffff,U(bits>>44),U(bits>>20)&0xffffff};
    }
};
template<U kind>struct Split{
    U a,b,c;
    void put(U l,U m,U r,U&){
        if constexpr(kind==4){a=r;b=l;c=m;}
        if constexpr(kind==5){a=l;b=r;c=m;}
        if constexpr(kind==6){a=l;b=l+m;c=r;}
        if constexpr(kind==7){a=l;b=m;c=r;}
        if constexpr(kind==8){a=r;b=l+m;c=l;}
    }
    operator Cmd()const{
        if constexpr(kind==4)return {b,c,a};
        if constexpr(kind==5)return {a,c,b};
        if constexpr(kind==6)return {a,b-a,c};
        if constexpr(kind==8)return {c,b-c,a};
        return {a,b,c};
    }
};
template<U k>using Record=std::conditional_t<(k<4),Word<k>,Split<k>>;
template<U k>struct Local {Pulse model;Record<k> cmds[maxCmd];};
template<U k>__declspec(noinline) static U fill(Local<k>& w,const B* src,U size){
    U fail=0;
    auto n=w.model.template read<CMD_PULSE>(src,size,[&](U i,U l,U m,U r){w.cmds[i].put(l,m,r,fail);});
    return fail?~0u:n;
}
template<U k>static size_t trialRead(B* dst,size_t cap,size_t prior,const B* src,U n,const B* lit,size_t len){
    static_assert(sizeof(Local<k>)<=sizeof(Open) && alignof(Local<k>)<=64);
    auto& w=*::new(static_cast<void*>(scratch+prefix)) Local<k>;
    U count=fill<k>(w,src,n);
    if(count>maxCmd)return size_t(-1);
    return spanrun::Fast<CMD_SPAN,Record<k>>{}.finish(dst,cap,prior,lit,len,w.cmds,count);
}
'''+at)
key='    auto& w=*::new(static_cast<void*>(scratch+prefix)) Open;'
assert s.count(key)==1
p.write_text(s.replace(key,'''#define STEP784(i) case i:return trialRead<i>(dst,cap,prior,src,U(size),lit,len)
    switch(selection){
        STEP784(1);STEP784(2);STEP784(3);STEP784(4);
        STEP784(5);STEP784(6);STEP784(7);STEP784(8);
    }
#undef STEP784
'''+key))
