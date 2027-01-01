from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parent
gen=root.parents[3]/'AST/Gen3'
out=Path(sys.argv[1])
mode=int(sys.argv[2])
assert mode in [134,138,139]
if mode==134:
 subprocess.run([sys.executable,str(root.parent/'desktop-r132/trial.py'),str(gen),str(out),'134'],check=True)
else:
 subprocess.run([sys.executable,str(root/'prepare.py'),str(out)],check=True)
def patch(name,a,b):
 p=out/name
 s=p.read_text(encoding='utf8')
 assert s.count(a)==1,a
 p.write_text(s.replace(a,b),encoding='utf8')
(out/'archive.cpp').write_bytes((gen/'archive.cpp').read_bytes())
if mode==134:sys.exit()
if mode==139:
 patch('archive.cpp','io::File in(path,io::File::Mode::read);','io::File in(path,sink && workers>1?io::File::Mode::parallel_read:io::File::Mode::read);')
patch('stream.cpp','#include "stream_api.hpp"','#include "stream_api.hpp"\n#include "dispatch.hpp"')
patch('stream.cpp','    U pos,end;', '''    U pos,end;
    unsigned lanes;
    std::unique_ptr<unsigned char[]> storage;
    size_t capacity=0;
    // Each group is valid until the next borrow. The decoder joins
    // every packet job before reading another group. Writers use raw data only.
    View borrow(size_t n){
        ast3::need(n && n<=left() && n<=ast3::slots*(ast3::room+ast3::header));
        if(n>capacity){
            storage.reset();
            constexpr size_t unit=8u<<20;
            capacity=std::min<U>(left(),((n+unit-1)/unit)*unit);
            storage=std::make_unique_for_overwrite<unsigned char[]>(capacity);
        }
        Buffer output{storage.get(),n};
        const auto count=std::min<size_t>(lanes,std::max<size_t>(1,n/(4u<<20)));
        if(count==1)read(output);
        else{
            ast::io::dispatch(count,lanes,1,lanes,[&]{
                return [&](size_t index){
                    size_t a=n*index/count,b=n*(index+1)/count;
                    file.read(pos+a,output.subspan(a,b-a));
                };
            });
            pos+=n;
        }
        return output;
    }''')
patch('stream.cpp','PacketStream in{file,start,end};','PacketStream in{file,start,end,'+('std::min(4u,workers)' if mode==139 else '1u')+'};')
