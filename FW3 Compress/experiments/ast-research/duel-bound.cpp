#include "cmd-pulse.hpp"
#include "duel-order.hpp"
using namespace streamlab;
static State<8,4> encoder;
static Windows::Table baseline;
static Pulse::Table fast;
static B raw[4096],oracle[4096];
static W cases=0,invalid=0;
template<U j>void all(){
    constexpr U n=ladder::sizes[j];
    using Layout=tier::Layout<10>;
    constexpr const tier::Book* book=j==0?&Layout::gap:j==1?&Layout::zero:nullptr;
    auto compare=[&](Source a,bool valid){
        auto b=a;bool first;
        try{first=baseline.load<n,0,book,j==0>(a);}
        catch(const std::runtime_error&){first=false;}
        bool second=Pulse::load<3694724,n,3,book,j==0>(fast,b);
        check(first==valid && second==valid);
        if(valid){
            check(!a.bits && !b.bits);
            check(!std::memcmp(fast.slot,baseline.slots,sizeof(fast.slot)));
            ++cases;
        }else ++invalid;
    };
    U f[n]{};
    // Shift the nonzero pair through all possible positions. Use all
    // achievable ordered pairs, including a 256-slot single symbol.
    for(U a=0;a<=256;++a)for(U b=0;b<=256-a;++b){
        U at=1+(a*29+b*13)%(n-2);
        f[0]=256-a-b;f[at]=a;f[at+1]=b;
        std::copy_n(f,n,encoder.count);
        Stack main{raw+8},ref{oracle+8};
        encoder.setup<n>(main);ladder::write<11>(ref,f,j);
        auto bits=main.bytes*8+main.used;
        check(bits==ref.bytes*8+ref.used);
        auto sz=main.finish();
        check(sz==ref.finish() && !memcmp(raw+8,oracle+8,sz));
        compare({raw+8,bits},true);
        // Exact suffix of the stream with one bit removed at the
        // low end, leaving every preceding decoded field unchanged.
        for(U i=0;i<sz;++i)raw[8+i]=B((raw[8+i]>>1)|((i+1<sz?raw[9+i]:0)<<7));
        compare({raw+8,bits-1},false);
        f[at]=f[at+1]=0;
    }
    for(U a=1;a<=256;++a){
        U at=1+a%(n-2);
        f[at]=a;f[at+1]=257-a;
        Stack bad{raw+8};
        ladder::write<11>(bad,f,j);
        U bits=bad.bytes*8+bad.used;
        bad.finish();
        compare({raw+8,bits},false);
        f[at]=f[at+1]=0;
    }
}
int main()try{
    all<0>();all<1>();all<3>();
    puts("valid,invalid,slots");
    printf("%llu,%llu,%llu\n",cases,invalid,cases*256);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
