from pathlib import Path
import sys
src,dst=map(Path,sys.argv[1:3])
dst.mkdir()
def stage(file,old,new):
    s=(src/file).read_text(encoding='utf8')
    assert s.count(old)==1,old
    (dst/file).write_bytes(s.replace(old,new).encode())
(dst/'main.cpp').write_bytes((src/'main.cpp').read_bytes())
s=(src/'schedule.hpp').read_text()
a=s.index('struct WriteFence')
b=s.index('struct Job {',a)
(dst/'schedule.hpp').write_bytes((s[:a]+'''struct WriteFence {
    static constexpr size_t capacity=48;
    struct alignas(64) Slot {std::atomic<U> ready{0};};
    Slot slots[capacity];
    size_t count=0,step=1,done=0;
    void begin(size_t n,size_t unit=1){
        need(n<=capacity && unit);
        count=n;step=unit;done=0;
        for(size_t i=0;i<n;++i)slots[i].ready.store(0,std::memory_order_relaxed);
    }
    void publish(size_t n) noexcept{
        const auto last=n==SIZE_MAX?count:std::min(n/step,count);
        while(done<last){
            auto& flag=slots[done++].ready;
            flag.store(1,std::memory_order_release);
            flag.notify_all();
        }
    }
    void wait(size_t end)const{
        if(!end)return;
        auto index=(end-1)/step;
        need(index<count);
        slots[index].ready.wait(0,std::memory_order_acquire);
    }
};
'''+s[b:]).encode())
s=(src/'stream.hpp').read_text()
assert s.count('fence.begin();')==2
s=s.replace('fence.begin();','fence.begin(count);',1).replace('fence.begin();','fence.begin(groupBytes/(2*frame),2*frame);')
(dst/'stream.hpp').write_bytes(s.encode())
