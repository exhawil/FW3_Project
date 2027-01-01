from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r157/candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('    auto gather=[&](Buffer data){','''    auto acquire=[&](size_t i){
        return std::make_unique<io::File>(source(i).get(),io::File::Mode::read);
    };
    // One open per path, never one per chunk. An unclaimed slot always
    // falls back to the demand path, even if the producer is busy.
    struct Slot {
        std::atomic<unsigned> state{0}; // idle, opening, ready, demand
        std::unique_ptr<io::File> file;
        std::exception_ptr error;
    };
    struct Window {
        size_t base=0,count=0;
        std::unique_ptr<Slot[]> slots;
        std::atomic<bool> stop{false};
        std::future<void> pending; // drains before freeing buffers and stop
        ~Window(){stop.store(true,std::memory_order_relaxed);}
        void join(){if(pending.valid())pending.get();}
    } w;
    auto prepare=[&]{
        if(workers<4 || h.raw<(128ull<<20) || input.id<w.base+w.count)return;
        w.join();
        // A continued file is already owned by the gather cursor.
        auto base=input.id+size_t(input.offset!=0);
        auto count=std::min<size_t>(tree.entries.size()-base,1024);
        if(count<8)return;
        w.count=0;w.slots.reset();
        auto slots=std::unique_ptr<Slot[]>(new(std::nothrow) Slot[count]);
        if(!slots)return;
        w.base=base;w.count=count;
        w.slots=std::move(slots);
        try{
            w.pending=std::async(std::launch::async,[&,base,count]{
                io::dispatch(count,workers,1,24,[&]{
                    return [&](size_t index){
                        auto id=base+index;
                        if(w.stop.load(std::memory_order_relaxed) || tree.entries[id].directory)return;
                        auto& slot=w.slots[index];
                        unsigned idle=0;
                        if(!slot.state.compare_exchange_strong(idle,1))return;
                        try{slot.file=acquire(id);}
                        catch(...){slot.error=std::current_exception();}
                        slot.state.store(2,std::memory_order_release);
                        slot.state.notify_one();
                    };
                });
            });
        }catch(const std::system_error&){w.count=0;w.slots.reset();}
    };
    auto take=[&](size_t id){
        if(id>=w.base && id-w.base<w.count){
            auto& slot=w.slots[id-w.base];
            unsigned idle=0;
            if(!slot.state.compare_exchange_strong(idle,3)){
                slot.state.wait(1,std::memory_order_acquire);
                if(slot.error)std::rethrow_exception(slot.error);
                require(bool(slot.file));
                return std::move(slot.file);
            }
        }
        return acquire(id);
    };
    auto gather=[&](Buffer data){
        prepare();''')
edit('auto file=s.offset?std::move(previous):std::make_unique<io::File>(source(s.id).get(),io::File::Mode::read);',
     'auto file=s.offset?std::move(previous):take(s.id);')
edit('    input.complete();','    w.join();\n    input.complete();')
p.write_text(s)
