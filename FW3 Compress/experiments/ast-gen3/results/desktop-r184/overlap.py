from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'measure.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
s=s[:s.index('    U pos=0,trigger=')]+'''    struct Slot {
        std::atomic<unsigned> state{0};
        std::unique_ptr<io::File> f;
        std::exception_ptr error;
    };
    const auto count=mode>=188 && workers>=4 && tree.total>=(128ull<<20)?
        std::min<size_t>(tree.entries.size(),1024):0;
    auto slots=std::make_unique<Slot[]>(count);
    std::atomic<unsigned> queued{};
    std::atomic<long long> stalls{};
    std::future<void> opening;
    if(count){
        opening=std::async(std::launch::async,[&]{
            auto t=now();
            auto lanes=mode==188?8u:mode==189?16u:mode==190?24u:32u;
            io::dispatch(count,lanes,1,32,[&]{
                return [&](size_t i){
                    if(tree.entries[i].directory)return;
                    auto& slot=slots[i];
                    unsigned empty=0;
                    if(!slot.state.compare_exchange_strong(empty,1))return;
                    try{slot.f=acquire(i);}catch(...){slot.error=std::current_exception();}
                    slot.state.store(2,std::memory_order_release);
                    slot.state.notify_one();
                    ++queued;
                };
            });
            queueNs=now()-t;
        });
    }
    auto take=[&](size_t i){
        if(i<count){
            auto& slot=slots[i];
            unsigned empty=0;
            if(!slot.state.compare_exchange_strong(empty,3)){
                auto t=now();
                slot.state.wait(1,std::memory_order_acquire);
                stalls+=now()-t;
                if(slot.error)std::rethrow_exception(slot.error);
                require(bool(slot.f));
                return std::move(slot.f);
            }
        }
        return acquire(i);
    };
    const auto ready=now();
    auto gather=[&](Buffer data){
        auto entry=now();
'''+s[s.index('        // The previous file can end'):]
s=s[:s.index('        input.batch(data.size()')]+'''        input.batch(data.size(),workers,[&](Slice s){
            auto file=s.offset?std::move(previous):take(s.id);
'''+s[s.index('            auto r=now();'):]
s=s.replace('    if(opening.valid())opening.get();','    if(opening.valid())opening.get();joinNs=stalls.load();',1)
s=s.replace('peak.load(),slots.size()','peak.load(),size_t(queued.load())')
s=s.replace('io::dispatch(parts.size(),workers,1,64,','io::dispatch(parts.size(),workers,1,32,')
p.write_text(s)
