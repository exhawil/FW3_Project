#include "scheduler.hpp"
#include <array>
#include <stdexcept>

using namespace fw3::ast::scheduling;
int main() {
    for(unsigned width:{1,2,3,8,20}) {
        std::array<std::atomic<unsigned>,513> counts{};
        size_t stop=counts.size();
        std::atomic<size_t> next{};
        auto worker=[&] {
            for(;;) {
                auto job=next.fetch_add(1);
                if(job>=stop)break;
                ++counts.at(job);
            }
        };
        extract_files(width,true,counts.size(),true,0,0,next,stop,worker,[]{return false;});
        for(auto& count:counts)if(count.load()!=1)return 4;
    }
    std::array<size_t,8> slots{};
    for(unsigned n:{0,1,2,3,8}) {
        size_t done=0;
        ordered_blocks(4097,n,[&](auto i,auto lane){slots.at(lane)=i;},
            [&](auto i,auto lane){if(i!=done++ || slots.at(lane)!=i)throw std::logic_error("order");});
        if(done!=4097)return 1;
        for(int phase:{0,1}) {
            try {
                ordered_blocks(128,n,[&](auto i,auto){if(!phase && i==23)throw 3;},
                                     [&](auto i,auto){if(phase && i==19)throw 3;});
                return 2;
            } catch(int e) {if(e!=3)return 3;}
        }
    }
}
