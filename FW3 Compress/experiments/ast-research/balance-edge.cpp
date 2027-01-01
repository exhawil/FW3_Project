#include "adapter.hpp"
#include "balance-tail.hpp"
#include <random>
#include <array>
int wmain()try{
    using namespace balance;
    constexpr unsigned page=4096;
    auto base=(unsigned char*)VirtualAlloc(nullptr,page*2,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    DWORD prior;check(base && VirtualProtect(base+page,page,PAGE_NOACCESS,&prior));
    unsigned guards=0;
    std::mt19937 gen(1798);
    for(size_t n=0;n<=64;++n){
        auto p=base+page-n;
        for(auto raw:{0u,1u,4095u,131071u,131072u,131073u,4194303u,4194304u,4194305u}){
            for(auto marker:{0u,151u,243u}){
                std::fill_n(p,n,255);
                if(n)p[0]=static_cast<unsigned char>(marker);
                if(n>=10)p[9]=139;
                auto cost=frontCost({p,n},raw);
                check(cost<=64ull*1024*1024);++guards;
            }
        }
    }
    check(VirtualFree(base,0,MEM_RELEASE));
    unsigned trials=0,active=0,reads=0;
    size_t peak=0;
    for(size_t workers:{0u,1u,2u,3u,4u,7u,8u,12u,16u,20u,31u,64u,128u}){
        TailOrder tail;
        for(unsigned k=0;k<512;++k){
            size_t n=k<300?k:gen()%4096;
            std::vector<std::array<unsigned char,64>> bytes(n);
            std::vector<size_t> lengths(n),order(n);
            std::vector<uint64_t> weights(n);
            std::iota(order.begin(),order.end(),size_t{});
            for(size_t i=0;i<n;++i){
                auto& b=bytes[i];
                b.fill(0);
                auto v=k%5==0?0:gen()%4;
                b[0]=v==3?243:151;
                b[9]=v==0?139:v==1?175:238;
                b[10]=gen()%7;b[41]=238;
                lengths[i]=v==0?block:gen()%block+1;
                weights[i]=frontCost(b,lengths[i]);
            }
            auto span=n<=workers || workers<=1?0:std::min(n,2*workers);
            size_t count=0;
            bool used=tail.prepare(n,workers,[&](size_t i){
                check(i>=n-span && i<n);++count;return Packet(bytes[i]);
            },[&](size_t i){return lengths.at(i);});
            check(count==span);reads+=unsigned(count);
            uint64_t total=0,delta=0;
            for(size_t i=n-span;i<n;++i)total+=weights[i];
            for(size_t i=n-span;i<n;++i){
                auto avg=total/span;
                delta+=std::max(avg,weights[i])-std::min(avg,weights[i]);
            }
            check(used==(delta>total/4));
            if(used){
                ++active;
                std::stable_sort(order.end()-span,order.end(),[&](size_t a,size_t b){return weights[a]>weights[b];});
            }
            for(size_t i=0;i<n;++i)check(tail[i]==order[i]);
            ++trials;
            if(workers==20)peak=std::max(peak,tail.scratchBytes());
        }
    }
    puts("guards,trials,active,reads,peak20");
    printf("%u,%u,%u,%u,%zu\n",guards,trials,active,reads,peak);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
