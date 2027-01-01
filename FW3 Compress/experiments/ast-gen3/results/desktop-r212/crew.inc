// One gather at a time. Lanes retain no pointers to a group after the
// countdown reaches zero. The epoch is advanced only by the gather owner.
class ReadCrew {
    struct alignas(64) Counter {std::atomic<size_t> value{0};};
    Counter next,epoch,left;
    std::vector<std::thread> team;
    io::Placement placement{false};
    size_t count=0;
    void* job=nullptr;
    void (*call)(void*,size_t)=nullptr;
    std::mutex lock;
    std::exception_ptr error;
    void drain() noexcept {
        try{
            for(;;){
                auto i=next.value.fetch_add(1,std::memory_order_relaxed);
                if(i>=count)break;
                call(job,i);
            }
        }catch(...){
            next.value.store(count,std::memory_order_relaxed);
            std::lock_guard g(lock);
            if(!error)error=std::current_exception();
        }
    }
    void lane(size_t slot,size_t seen) noexcept {
        io::Placement::Scope scope(placement,slot);
        for(;;){
            epoch.value.wait(seen,std::memory_order_acquire);
            seen=epoch.value.load(std::memory_order_acquire);
            if(seen==SIZE_MAX)return;
            drain();
            if(left.value.fetch_sub(1,std::memory_order_acq_rel)==1)left.value.notify_one();
        }
    }
public:
    ~ReadCrew(){
        epoch.value.store(SIZE_MAX,std::memory_order_release);
        epoch.value.notify_all();
        for(auto& t:team)t.join();
    }
    template<class Fn> void run(size_t n,unsigned workers,Fn task){
        if(!n)return;
        auto lanes=std::min<size_t>({n,std::max(1u,workers),32});
        if(lanes==1){for(size_t i=0;i<n;++i)task(i);return;}
        auto prev=epoch.value.load(std::memory_order_relaxed);
        try{
            team.reserve(lanes-1);
            while(team.size()+1<lanes)
                team.emplace_back(&ReadCrew::lane,this,team.size()+1,prev);
        }catch(const std::system_error&){}
        count=n;
        job=&task;
        call=[](void* f,size_t i){(*static_cast<Fn*>(f))(i);};
        next.value.store(0,std::memory_order_relaxed);
        left.value.store(team.size(),std::memory_order_relaxed);
        epoch.value.store(prev+1,std::memory_order_release);
        epoch.value.notify_all();
        {io::Placement::Scope scope(placement,0);drain();}
        for(auto v=left.value.load(std::memory_order_acquire);v;v=left.value.load(std::memory_order_acquire))
            left.value.wait(v,std::memory_order_acquire);
        job=nullptr;
        if(error)std::rethrow_exception(error);
    }
};
