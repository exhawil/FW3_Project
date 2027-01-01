from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r200/candidate.py'),str(out)],check=True)
def edit(name,old,new):
    p=out/name
    s=p.read_text()
    assert s.count(old)==1,old
    p.write_text(s.replace(old,new))
edit('stream_api.hpp','using Gather=std::function<void(Buffer)>;','''struct Gather {
    std::function<void(Buffer)> call;
    std::unique_ptr<unsigned char[]>& final;
    size_t& bytes;
    void operator()(Buffer data) const {call(data);}
};''')
edit('stream.cpp','    void read(Buffer data,bool){gather(data);}', '''    Buffer readGroup(std::unique_ptr<unsigned char[]>& normal,size_t n,bool){
        auto p=gather.final.get();
        if(p)ast3::need(n==gather.bytes);
        else{
            if(!normal)normal=std::make_unique_for_overwrite<unsigned char[]>(n);
            p=normal.get();
        }
        Buffer block{p,n};
        gather(block);
        return block;
    }''')
def arc(old,new):edit('archive.cpp',old,new)
arc('#include <future>','#include <future>\n#include <cstdlib>')
arc('    auto gather=[&](Buffer data){','''    auto arm=std::atoi(std::getenv("AST_TRIAL"));
    auto depth=arm==216?8u:arm==217?16u:arm==218?24u:0u;
    U remaining=h.raw;
    std::unique_ptr<Byte[]> tail;
    size_t tailBytes=0;
    size_t firstLate=SIZE_MAX;
    std::future<void> lastReads;
    auto gather=[&](Buffer data){
        const bool finishing=lastReads.valid();
        require(data.size()<=remaining);
        remaining-=data.size();''')
arc('        input.split(data.size(),[&](Slice s){','''        input.split(data.size(),[&](Slice s){
            if(finishing && s.id>=firstLate){
                require(!s.offset && s.last && data.data()==tail.get());
                return;
            }''')
arc('        io::dispatch(pieces.size(),workers,1,32,[&]{','''        // Admit only an adjacent, terminal suffix of independent whole
        // files, entirely inside the current validated input window.
        if(depth && workers>=8 && !finishing && remaining && remaining<=data.size() &&
           remaining<=(32ull<<20) && input.id>=w.base &&
           tree.entries.size()==w.base+w.count && tree.entries.size()-input.id>=128){
            size_t start=tree.entries.size(),files=0;
            while(start>input.id+size_t(input.offset!=0)){
                auto& item=tree.entries[start-1];
                if(!item.directory && item.size>131072)break;
                files+=!item.directory;
                --start;
            }
            if(files>=128){
                std::vector<Slice> suffix;
                auto probe=input;
                probe.split(remaining,[&](Slice s){if(s.id>=start)suffix.push_back(s);});
                require(suffix.size()==files);
                tailBytes=size_t(remaining);
                tail.reset(new(std::nothrow) Byte[tailBytes]);
                if(tail){
                    firstLate=start;
                    try{
                        lastReads=std::async(std::launch::async,[&,parts=std::move(suffix)]{
                            io::dispatch(parts.size(),std::min(depth,workers),1,24,[&]{
                                return [&](size_t k){
                                    const auto s=parts[k];
                                    require(!s.offset && s.last);
                                    auto f=take(s.id);
                                    require(f && f->size()==s.length);
                                    if(s.length)f->read(0,Buffer{tail.get()+s.start,size_t(s.length)});
                                    f->close();
                                };
                            });
                        });
                    }catch(const std::system_error&){tail.reset();firstLate=SIZE_MAX;}
                }
            }
        }
        io::dispatch(pieces.size(),workers,1,32,[&]{''')
arc('        progress(data.size());','''        if(finishing)lastReads.get();
        progress(data.size());''')
arc('threads,gather,charge);','threads,Gather{gather,tail,tailBytes},charge);')
