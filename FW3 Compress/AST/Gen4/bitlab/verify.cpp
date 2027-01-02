#include "archive.hpp"
#include "samples.hpp"
#include "selection.hpp"
namespace g4 {
u64 rejected,good,arithmetic;
template<class F> void mustFail(F f) {
    try {f();} catch(const std::runtime_error&) {++rejected;return;}
    throw std::runtime_error("negative case unexpectedly decoded");
}
void checks() {
    std::mt19937 rng(5070);
    for(u32 d=1;d<scale;++d) {
        for(u32 i=0;i<1024;++i) {
            u32 x=rng()&0x7fffffff;
            if(i<3) x=0x7fffffffu-i;
            if(i>=3 && i<6) x=(0x7fffffffu/d)*d-(i-3);
            require(quotient(x,d)==x/d);++arithmetic;
        }
    }
    for(u32 n=0;n<800;++n) {
        const auto src=noise(n,rng());
        for(u32 origin=0;origin<8;++origin) {
            const auto t=shifted(src,origin,bool(rng()&1));
            require(src==t);
            auto p=seal(t,t,Raw);
            require(decode(p.data)==src);
            ++good;
        }
        for(u32 j=0;j<3 && n>0;++j) {
            const u32 d=1+rng()%n,len=rng()%1024;
            auto a=src,b=src;
            a.copy(d,len);
            for(u32 i=0;i<len;++i) b.put(b.at(b.n-d),1);
            require(a==b);
            ++good;
        }
        if(n>=2) {
            u32 a=rng()%n,b=rng()%n,expected=0;
            u32 cap=std::min(a,b);
            while(expected<cap && ((src.at(a-1-expected)^src.at(b-1-expected))&1)==0) ++expected;
            require(suffix(src,a,b,cap)==expected);
            ++good;
        }
    }
}
void frameErrors() {
    std::mt19937 rng(23);
    for(u32 n:{0u,1u,3u,7u,8u,9u,31u,64u,127u,257u,511u,1024u,4094u,frameBits-3,frameBits}) {
        const auto x=noise(n,n);
        const auto p=seal(x,x,Raw);
        Bytes b=p.data;
        for(u32 i=0;i<std::min(256u,u32(b.size())*8);++i) {
            const u32 at=rng()%b.size();
            const u8 mask=u8(1u<<(rng()&7));
            b[at]^=mask;
            mustFail([&]{decode(b);});b[at]^=mask;
        }
        for(size_t j=0;j<b.size();j+=std::max(size_t(1),b.size()/64))
            mustFail([&]{decode(View(b).first(j));});
        if(n&7) {
            b[b.size()-5]|=128;
            little(b,u32(b.size()-4),crc32c(View(b).first(b.size()-4)),4);
            mustFail([&]{decode(b);});
        }
    }
    // Syntactically protected but inconsistent metadata, using tiny valid allocations.
    for(u32 mode=1;mode<MaxMode;++mode) {
        for(u32 i=0;i<128;++i) {
            auto x=noise(513,7);
            auto b=noise(1+rng()%512,rng());
            const auto p=seal(x,b,mode);
            mustFail([&]{decode(p.data);});
        }
    }
}
void shared() {
    const auto x=noise(frameBits,459023),y=noise(frameBits,56781);
    const auto p=seal(x,x,Raw),q=seal(y,y,Raw);
    const auto empty=join({},0);
    require(restore(empty,1).empty());
    auto file=join({p,q},blockBytes*2);
    auto copy=restore(file,2);
    const auto a=x.bytes(),b=y.bytes();
    require(std::equal(a.begin(),a.end(),copy.begin()) && std::equal(b.begin(),b.end(),copy.begin()+blockBytes));
    good+=2;
    std::swap_ranges(file.begin()+archiveHeader,file.begin()+archiveHeader+p.data.size(),
                     file.begin()+archiveHeader+p.data.size());
    mustFail([&]{restore(file,1);});
    for(u32 i=0;i<128;++i) mustFail([&]{restore(View(file).first(i),1);});
    Removal r;
    r.tier=1;
    r.pieces.push_back({0,0,frameBits});
    auto ext=seal(x,wrap(r,Raw,Tape()),External);
    file=join({p,ext},blockBytes*2);
    auto out=restore(file,1);
    require(std::equal(a.begin(),a.end(),out.begin()+blockBytes));
    ++good;
    mustFail([&]{restore(join({ext,p},blockBytes*2),1);});
    r.pieces[0].source=frameBits;
    auto bad=seal(x,wrap(r,Raw,Tape()),External);
    mustFail([&]{restore(join({p,bad},blockBytes*2),1);});
    mustFail([&]{restore(join({p,ext,bad},blockBytes*3),1);});
    r.tier=2;
    auto deep=seal(x,wrap(r,Raw,Tape()),External);
    const auto good3=join({p,ext,deep},blockBytes*3);
    require(restore(good3,2)==restore(good3,1));++good;
    r.pieces[0].source=1;
    bad=seal(x,wrap(r,Raw,Tape()),External);
    mustFail([&]{restore(join({p,bad},blockBytes*2),1);});
    r.pieces[0].source=0;
    r.pieces[0].len--;
    bad=seal(x,wrap(r,Raw,Tape()),External);
    mustFail([&]{restore(join({p,bad},blockBytes*2),1);});
    auto damaged=good3;
    damaged[archiveHeader+16]^=1;
    mustFail([&]{restore(damaged,2);});
    auto changed=good3;
    changed[12]^=128;
    mustFail([&]{restore(changed,2);});
}
void rhythms() {
    std::mt19937 rnd(165418);
    for(u32 w=2;w<=16;++w) for(u32 phase=0;phase<w;++phase) {
        const Rhythm cycle{w,phase};
        for(u32 n:{phase,phase+1,phase+w,phase+w*2-1,3171u+w,3897u+w,5171u+w}) {
            const auto x=n>4000?repeats(w*11,n,rnd()):noise(n,rnd());
            for(u32 style:{2u,30u,62u,254u}) {
                auto b=echo(x,cycle,style);
                require(undoEcho(Envelope{0,n,0,std::move(b)},style>=4)==x);
                ++good;
            }
            const auto a=trusted<3>(x,cycle),b=trusted<7>(x,cycle);
            require(undoTrusted<3>({Trust,n,0,a})==x && undoTrusted<7>({HistTrust,n,0,b})==x);
            good+=2;
            if(b.n<=n) {
                const auto pk=seal(x,b,HistTrust);
                require(decode(pk.data)==x);++good;
                auto f=pk.data;
                for(u32 k=0;k<8;++k) {
                    const auto i=12+(rnd()%byteCount(b.n));
                    f[i]^=u8(1u<<(rnd()%8));
                    mustFail([&]{decode(f);});
                    f=pk.data;
                }
                auto shortened=b;shortened.n-=1;
                auto pk2=seal(x,shortened,HistTrust);
                mustFail([&]{decode(pk2.data);});
            }
        }
    }
    for(u32 w:{2u,3u,5u,7u,8u,11u,12u,13u,15u,16u}) {
        const auto x=noise(frameBits,rnd());
        const auto b=trusted<7>(x,{w,w-1});
        require(undoTrusted<7>({HistTrust,frameBits,0,b})==x);
        ++good;
    }
}
void templates() {
    for(u32 k=0;k<96;++k) {
        const auto x=repeats(1+k*7,8190-k,k+1301);
        Plan p;
        const u32 d=1+k*7;
        p.phrases.push_back({d,d,x.n-d,0});
        for(u32 law=0;law<16+std::size(tiers);++law) {
            const auto b=weave(x,p,7,false,15,nullptr,law);
            const auto env=Envelope{law>=16?Blended:law?Joined:Script,x.n,x.crc(),b};
            require(unweave(env)==x);++good;
        }
    }
}
}
#include "verify_extended.hpp"
#include "verify_lattice.hpp"
#include "verify_motion.hpp"
int main() try {
    using namespace g4;
    checks();frameErrors();shared();templates();rhythms();
    verifyTurns();verifyWide();
    verifyCloud();verifyMasks();verifySectors();
    verifyMotion();
    std::printf("valid=%llu refused=%llu divisions=%llu\n",good,rejected,arithmetic);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
