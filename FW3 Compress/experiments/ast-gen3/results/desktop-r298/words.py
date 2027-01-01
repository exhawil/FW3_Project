from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
base=lab.parent/'desktop-r278'
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(base/'reference.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
patch('plan.hpp','DiffMap=12','DiffMap=12,WordPair=13')
patch('route-run.hpp','    bool predict=false;', '    bool predict=false;\n    unsigned word=0;')
patch('engine.hpp','type==DiffMap)','type==DiffMap || type==WordPair)')
patch('engine.hpp','struct Record{',(lab/'words.hpp').read_text()+'\nstruct Record{')
patch('engine.hpp','        if(base.api.predict && rgb::eligible(x)){','''        if(base.api.word){
            if(auto phase=words::choose(x)){
                auto mode=base.api.word;
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                auto scratch=residualBytes.get();
                if(auto len=words::split(x,scratch,phase==2,mode)){
                    auto expanded=mode==3?n/2:len;
                    auto extra=len-expanded;
                    auto z=base.pack({scratch,expanded},out);
                    if(z && z+extra+18<n){
                        if(extra)std::memcpy(out.data()+z,scratch+expanded,extra);
                        auto meta=out.data()+z+extra;
                        put(meta,hash(x));put(meta+8,U(expanded));put(meta+12,U(z));
                        meta[16]=B(mode+8*(phase==2));meta[17]=n%2?x.back():0;
                        return finish(WordPair,z+extra+18);
                    }
                }
            }
        }
        if(base.api.predict && rgb::eligible(x)){''')
patch('engine.hpp','        if(kind==DiffMap){','''        if(kind==WordPair){
            need(n>=262144 && s.size()>=29 && s.size()<n);
            auto meta=s.last(18);s=s.first(s.size()-18);
            auto len=load(meta.data()+8),z=load(meta.data()+12);
            U mode=meta[16]&7;bool flip=(meta[16]&8)!=0;
            need(meta[16]<16 && mode>=1 && mode<=4 && z>=11 && z<=s.size());
            need(len>=n/2 && len<=n/2*2 && (mode==3?len==n/2:z==s.size()));
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            base.unpack(s.first(z),{residualBytes.get(),len});
            View data{residualBytes.get(),len};
            if(mode==4)words::merge(data,{},y,flip,mode);
            else words::merge(data.first(n/2),mode==3?s.subspan(z):data.subspan(n/2),y,flip,mode);
            if(n%2)y.back()=meta[17];else need(meta[17]==0);
            need(hash(y)==key(meta.data()));return;
        }
        if(kind==DiffMap){''')
s=(dst/'reference.cpp').read_text()
s=s.replace('    if(dir==L"wow"',(lab/'sources.inc').read_text()+'\n    if(dir==L"wow"')
s=s.replace('need(arm<=1);','need(arm<=4);api.predict=true;api.word=arm;')
s=s.replace('arm && depth==4','depth==4')
s=s[:s.index('        if(expected.empty())')]+s[s.index('        std::fill(result.begin()'):]
(dst/'words.cpp').write_text(s)
