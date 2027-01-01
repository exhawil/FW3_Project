from pathlib import Path
import sys,shutil
base,out,mode=Path(sys.argv[1]),Path(sys.argv[2]),int(sys.argv[3])
out.mkdir(exist_ok=False)
shutil.copytree(base/'stream',out/'stream')
shutil.copyfile(base/'stream.cpp',out/'stream.cpp')
def edit(file,old,new):
 p=out/file
 s=p.read_text(encoding='utf8')
 assert old in s,old
 p.write_text(s.replace(old,new),encoding='utf8')
if mode==127:sys.exit()
def h(f,a,b):edit('stream/'+f+'.hpp',a,b)
h('plan','Direct,Linked,Bundle};','''Direct,Linked,Bundle,Short};
inline bool linkedKind(B kind){return kind==Linked || kind==Bundle;}''')
for f in ['schedule','stream']:h(f,'j.wire()[11]>=Linked','linkedKind(j.wire()[11])')
h('schedule','wire[11]<Linked','!linkedKind(wire[11])')
h('schedule','tag==Duo || tag>=Linked','tag==Duo || linkedKind(tag) || tag==Short')
h('engine','type<=Bundle','type<=Short')
h('engine','#include <xxhash.h>','#include <xxhash.h>\n#include <libdeflate.h>')
cut=32768 if mode==133 else 131072
if cut!=131072:
 h('engine','if(type==Duo)need(n>=131072','if(type==Duo)need(n>=32768')
 h('engine','if(n>=131072){\n            size_t z=compress','if(n>=32768){\n            size_t z=compress')
 h('engine','if(skip && z==n+13','if(n>=131072 && skip && z==n+13')
 h('engine','if(z)return finish(Duo,z);','if(z && (n>=131072 || z<n+8))return finish(Duo,z);')
h('engine','''        put(out.data(),hash(x));
        if(n)std::memcpy''','''        put(out.data(),hash(x));
        if(n>=96 && n<'''+str(cut)+'''){
            auto codec=libdeflate_alloc_compressor(1);
            if(codec){
                auto z=libdeflate_deflate_compress(codec,x.data(),n,out.data()+8,n-1);
                libdeflate_free_compressor(codec);
                if(z)return finish(Short,z+8);
            }
        }
        if(n)std::memcpy''')
h('engine','        case Raw:', '''        case Short:{
            need(n>=96 && n<131072 && !s.empty() && s.size()<n);
            auto reader=libdeflate_alloc_decompressor();
            if(!reader)throw std::bad_alloc();
            size_t consumed=0;
            auto rc=libdeflate_deflate_decompress_ex(reader,s.data(),s.size(),y.data(),n,&consumed,nullptr);
            libdeflate_free_decompressor(reader);
            need(rc==LIBDEFLATE_SUCCESS && consumed==s.size());
            break;
        }
        case Raw:''')
h('duo_win','    HMODULE mod;','    HMODULE mod=nullptr;')
h('duo_win','        int a[4];','        if(!file)return;\n        int a[4];')
h('duo_win','~Api(){FreeLibrary(mod);}','~Api(){if(mod)FreeLibrary(mod);}')
h('duo_win','ctx(a.init()){need(ctx);}', 'ctx(a.mod?a.init():nullptr){need(!a.mod || ctx);}')
h('duo_win','~DuoBase(){api.destroy(ctx);}', '~DuoBase(){if(ctx)api.destroy(ctx);}')
h('duo_win','size_t n=api.pack','need(ctx);\n        size_t n=api.pack')
h('duo_win','need(api.unpack','need(ctx && api.unpack')
h('route-run','select(pack?', 'select(file && pack?')
h('route-run','if(pack)owned=', 'if(!file)return;\n        if(pack)owned=')
edit('stream.cpp','api(library().c_str(),','api(raw>='+str(cut)+'?library().c_str():nullptr,')
if mode==134:h("engine","libdeflate_alloc_compressor(1)","libdeflate_alloc_compressor(4)")
