from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'suite.py').read_text())
for name in ('plan.hpp','engine.hpp'):
    (dst/name).write_text((lab.parents[3]/'AST/Gen3/stream'/name).read_text())
patch('plan.hpp','Bundle,Short','Bundle,Short,DiffMap=12')
patch('engine.hpp','type<=Short','(type<=Short || type==DiffMap)')
patch('engine.hpp','struct Record{',(lab/'predict.hpp').read_text()+'''
inline bool enableTest;
struct Record{''')
patch('engine.hpp','        if(n>=131072){\n            size_t z=0;', '''        if(enableTest && rgb::eligible(x)){
            // Output upper bound per 4096 bytes is 3468 plus eight bytes
            // of scratch slack. The encoder always receives the full room.
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            if(auto len=diffmap::compact(x,scratch)){
                size_t z=len;
                bool use=len>=131072;
                if(use)z=base.pack({scratch,len},out);
                if(z>=len){use=false;z=len;std::memcpy(out.data(),scratch,len);}
                need(z && z+13<n);
                put(out.data()+z,hash(x));put(out.data()+z+8,U(use?len:0));
                out[z+12]=x[3];return finish(DiffMap,z+13);
            }
        }
        if(n>=131072){
            size_t z=0;''')
patch('engine.hpp','        const auto original=key(s.data());','''        if(kind==DiffMap){
            need(n>=262144 && !(n&4095) && s.size()>=17 && s.size()<n);
            auto meta=s.last(13);auto sz=load(meta.data()+8);auto alpha=meta[12];
            need(alpha==0 || alpha==255);
            s=s.first(s.size()-13);
            size_t limit=3468*(n/4096);
            if(sz){
                need(sz>=131072 && sz<=limit && s.size()>=11 && s.size()<sz);
                if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
                base.unpack(s,{residualBytes.get(),sz});
                s={residualBytes.get(),sz};
            }else need(s.size()<=limit);
            diffmap::restore(s,y,alpha);need(hash(y)==key(meta.data()));return;
        }
        const auto original=key(s.data());''')
s=(dst/'suite.cpp').read_text().replace('need(arm<=4);rgb::trial=arm;','need(arm<=1);enableTest=arm!=0;')
(dst/'select.cpp').write_text(s)
(lab/'select.ps1').write_text((lab/'maps.ps1').read_text().replace('maps.cpp','select.cpp').replace('maps.exe','select.exe'))
