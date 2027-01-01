#include <array>
#include <map>
#include <mutex>
#include <string>
struct Probe {
    size_t calls=0,bytes=0,matched=0,items=0;
    void add(const Probe& x){
        calls+=x.calls;bytes+=x.bytes;matched+=x.matched;items+=x.items;
    }
};
using Counters=std::array<Probe,5>;
static thread_local Counters work;
static std::mutex guard;
static std::multimap<std::string,Counters> candidates;
#ifdef ORBIT_BUDGET
static Counters grouped[6];
#include "short-budget.hpp"
#elif defined(ORBIT_COVER)
static Counters grouped[4];
#else
static Counters grouped[3];
#endif
static std::string key(const Byte* p,size_t bytes){
    require(bytes>=eng::header);
    return std::string(reinterpret_cast<const char*>(p),eng::header)+std::to_string(bytes);
}
extern "C" void account(unsigned path,size_t n,size_t matched,size_t items){
    require(path<5 && matched<=n);work[path].add({1,n,matched,items});
}
extern "C" void acceptFrame(const Byte* p,size_t bytes){
    std::lock_guard lock(guard);
    candidates.emplace(key(p,bytes),work);work={};
}
static void collect(unsigned group,const Counters& t){
    for(unsigned i=0;i<t.size();++i)grouped[group][i].add(t[i]);
}
static void attribute(io::View frame){
#ifdef ORBIT_BUDGET
    budget(frame);
#endif
    auto it=candidates.find(key(frame.data(),frame.size()));
    if(it==candidates.end()){require(frame[4]==0);return;}
    if(frame[4]==2){
        size_t searched=it->second[0].bytes+it->second[1].bytes+it->second[2].bytes;
#ifdef ORBIT_COVER
        searched+=it->second[3].bytes+it->second[4].bytes;
#endif
        require(searched<=getField(frame.subspan(5),3));
    }
    collect(frame[4]==2?0:1,it->second);
    candidates.erase(it);
}
static void summary(const char* name,size_t len){
    for(auto& entry:candidates)collect(2,entry.second);
    candidates.clear();
    for(unsigned g=0;g<std::size(grouped);++g){
        for(unsigned i=0;i<5;++i){
            auto& x=grouped[g][i];
            printf("%s,%zu,%u,%u,%zu,%zu,%zu,%zu\n",name,len,g,i,x.calls,x.bytes,x.matched,x.items);
        }
        grouped[g]={};
    }
}
