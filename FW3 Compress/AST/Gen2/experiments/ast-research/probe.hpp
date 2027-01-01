// Offline accounting only. Called from a copy of fast_noDict_generic.
// Positions are absolute within a 4 MiB frame, including skipped raw blocks.
namespace probe {
struct Event {
    uint32_t slot{},candidate{};
    bool inserted{},compared{},repPriority{};
};
static std::vector<Event> events(limit);
static unsigned profile;
static size_t index(const Byte* p){
    size_t i=size_t(p-original.data());
    expect(i<original.size());
    return i;
}
extern "C" void probeWrite(const Byte* p,unsigned slot){
    if(method)return;
    auto& e=events[index(p)];
    if(e.inserted)expect(e.slot==slot);
    e.inserted=true;e.slot=slot;
}
extern "C" void probeRead(const Byte* p,const Byte* q,unsigned valid){
    if(method)return;
    auto& e=events[index(p)];
    expect(e.inserted && !e.compared);
    e.compared=true;
    if(valid){
        expect(q<p);
        e.candidate=uint32_t(index(q)+1);
    }
}
extern "C" void probePreempt(const Byte* p){
    if(!method)events[index(p)].repPriority=true;
}
enum Why {skip,preempt,unseeded,key,evicted,same,other,count};
static const char* names[]={"no_probe","rep_priority","no_source","key_mismatch","replaced","compared_source","other_hit"};
struct Record{N matches{},missing{},both{},source{},target{},anyBoth{},anySource{},anyTarget{};};
static Record tally[3][2][2][count][count];
static void reset(){
    profile=selectProfile(original);
    expect(profile==42 || profile==74 || profile==77);
    std::fill_n(events.begin(),original.size(),Event{});
}
static Why explain(size_t i,size_t d){
    const auto& a=events[i];
    const auto& b=events[i-d];
    if(!a.compared)return a.repPriority?preempt:skip;
    if(a.candidate==i-d+1)return same;
    if(a.candidate && !std::memcmp(original.data()+i,original.data()+a.candidate-1,4))return other;
    if(!b.inserted)return unseeded;
    if(a.slot!=b.slot)return key;
    return evicted;
}
static void observe(size_t pos,size_t len,size_t d,size_t missing){
    if(len<5 || len>6 || !missing)return;
    const Why start=explain(pos,d);
    Why best=start;
    bool anyBoth=false,anySource=false,anyTarget=false;
    for(size_t p=pos;p+4<=pos+len;++p){
        best=std::max(best,explain(p,d));
        anySource|=events[p-d].inserted;
        anyTarget|=events[p].compared;
        anyBoth|=events[p-d].inserted && events[p].compared;
    }
    auto& t=tally[profile==42?0:profile==74?1:2][len-5][missing==len][start][best];
    ++t.matches;t.missing+=missing;
    t.source+=events[pos-d].inserted;t.target+=events[pos].compared;
    t.both+=events[pos-d].inserted && events[pos].compared;
    t.anyBoth+=anyBoth;t.anySource+=anySource;t.anyTarget+=anyTarget;
}
static void report(const char* set){
    unsigned profiles[]={42,74,77};
    for(unsigned p=0;p<3;++p)for(unsigned l=0;l<2;++l)for(unsigned w=0;w<2;++w)
    for(unsigned a=0;a<count;++a)for(unsigned b=0;b<count;++b){
        auto& t=tally[p][l][w][a][b];
        if(!t.matches)continue;
        printf("%s,%u,%u,%u,%s,%s,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
            set,profiles[p],l+5,w,names[a],names[b],t.matches,t.missing,t.both,t.source,t.target,
            t.anyBoth,t.anySource,t.anyTarget);
        t={};
    }
}
}
