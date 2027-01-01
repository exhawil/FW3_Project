from pathlib import Path
import sys
exec(Path(__file__).with_name('prior.py').read_text())
root=Path(sys.argv[1]).resolve()
p=root/'cmd-pulse.hpp'
s=p.read_text()
at='        }else\n        for(;j+4<=n;j+=2){'
assert s.count(at)==1
s=s.replace(at,'''        }else if constexpr(requires {emit.batch;}){
            static_assert((opt&4) && !(opt&256));
            while(j+4<=n){
                const U end=std::min(emit.batch,(n-j-2)&~1u);
                for(U i=0;i<end;i+=2){
                    auto a=plan<opt>(lane[0],false),b=plan<opt>(lane[1],false);
                    U need=a.total+b.total;
                    if(need>bits.bits)return ~0u;
                    issue<opt>(i,lane[0],bits,a,emit);
                    issue<opt>(i+1,lane[1],Source{bits.data,bits.bits-a.total},b,emit);
                    bits.bits-=need;
                }
                if(!emit.drain(end))return ~0u;
                j+=end;
            }
        }else
        for(;j+4<=n;j+=2){''')
at='        for(;j<n;++j){\n            Lane& s=lane[j&1];'
assert s.count(at)==1
s=s.replace(at,'        U tail=j;\n'+at)
at='            issue<opt>(j,s,bits,a,emit);\n            bits.bits-=a.total;'
assert s.count(at)==1
s=s.replace(at,'''            if constexpr(requires {emit.batch;})issue<opt>(j-tail,s,bits,a,emit);
            else issue<opt>(j,s,bits,a,emit);
            bits.bits-=a.total;''')
s=s.replace('        return bits.bits?~0u:n;', '''        if constexpr(requires {emit.batch;})if(!emit.drain(n-tail))return ~0u;
        return bits.bits?~0u:n;''')
assert 'drain(n-tail)' in s
p.write_text(s)
p=root/'cmd-native.cpp'
s=p.read_text()
at='extern "C" size_t commandRead('
assert s.count(at)==1
s=s.replace(at,r'''static unsigned selection;
extern "C" __declspec(dllexport) void AstTrial(unsigned n){selection=n;}
struct Carry{
    spanrun::Recent<3> history;
    B* dst;size_t cap,prior;const B* lit;size_t len;Cmd* cmds;
    size_t pos=0,read=0;
    void put(U i,U l,U m,U r){cmds[i]={l,m,r};}
    template<U width>__declspec(noinline) bool flush(U count){
        size_t x=pos,y=read;
        auto win=history;
        for(auto p=cmds;p!=cmds+count;++p){
            auto [l,m,r]=*p;
            U d=win.next(r);
            auto out=dst+x;
            size_t at=x+l,after=at+m;
            if(d-1>=prior+at)return false;
            if((after+width-1<=cap)&(y+l+32<=len)&(d>=m)){
                std::memcpy(out,lit+y,32);
                for(U j=32;j<l;j+=32)std::memcpy(out+j,lit+y+j,32);
                auto q=out+l;
                for(U j=0;j<width;j+=32)std::memmove(q+j,q+j-d,32);
                for(U j=width;j<m;j+=32)std::memcpy(q+j,q+j-d,32);
            }else{
                if(y+l>len || after>cap)return false;
                if(l)std::memcpy(out,lit+y,l);
                runner::scatter(out+l,d,m);
            }
            x=after;y+=l;
        }
        pos=x;read=y;history=win;
        return true;
    }
};
struct Emitter{
    Carry& ctx;U batch;bool large;
    void operator()(U i,U l,U m,U r){ctx.put(i,l,m,r);}
    bool drain(U n){return large?ctx.flush<64>(n):ctx.flush<32>(n);}
};
static size_t streamRead(Open& w,B* dst,size_t cap,size_t prior,const B* src,U n,const B* lit,size_t len,U batch){
    if(len>cap||n<2)return runner::bad;
    Carry ctx{{},dst,cap,prior,lit,len,w.cmds};
    U expected=src[0]+256*src[1];
    U count=w.model.read<CMD_PULSE>(src,n,Emitter{ctx,batch,(cap-len)>W(expected)*21});
    if(count>maxCmd || count!=expected || ctx.pos+len-ctx.read>cap)return runner::bad;
    if(ctx.read<len)std::memcpy(dst+ctx.pos,lit+ctx.read,len-ctx.read);
    return ctx.pos+len-ctx.read;
}
'''+at)
key='    auto& w=*::new(static_cast<void*>(scratch+prefix)) Open;'
assert s.count(key)==1
p.write_text(s.replace(key,key+'''
    if(selection>0 && selection<=8)return streamRead(w,dst,cap,prior,src,U(size),lit,len,16u<<selection);'''))
