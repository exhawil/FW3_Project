struct Mark{U hash=0,index=0;};
static uint64_t sample(const B* p){
    return ((key(p)^std::rotl(key(p+31),21))*0x9e3779b185ebca87ULL+key(p+56))*0xc2b2ae3d27d4eb4fULL;
}
int wmain(int argc,wchar_t** argv)try{
    auto x=input(argv[1]);auto width=std::stoul(argv[2]);
    std::vector<Mark> table(1<<21);
    View all=x;
    U group=0;
    puts("raw,source,group,job,size,links,existing,spans,bytes,b256,b1024,b4096,b16384,b65536,top16,reuse");
    while(!all.empty()){
        auto data=all.first(std::min(all.size(),groupBytes));
        all=all.subspan(data.size());
        Counts stats;Batch b;b.plan(data,stats,fringe::Budget{U(width),true});
        auto sub=std::span(b.jobs);
        Scout scout;
        while(!sub.empty()){
            auto part=sub.first(std::min(cohort,sub.size()));
            if(scanGroup(part,Full4))scout.scan<509,true,true,true,true,16,4096>(part,[](U){});
            sub=sub.subspan(part.size());
        }
        std::fill(table.begin(),table.end(),Mark{});
        std::vector<B> marked((data.size()+63)/64);
        U index=0;
        auto digest=hash(x);
        for(auto& job:b.jobs){
            auto v=job.raw;
            std::vector<U> spans;
            U bytes=0,bins[5]{},reuse=0,end=0;
            if(index)for(U i=0;i+64<=v.size();++i){
                auto h=sample(v.data()+i);
                auto& record=table[h>>43];
                if(!record.index || record.hash!=U(h))continue;
                U j=record.index-1;
                auto p=v.data(),q=data.data();
                U stop=U(p-q);
                if(j+64>stop || std::memcmp(p+i,q+j,64))continue;
                U a=0,n=64,m=U(std::min<size_t>(stop-j,v.size()-i));
                while(a<std::min(i-end,j) && p[i-a-1]==q[j-a-1])++a;
                while(n+8<=m && key(p+i+n)==key(q+j+n))n+=8;
                while(n<m && p[i+n]==q[j+n])++n;
                if(a+n<128)continue;
                U length=a+n;
                spans.push_back(length);bytes+=length;
                for(U k=0;k<5;k++)if(length>=(256u<<(k*2)))bins[k]+=length;
                for(U k=j-a;k+64<=j+n;k+=64){if(marked[k/64])reuse+=64;marked[k/64]=1;}
                end=i+n;i=end-1;
            }
            std::sort(spans.rbegin(),spans.rend());
            U top=0;for(U i=0;i<16 && i<spans.size();++i)top+=spans[i];
            auto plan=probe(v);
            bool linked=job.borrow.length && plan.kind==Duo && !plan.inspect;
            printf("%zu,%016llx,%u,%u,%zu,%u,%u,%zu,%u,%u,%u,%u,%u,%u,%u,%u\n",x.size(),digest,group,index,v.size(),
                linked?job.borrow.count:0,linked?job.borrow.length:0,spans.size(),bytes,bins[0],bins[1],bins[2],bins[3],bins[4],top,reuse);
            for(U i=0;i+64<=v.size();i+=64){
                auto h=sample(v.data()+i);
                table[h>>43]={U(h),U(v.data()-data.data())+i+1};
            }
            ++index;
        }
        ++group;
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
