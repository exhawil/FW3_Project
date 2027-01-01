int wmain()try{
    auto path=std::filesystem::absolute(L"FW3Ast.dll");
    RouteApi api(path.c_str(),true,true);
    Pool<RouteBase> team(20,api);
    unsigned exceptions=0;
    for(auto pos:{0,8,35}){
        try{team.parallelFor(36,[&](size_t i){if(i==pos)throw std::runtime_error("injected");});}
        catch(const std::runtime_error&){++exceptions;}
        std::atomic<U> hits=0;
        team.parallelFor(127,[&](size_t i){++hits;});
        need(hits==127);
    }
    need(exceptions==3);
    U seed=117419;
    auto draw=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    U sets=0,jobs=0,kept=0,discarded=0,active=0,skipped=0,spans=0;
    constexpr U max=U(frame/509);
    static_assert(Scout::cap==max);
    for(U size:{262143u,262144u,262145u,509u*725+45,509u*725+46,509u*725+47,1048576u,4194303u,4194304u})
    for(U pattern=0;pattern<=5;++pattern){
        U n=pattern==4?9u:20u;
        std::vector<std::unique_ptr<Edge>> pool;
        std::vector<Job> a(n),b(n);
        for(U id=0;id<n;++id){
            U len=size-(pattern==4?id*193:0u);
            auto x=pool.emplace_back(std::make_unique<Edge>(len))->data;
            if(id==0 || pattern==0 || pattern==3 || pattern==5){
                for(size_t k=0;k<len;++k)x[k]=(k%8==0)?0:B(draw());
            }else{
                std::memcpy(x.data(),a.front().raw.data(),len);
                if(pattern==2)for(size_t i=id;i<len;i+=57777)x[i]^=4;
                if(pattern==4 && id%4==0)std::memset(x.data(),0,len);
            }
            if(pattern==3 && id>n/2)std::memcpy(x.data(),a.front().raw.data(),len);
            if(pattern==5 && id>0){
                U amount=len/3;
                std::memcpy(x.data()+len-amount,a[id-1].raw.data()+1357,amount);
            }
            a[id].raw=b[id].raw=x;
        }
        Scout orig,fast;
        orig.scan<509,true,true,true,true,16,4096>(std::span(a),[](U){});
        Edge rows(size_t(n)*max*sizeof(U));auto q=(U*)rows.data.data();
        team.parallelFor(n,[&](size_t i){
            auto x=b[i].raw;
            if(Scout::structured(x))Scout::prime(x,U(i),q+i*max);
        });
        fast.resolve(std::span(b),q);
        team.parallelFor(n,[&](size_t i){
            Scout one;
            one.scan<509,true,true,true,true,16,4096,true>(std::span(b),[](U){},q,U(i));
        });
        for(auto& j:b)if(j.borrow.length)++active;
        Scout::commit(std::span(b));
        size_t total=0;
        for(U id=0;id<n;++id){
            auto& x=a[id].borrow;auto& y=b[id].borrow;
            if(!Scout::structured(b[id].raw))++skipped;
            need(x.length==y.length && x.count==y.count);
            for(U k=0;k<x.count;k++){
                auto u=x.spans[k],v=y.spans[k];
                need(u.src==v.src && u.dst==v.dst && u.back==v.back && u.length==v.length);
            }
            total+=y.length;spans+=y.count;
            if(y.length)++discarded;
        }
        if(total){
            need(orig.slots && !std::memcmp(orig.slots.get(),fast.slots.get(),(1u<<17)*sizeof(U)));++kept;
        }
        ++sets;jobs+=n;
    }
    need(discarded && active>discarded && kept && skipped && spans);
    puts("sets,jobs,spans,tables,speculative_dropped,unstructured,exceptions");
    std::printf("%u,%u,%u,%u,%u,%u,%u\n",sets,jobs,spans,kept,active-discarded,skipped,exceptions);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
