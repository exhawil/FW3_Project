from pathlib import Path
import sys
p=Path(sys.argv[1])
def patch(name,subs):
    f=p/name
    s=f.read_text()
    for a,b in subs:
        assert s.count(a)==1,a
        s=s.replace(a,b)
    f.write_bytes(s.encode())
patch('ticket.hpp', [('    U count=L+P+width;', '''    static_assert(tier::selected==10 && tier::Layout<10>::zero.bits[15]==0);
    if((m<16)&(rank<=2))m=(m+2)&15;
    U count=L+P+width;''')])
patch('cmd-native.cpp',[
    ('        return finishTape(dst,cap);','''        auto out=finishTape(dst,cap);
        if(out>=cap)return size_t(-1);
        dst[out]=1;
        return out+1;'''),
    ('    if(z>cap)return size_t(-1);','    if(z>=cap)return size_t(-1);'),
    ('    if(buf!=dst)std::memcpy(dst,buf,z);\n    return z;','''    if(buf!=dst)std::memcpy(dst,buf,z);
    dst[z]=0;
    return z+1;'''),
    ('static U readOnly(Open& w,const B* p,U n){','static U readOnly(Open& w,const B* p,U n,bool shifted){'),
    ('w.cmds[i]={l,m,r};','''if(shifted & (m>=3) & (m<19) & (r<=2))m=3+((m-3+14)&15);
        w.cmds[i]={l,m,r};'''),
    ('    if(size>maxWire || len>131072','''    if(!src || size<3 || size>maxWire+1 || src[size-1]>1)return size_t(-1);
    bool shifted=src[--size]!=0;
    if(size>maxWire || len>131072'''),
    ('readOnly<READER_FIXED>(w,src,U(size))','readOnly<READER_FIXED>(w,src,U(size),shifted)')])
