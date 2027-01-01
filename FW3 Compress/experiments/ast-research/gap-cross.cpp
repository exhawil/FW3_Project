#include "core-queue.hpp"
// Change one dimension at a time. Sweep the full input before
// repeating an arm, using the same destination and reader contexts.
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    Context left(a),right(b);
    puts("set,trial,arm,frame,raw,packed,same,ms,cycles,peak");
    for(auto name:{"02-medium","03-hard"}){
        Bytes src(610000000),tmp(capacity),out(block);
        size_t pos=0;
        for(unsigned j=0;j<1000;++j){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",j);
            auto file=fs::path(argv[1])/name/part;
            std::ifstream f(file,std::ios::binary);
            auto n=fs::file_size(file);
            check(n<=src.size()-pos && bool(f.read(src.data()+pos,n)));pos+=n;
        }
        check(pos==src.size());
        size_t count=(pos+block-1)/block;
        std::vector<Bytes> ref(count),changed(count);
        for(size_t i=0;i<count;++i){
            char* p=src.data()+block*i;
            size_t n=std::min(block,src.size()-block*i);
            auto l=left.pack(p,n,tmp.data());
            ref[i].assign(tmp.begin(),tmp.begin()+l);
            auto r=right.pack(p,n,tmp.data());
            if(l!=r || std::memcmp(ref[i].data(),tmp.data(),l))
                changed[i].assign(tmp.begin(),tmp.begin()+r);
        }
        constexpr unsigned ordering[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
        for(int t=-1;t<8;++t)for(int j=0;j<4;++j){
            unsigned m=t<0?j:ordering[t<4?t:7-t][j];
            auto& reader=(m&1)?right:left;
            for(size_t i=0;i<count;++i){
                auto& stream=(m&2) && !changed[i].empty()?changed[i]:ref[i];
                size_t n=std::min(block,src.size()-block*i);
                std::fill_n(out.data(),n,char(0xcd));
                ULONG64 lo,hi;
                check(QueryThreadCycleTime(GetCurrentThread(),&lo));
                auto t0=Clock::now();
                auto got=reader.a.decode(stream.data(),stream.size(),out.data(),n,&reader.opt);
                auto t1=Clock::now();
                check(QueryThreadCycleTime(GetCurrentThread(),&hi));
                check(got==n && !std::memcmp(out.data(),src.data()+block*i,n));
                PROCESS_MEMORY_COUNTERS mem{};
                check(K32GetProcessMemoryInfo(GetCurrentProcess(),&mem,sizeof(mem)));
                printf("%s,%d,%u,%zu,%zu,%zu,%d,%.7f,%llu,%zu\n",name,t,m,i,n,
                       stream.size(),int(changed[i].empty()),ms(t1-t0),hi-lo,mem.PeakWorkingSetSize);
            }
            std::fflush(stdout);
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
