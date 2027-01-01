from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'extra.py').read_text())
patch('route-run.hpp','bool fringe=false;', 'bool fringe=false;\n    bool omit=false;')
patch('engine.hpp','template<bool flip> inline void unfold(Out y,size_t len,uint64_t expected){','template<bool flip,bool empty=false> inline void unfold(Out y,size_t len,uint64_t expected){')
patch('engine.hpp','    auto aux=begin;', '    auto aux=begin;')
patch('engine.hpp','    for(size_t j=0;j<count;j++){\n        auto z=*aux++;','    if constexpr(!empty)for(size_t j=0;j<count;j++){\n        auto z=*aux++;')
patch('engine.hpp','    B table[frame/512*9];','    B table[empty?1:frame/512*9];')
patch('engine.hpp','        unsigned z=*saved++;', '        unsigned z=empty?0:*saved++;')
patch('engine.hpp','''                        size_t z=base.pack({scratch+offset,len},out);''','''                        // Raw slots add 256 and exceptions add two to this lower bound.
                        bool empty=base.api.omit && len==257*(n/512)+n%512;
                        if(empty){len-=n/512;offset+=n/512;}
                        size_t z=base.pack({scratch+offset,len},out);''')
patch('engine.hpp','meta[12]=B(6+8*(phase==2));','meta[12]=B(6+empty+8*(phase==2));')
patch('engine.hpp','            if(mode==6){','''            if(mode==7){
                need(meta[12]<16 && len==256*(n/512)+n%512);
                base.unpack(s,y.last(len));
                if(meta[12]&8)fringe::unfold<true,true>(y,len,key(meta.data()));
                else fringe::unfold<false,true>(y,len,key(meta.data()));
                return;
            }
            if(mode==6){''')
s=(dst/'extra.cpp').read_text().replace('need(arm<=1);api.predict=api.word=true;api.fringe=arm!=0;', 'need(arm<=2);api.predict=api.word=true;api.fringe=arm!=0;api.omit=arm==2;')
(dst/'empty.cpp').write_text(s)
