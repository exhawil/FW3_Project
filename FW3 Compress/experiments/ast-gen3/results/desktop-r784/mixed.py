from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
exec((lab/'simple.py').read_text())
exec((lab/'batch.py').read_text().replace("exec(Path(__file__).with_name('prior.py').read_text())",""))
s=p.read_text()
a=s.index('static unsigned selection;')
b=s.index('struct Carry{',a)
s=s[:a]+'''static thread_local bool grouped;
extern "C" bool commandGrouping(bool enabled){
    bool old=grouped;grouped=enabled;return old;
}
'''+s[b:]
s=s.replace('if(selection>0 && selection<=8)return streamRead(w,dst,cap,prior,src,U(size),lit,len,16u<<selection);','if(grouped)return streamRead(w,dst,cap,prior,src,U(size),lit,len,32);')
assert 'if(selection' not in s and 'AstTrial' not in s and 'if(grouped)' in s
p.write_text(s)
p=root/'../../src/ast/duo-api.cpp'
p.write_text(p.read_text()+'''
extern "C" bool commandGrouping(bool);
extern "C" FWEXPORT size_t AstUnpackParallel(char* p,const Byte* src,size_t n,Byte* dest,size_t cap) noexcept {
    const bool old=commandGrouping(true);
    auto result=AstUnpack(p,src,n,dest,cap);
    commandGrouping(old);
    return result;
}
''')
