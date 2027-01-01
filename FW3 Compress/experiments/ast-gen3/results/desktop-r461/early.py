from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','    void consume(size_t id){','''    struct Ahead{
        Out output;
        static constexpr size_t cap=192;
        std::atomic<U> lengths[cap]{};
        U overhead[cap]{};
        B* placed[cap]{};
        alignas(64) std::atomic<U> cursor{0};
    };
    Ahead* ahead=nullptr;
    void advance(){
        auto& a=*ahead;
        size_t bytes=0;
        U last=0;
        for(;;){
            U i=a.cursor.fetch_add(1,std::memory_order_relaxed);
            if(i>=jobs.size())return;
            U n=0;
            while(last<=i){
                n=a.lengths[last++].load(std::memory_order_acquire);
                if(!n)return;
                bytes+=n;
            }
            size_t offset=a.overhead[i]+bytes-n;
            need(offset<=a.output.size() && n<=a.output.size()-offset);
            auto out=a.output.subspan(offset,n);
            publishPacket(jobs[i],out);
            a.placed[i]=out.data();
        }
    }
    void consume(size_t id){''')
patch('schedule.hpp','                publishPacket(jobs[k],destinations[k]);','''                if(ahead && ahead->placed[k])need(ahead->placed[k]==destinations[k].data());
                else publishPacket(jobs[k],destinations[k]);''')
patch('schedule.hpp','if(k>=order.size())break;', 'if(k>=order.size()){if(ahead)advance();break;}')
patch('schedule.hpp','            }else{\n                need(j.wire().size()>=header);','''                if(ahead)ahead->lengths[order[k]].store(U(j.length),std::memory_order_release);
            }else{
                need(j.wire().size()>=header);''')
patch('schedule.hpp','    bool parallelScout=true;', '''    using Stage=Ahead;
    void preview(Ahead* a){ahead=a;}
    bool parallelScout=true;''')
patch('schedule.hpp','        scans.clear();linked=false;','''        if(ahead && variant>=2){
            size_t cut=variant==2?jobs.size()/4:variant==3?jobs.size()/2:variant==4?jobs.size()*2/3:variant==5?jobs.size()*3/4:jobs.size()/2;
            if(variant==6)std::iota(order.begin(),order.end(),size_t(0));
            if(variant==7)std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return jobs[a].raw.size()>jobs[b].raw.size();});
            std::stable_partition(order.begin(),order.end(),[&](auto i){return i<cut;});
        }
        scans.clear();linked=false;''')
patch('window.hpp','        pool.run(jobs,Prepared,true,nullptr,true,ranked);','''        using Team=std::remove_reference_t<decltype(pool)>;
        typename Team::Stage stage;
        struct Reset{Team& t;~Reset(){t.preview(nullptr);}} reset{pool};
        if(pool.variant){
            stage.output=dst.data;
            size_t next=0;U meta=0;
            for(size_t i=0;i<now->count;++i){
                auto& b=now->batches[i];meta+=12+U(b.count)*4;
                for(auto& j:b.jobs){
                    need(next<stage.cap);
                    stage.overhead[next++]=meta;
                }
            }
            need(next==jobs.size());pool.preview(&stage);
        }
        pool.run(jobs,Prepared,true,nullptr,true,ranked);''')
(dst/'early.cpp').write_text(main)
