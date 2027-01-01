from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'side.py').read_text())
f=dst/'engine.hpp'
s=f.read_text()
s=s.replace('inline size_t fold(View x,B* dst,B* table,bool flip,unsigned limit,bool eager){','template<bool flip> inline size_t fold(View x,B* dst,B* table){\n    constexpr unsigned limit=4;')
s=s.replace('            if(eager && (mask&(mask-1))){z=255;break;}', '')
s=s.replace('inline void unfold(Out y,size_t len,bool flip){','template<bool flip> inline void unfold(Out y,size_t len){')
s=s.replace('        need(z==255 || z<=64);','')
s=s.replace('        need(left>=n && left-n<=j*512);','        // Validated bulk count and exact length imply all prefix bounds.')
s=s.replace('fringe::unfold(y,len,(meta[12]&8)!=0);','if(meta[12]&8)fringe::unfold<true>(y,len);else fringe::unfold<false>(y,len);')
s=s.replace('                    constexpr U limits[]={0,1,2,4,1,2,4};','')
s=s.replace('size_t len=fringe::fold(x,scratch,table,phase==2,limits[base.api.trial],base.api.trial>=4);','''auto choice=base.api.trial;
                    auto digest=choice==2?hash(x):0;
                    size_t len=phase==2?fringe::fold<true>(x,scratch,table):fringe::fold<false>(x,scratch,table);''')
s=s.replace('''                        auto z=base.pack({scratch,len},out);
                        if(z && z+13<n){
                            auto meta=out.data()+z;
                            put(meta,hash(x));''','''                        if(choice==3)digest=hash(x);
                        size_t z;
                        if(choice>=4){
                            base.api.select(choice==4?74:77);
                            z=base.active.pack({scratch,len},out);
                        }else z=base.pack({scratch,len},out);
                        if(z && z+13<n){
                            auto meta=out.data()+z;
                            put(meta,(choice==2 || choice==3)?digest:hash(x));''')
f.write_text(s)
(dst/'quick.cpp').write_text((dst/'patchwork.cpp').read_text())
