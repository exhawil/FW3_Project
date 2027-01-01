from pathlib import Path
exec(Path(__file__).with_name('common.py').read_text())
patch('schedule.hpp','    void consume(size_t id){','''    std::function<void(size_t)> assistance;
    size_t pieces=0;
    void consume(size_t id){
        if(assistance){
            for(;;){
                size_t i=cursor.fetch_add(1,std::memory_order_relaxed);
                if(i>=pieces)return;
                assistance(i);
            }
        }''')
patch('schedule.hpp','    bool serial()const', '''    U variant()const{return workers.front()->base.api.arm;}
    void parallelFor(size_t count,auto f){
        if(!count)return;
        pieces=count;assistance=f;
        try{dispatch();}catch(...){assistance={};throw;}
        assistance={};
    }
    bool serial()const''')
patch('borrow.hpp','    template<U step,bool selective', '''    static constexpr U cap=frame/509;
    static void prime(View x,U lane,U* row,U mode){
        constexpr U step=509,jump=step*40503u>>16;
        U slope=(lane+1)*jump%step;
        auto at=[&](U k){return k*step+k*slope%step;};
        auto p=x.data();
        for(U k=0;(k+1)*step+46<=x.size();++k){
            auto d=mode==2?4u:mode==3?8u:mode==4?32u:16u;
            if((k+d+1)*step+64<=x.size()){
                auto q=(const char*)p+at(k+d);
                _mm_prefetch(q,_MM_HINT_T0);
                if(mode!=5)_mm_prefetch(q+64,_MM_HINT_T0);
            }
            U i=at(k),dx=landmark(p+i);
            auto h=key(p+i+dx)*0x9e3779b185ebca87ULL;
            row[k]=U(h>>47)<<13 | ((U(h)>>19)&0x1fe0) | dx;
        }
    }
    template<U step,bool selective''')
patch('borrow.hpp','U minimum=16384> void scan(auto jobs,auto publish){','U minimum=16384,bool cached=false> void scan(auto jobs,auto publish,const U* rows=nullptr){')
p=dst/'borrow.hpp'
s=p.read_text()
a=s.index('#if',s.index('for(U k=0;(k+1)*step+(local?46:15)'))
b=s.index('                slot=tag',a)
s=s[:a]+'''                U i=at(k,id),dx=0,cell,tag;
                if constexpr(cached){
                    static_assert(local && step==509);
                    U code=rows[id*cap+k];
                    dx=code&31;i+=dx;cell=code>>13;tag=(code<<19)&~mask;
                }else{
                    if((k+17)*step<=x.size())_mm_prefetch((const char*)(p+at(k+16,id)),_MM_HINT_T0);
                    if constexpr(local){dx=landmark(p+i);i+=dx;}
                    auto h=key(p+i)*0x9e3779b185ebca87ULL;
                    cell=U(h>>47);tag=U(h)&~mask;
                }
                auto& slot=slots[cell];U old=slot;
'''+s[b:]
p.write_text(s.replace('                if(key(q+j)!=bits','                auto bits=key(p+i);\n                if(key(q+j)!=bits'))
patch('window.hpp','inline Counts windowPack','''inline double planMs;
inline Counts windowPack''')
patch('window.hpp','void plan(View input,bool parallel,fringe::Budget width){','''void plan(View input,bool parallel,fringe::Budget width,decltype(&pool) team){''')
patch('window.hpp','            auto prepare=[&](size_t i){','''            if(team){
                team->parallelFor(count,[&](size_t i){if(parallel)batches[i].plan(slices[i],part[i],width);});
                struct Row{View x;U lane;U* dest;};
                std::vector<Row> rows;
                std::vector<std::unique_ptr<U[]>> storage;
                struct Piece{size_t i;std::span<Job> range;U* table;};
                std::vector<Piece> tasks;
                for(size_t i=0;i<count;++i){
                    auto jobs=std::span(batches[i].jobs);
                    while(!jobs.empty()){
                        auto range=jobs.first(std::min(cohort,jobs.size()));
                        if(scanGroup(range,Full4)){
                            auto& table=storage.emplace_back(std::make_unique_for_overwrite<U[]>(range.size()*Scout::cap));
                            tasks.push_back({i,range,table.get()});
                            for(U j=0;j<range.size();++j)if(Scout::structured(range[j].raw))
                                rows.push_back({range[j].raw,j,table.get()+j*Scout::cap});
                        }
                        jobs=jobs.subspan(range.size());
                    }
                }
                auto mode=team->variant();
                team->parallelFor(rows.size(),[&](size_t i){auto r=rows[i];Scout::prime(r.x,r.lane,r.dest,mode);});
                team->parallelFor(count,[&](size_t i){
                    Scout scout;
                    for(auto t:tasks)if(t.i==i){
                        scout.scan<509,true,true,true,true,16,4096,true>(t.range,[](U){},t.table);
                        batches[i].prefix.keep(slices[i],t.range,scout,width.history);
                    }
                });
                return;
            }
            auto prepare=[&](size_t i){''')
patch('window.hpp','    if(left)now->plan(take(),ranked,pool.wordWidth());','''    auto start=std::chrono::steady_clock::now();
    if(left)now->plan(take(),ranked,pool.wordWidth(),pool.variant()?&pool:nullptr);
    planMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();''')
patch('window.hpp','spare,take(),ranked,pool.wordWidth());','spare,take(),ranked,pool.wordWidth(),nullptr);')
main=main.replace('api.arm=arm;', 'api.arm=arm;planMs=0;').replace('saved,depth','saved,depth,planning').replace('printf(",%u\\n",depth);','printf(",%u,%.5f\\n",depth,planMs);')
(dst/'seed.cpp').write_text(main)
