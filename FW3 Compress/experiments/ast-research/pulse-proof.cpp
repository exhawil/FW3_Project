#include "adapter.hpp"
#include "cmd-pulse.hpp"
using namespace streamlab;
#ifdef CMD_PULSE
constexpr U mode=CMD_PULSE;
#else
constexpr U mode=24704;
#endif
static U checks,tables,invalid;
template<U kind>static void interval(U start,U count,const B* gold){
    U at=0;
    order::enumerate<kind>(start,count,[&](U j,U slot){
        check(j==at && j<count && slot==gold[j]);++at;
    });
    check(at==count);++checks;
}
template<U alphabet>static void compare(U a,U count){
    // A three-symbol distribution places one symbol at every legal
    // [start,start+count) interval in normalized label order.
    U f[alphabet]{};
    f[0]=a;f[alphabet/2]=count;f[alphabet-1]=256-a-count;
    B buf[1024]{};Stack dst{buf+8};
#ifdef CMD_PEAK
    meta::encode<1,alphabet>(dst,f);
#else
    for(U v:f)dst.push(v+1,2*std::bit_width(v+1)-1);
#endif
    U used=8*dst.bytes+dst.used;dst.finish();
#ifdef CMD_PEAK
    U restored[alphabet];Source copy{buf+8,used};
    check(meta::decode<1,alphabet>(copy,restored) && !copy.bits && !memcmp(f,restored,sizeof(f)));
#endif
    Windows::Table old{};Pulse::Table fast{};
    Source x{buf+8,used},y=x;
    check(old.load<alphabet>(x) && Pulse::load<mode,alphabet>(fast,y));
    check(!x.bits && !y.bits);
    check(!memcmp(old.slots,fast.slot,sizeof(fast.slot)));++tables;
    // Compare both readers on all one-bit-short frequency payloads.
    Source shortInput{buf+8,used-1};
    bool valid=false;
    try{valid=Pulse::load<mode,alphabet>(fast,shortInput);}
    catch(const std::runtime_error&){}
    // Dropping a high bit could describe another valid model. In
    // that case require the reference to agree on all entries.
    Source other{buf+8,used-1};bool accepted=false;
    try{accepted=old.load<alphabet>(other);}
    catch(const std::runtime_error&){}
    check(valid==accepted);
    if(valid)check(other.bits==shortInput.bits && !memcmp(old.slots,fast.slot,sizeof(fast.slot)));
    else ++invalid;
}
#ifdef CMD_PEAK
template<U k>void reject(){
    for(U index=0;index<(1u<<std::bit_width(k-1));++index){
        B buf[1024]{};Stack dst{buf+8};
        U other=index?0:1;
        for(U i=0;i<k;++i)if(i!=index){
            U x=i==other?257:1;
            dst.push(x,2*std::bit_width(x)-1);
        }
        dst.push(index,std::bit_width(k-1));
        U n=8*dst.bytes+dst.used;dst.finish();
        Source s{buf+8,n},t=s;Windows::Table old{};Pulse::Table fast{};
        check(!Pulse::load<mode,k>(fast,s) && !old.load<k>(t));
    }
}
#endif
int main()try{
    static_assert(sizeof(Pulse)==sizeof(Windows));
#ifdef CMD_PEAK
    reject<23>();reject<36>();reject<53>();
#endif
    for(U a=0;a<256;++a)for(U count=1;count<=256-a;++count){
        B gold[256];U n=0;
        for(U s=0;s<256;++s){
            U j=State<8,4>::position(s);
            if(j>=a && j<a+count)gold[n++]=B(s);
        }
        check(n==count);
        interval<0>(a,count,gold);interval<1>(a,count,gold);
        interval<4>(a,count,gold);interval<5>(a,count,gold);
        compare<23>(a,count);compare<36>(a,count);compare<53>(a,count);
    }
    puts("orders,tables,shortRejected,bytes");
    printf("%u,%u,%u,%zu\n",checks,tables,invalid,sizeof(order::chart));return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
