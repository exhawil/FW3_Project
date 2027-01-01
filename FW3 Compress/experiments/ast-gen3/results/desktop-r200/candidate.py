from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r193/budget.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('#include <future>','#include <future>\n#include <mutex>')
edit('    auto acquire=[&]', '''    const auto limit=workers>=4?std::min(8u,workers):1u;
    auto acquire=[&]''')
edit('source(i).get(),io::File::Mode::read','''source(i).get(),
            limit>1 && tree.entries[i].size>=(16ull<<20)?
            io::File::Mode::parallel_read:io::File::Mode::read''')
edit('    auto gather=[&](Buffer data){','''    struct SharedRead {
        std::once_flag once;
        std::unique_ptr<io::File> file;
        std::exception_ptr error;
        bool continuation,last;
    };
    struct Piece {Slice s;SharedRead* shared;};
    std::vector<Piece> pieces;
    std::vector<std::unique_ptr<SharedRead>> sharedReads;
    auto gather=[&](Buffer data){''')
edit('''        input.batch(data.size(),workers,[&](Slice s){
            auto file=s.offset?std::move(previous):take(s.id);
            require(file && file->size()==tree.entries[s.id].size);
            if(s.length)file->read(s.offset,data.subspan(s.start,s.length));
            if(s.last)file->close();
            else open=std::move(file);
        });''','''        pieces.clear();
        sharedReads.clear();
        input.split(data.size(),[&](Slice s){
            const auto n=std::min<U>(limit,s.length/(8ull<<20));
            if(n<2){pieces.push_back({s,nullptr});return;}
            auto& record=sharedReads.emplace_back(std::make_unique<SharedRead>());
            record->last=s.last;
            record->continuation=s.offset!=0;
            const auto width=((s.length+n-1)/n+65535)&~U(65535);
            for(U off=0;off<s.length;off+=width)
                pieces.push_back({{s.id,s.offset+off,s.start+off,std::min(width,s.length-off),s.last},record.get()});
        });
        io::dispatch(pieces.size(),workers,1,32,[&]{
            return [&](size_t index){
                const auto& [s,owner]=pieces[index];
                auto get=[&]{
                    auto f=(owner?owner->continuation:s.offset!=0)?std::move(previous):take(s.id);
                    require(f && f->size()==tree.entries[s.id].size);
                    return f;
                };
                if(owner){
                    // A failed open is terminal for every stripe. No retries
                    // on a moved continuation or a consumed lookahead slot.
                    std::call_once(owner->once,[&]{
                        try{owner->file=get();}
                        catch(...){owner->error=std::current_exception();}
                    });
                    if(owner->error)std::rethrow_exception(owner->error);
                    owner->file->read(s.offset,data.subspan(s.start,s.length));
                }else{
                    auto file=get();
                    if(s.length)file->read(s.offset,data.subspan(s.start,s.length));
                    if(s.last)file->close();
                    else open=std::move(file);
                }
            };
        });
        for(auto& owner:sharedReads){
            if(owner->last)owner->file->close();
            else open=std::move(owner->file);
        }''')
edit('// A single cursor owns file boundaries. Parallel lanes never share a file',
     '// One cursor owns boundaries. Readers may share disjoint ranges on one handle')
edit('// within a batch. The next batch starts after all current lanes have joined.',
     '// until the batch joins. Only then can its continuation move to the next batch.')
p.write_text(s)
