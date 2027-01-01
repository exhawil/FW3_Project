from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'quick.py').read_text())
f=dst/'engine.hpp'
s=f.read_text()
s=s[:s.index('template<bool flip> inline void unfold')]+(lab/'forward.inc').read_text()+s[s.index('}\n\nnamespace slab {'):]
s=s.replace('template<bool flip> inline size_t fold(View x,B* dst,B* table){','template<bool flip> inline size_t fold(View x,B* dst,B* table,size_t& offset){')
s=s.replace('        auto p=x.data()+j*512;', '        if(size_t(out-dst)+512>frame-count*9)return 0;\n        auto p=x.data()+j*512;')
s=s.replace('sidecar[2*z]=B(pos);sidecar[2*z+1]', 'sidecar[2*z+1]=B(pos);sidecar[2*z+2]')
s=s.replace('''        if(z==255){std::memcpy(out,p,512);out+=512;}
        else sidecar+=2*z,out+=256;
        *sidecar++=B(z);''','''        *sidecar++=B(z);
        if(z==255){std::memcpy(out,p,512);out+=512;}
        else sidecar+=2*z,out+=256;''')
s=s.replace('    if(tail)std::memcpy(out,x.data()+count*512,tail);','    if(size_t(out-dst)+tail>frame-count*9)return 0;\n    if(tail)std::memcpy(out,x.data()+count*512,tail);',1)
s=s.replace('    std::memcpy(dst+n,table,size_t(sidecar-table));','    offset=count*9-size_t(sidecar-table);\n    std::memmove(table+offset,table,size_t(sidecar-table));')
s=s[:s.index('                    B table[frame/512*9];')]+'''                    size_t offset=0;
                    auto digest=hash(x);
                    auto dst=scratch+9*(n/512);
                    size_t len=phase==2?fringe::fold<true>(x,dst,scratch,offset):fringe::fold<false>(x,dst,scratch,offset);
                    if(len){
                        size_t z=base.pack({scratch+offset,len},out);
                        if(z && z+13<n){
                            auto meta=out.data()+z;
                            put(meta,digest);put(meta+8,U(len));meta[12]=B(6+8*(phase==2));
'''+s[s.index('                            return finish(Shrink,z+13);'):]
s=s[:s.index('            if(mode==5){')]+'''            if(mode==6){
                need(meta[12]<16 && len>=n/2 && len<n*7/8);
                base.unpack(s,y.last(len));
                if(meta[12]&8)fringe::unfold<true>(y,len,key(meta.data()),base.api.trial);
                else fringe::unfold<false>(y,len,key(meta.data()),base.api.trial);
                return;
            }
'''+s[s.index('            need(meta[12]<16 && mode==3'):]
f.write_text(s)
(dst/'forward.cpp').write_text((dst/'quick.cpp').read_text().replace('api.trial=arm;', 'api.trial=reader.trial=arm;'))
