from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'words.py').read_text())
patch('plan.hpp','WordPair=13','Shrink=14')
patch('engine.hpp','type==WordPair','type==Shrink')
f=dst/'engine.hpp'
s=f.read_text()
s=s[:s.index('inline size_t split(View x,')]+ '}\n'+(lab/'slab.hpp').read_text()+'\n'+s[s.index('struct Record{'):]
s=s[:s.index('        if(base.api.word){')]+'''        if(base.api.word){
            if(auto phase=words::choose(x)){
                U mode=base.api.word;
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                auto scratch=residualBytes.get();
                auto count=(n/(64u<<mode)+7)/8;
                B flags[frame/128/8];
                auto compact=mode==1?slab::fold<128>:mode==2?slab::fold<256>:mode==3?slab::fold<512>:slab::fold<1024>;
                auto len=compact(x,scratch,flags,phase==2);
                if(len+count<n*7/8){
                    auto z=base.pack({scratch,len},out);
                    if(z && z+count+13<n){
                        std::memcpy(out.data()+z,flags,count);
                        auto meta=out.data()+z+count;
                        put(meta,hash(x));put(meta+8,U(len));meta[12]=B(mode+8*(phase==2));
                        return finish(Shrink,z+count+13);
                    }
                }
            }
        }
'''+s[s.index('        if(base.api.predict && rgb::eligible(x)){'):]
s=s[:s.index('        if(kind==WordPair){')]+'''        if(kind==Shrink){
            need(n>=262144 && s.size()>=24 && s.size()<n);
            auto meta=s.last(13);s=s.first(s.size()-13);
            U len=load(meta.data()+8),mode=meta[12]&7;
            need(meta[12]<16 && mode>=1 && mode<=4 && len>=n/2 && len<n);
            auto count=(n/(64u<<mode)+7)/8;
            need(s.size()>=count+11);
            auto flags=s.last(count);
            base.unpack(s.first(s.size()-count),y.first(len));
            auto expand=mode==1?slab::unfold<128>:mode==2?slab::unfold<256>:mode==3?slab::unfold<512>:slab::unfold<1024>;
            expand(y,len,flags,(meta[12]&8)!=0);
            need(hash(y)==key(meta.data()));return;
        }
'''+s[s.index('        if(kind==DiffMap){'):]
f.write_text(s)
(dst/'slab.cpp').write_text((dst/'words.cpp').read_text())
