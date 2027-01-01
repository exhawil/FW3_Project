from pathlib import Path
import sys
root=Path(sys.argv[1])
f=root/'scout.inc'
s=f.read_text()
a='''    auto attempt=[&]<bool initial,bool select>(const BYTE* p){'''
b='''    static_assert((route&7)==3);
    bool issued;
    auto attempt=[&]<bool initial,bool select>(const BYTE* p){
        issued=false;'''
assert s.count(a)==1
s=s.replace(a,b)
a='''            start=q;
#ifdef MISS_AUDIT'''
b='''            start=q;
            if(distance==localRoute.state.a){
                localRoute.emit(tape,seq,anchor,end,U32(start-anchor),localRoute.state.a,U32(stop-start));
                issued=true;
            }
#ifdef MISS_AUDIT'''
assert s.count(a)==1
s=s.replace(a,b)
a='        localRoute.emit(tape,seq,anchor,end,U32(start-anchor),distance,U32(stop-start));'
assert s.count(a)==1
f.write_bytes(s.replace(a,'        if(!issued)'+a.strip()).encode())
