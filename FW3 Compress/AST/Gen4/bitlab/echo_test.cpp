#include "engine.hpp"
#include "samples.hpp"
#include "echo.hpp"
namespace g4 {
void probe(Engine &engine,const std::vector<Tape> &x,const std::string &label) {
    const auto n=u32(x.size());
    std::vector<u32> base(n),cw(n),best(n),bytes(n);
    std::vector<Rhythm> rhythmOf(n);
    std::vector<Tape> b(n);
    std::vector<Hint> hints(n);
    auto temp=x;
    GpuTimes time;
    const auto h=engine.finder.run(x,{32,1,0},time);
    learnPairs(temp,h,hints);
    engine.cpu.work(n,[&](u32 i) {
        Work w;w.hint=hints[i];
        auto p=engine.compress(x[i],x[i],h[i],w);
        require(decode(p.data)==x[i]);
        base[i]=best[i]=u32(p.data.size());
        cw[i]=cadence(x[i],h[i]);
        rhythmOf[i]=rhythm(x[i],cw[i]?cw[i]:7);
    });
    u32 overall=0;
    std::array<u32,17> freq{};
    for(u32 i=0;i<n;++i) {overall+=base[i];++freq[cw[i]];}
    std::printf("%s %u\n periods",label.c_str(),overall);
    for(u32 j=0;j<=16;++j) if(freq[j]) std::printf(" %u*%u",j,freq[j]);
    std::puts("");
#if defined(G4_EVIDENCE)
    for(u32 evidence:{0u,1u,2u,4u,8u,3u,5u,6u,7u,15u}) {
        const u32 style=62;
#elif defined(G4_MOTION)
    for(u32 motion:{0u,1u,2u,4u,8u,3u,9u,11u,15u}) {
        const u32 style=62;
#elif defined(G4_CURSORS)
    for(u32 style:{30u,62u,94u,126u,158u,190u,222u,254u}) {
#elif defined(G4_OMIT)
    for(u32 style:{2u,6u,10u,14u,18u,22u,26u,30u}) {
#else
    for(u32 style=0;style<4;++style) {
#endif
#if !defined(G4_MOTION)
        const u32 motion=0;
#endif
#if !defined(G4_EVIDENCE)
        const u32 evidence=0;
#endif
        const auto t=now();
        engine.cpu.work(n,[&](u32 i) {b[i]=echo(x[i],rhythmOf[i],style,motion,evidence);});
        const auto t1=now();
        engine.cpu.work(n,[&](u32 i) {
            auto v=undoEcho(Envelope{0,x[i].n,0,std::move(b[i])},style>=4,motion!=0,evidence!=0);
            require(v==x[i]);
        });
        const auto t2=now();
        u32 sum=0,win=0,delta=0,active=0,chosen=0,extra=0;
        for(u32 i=0;i<n;++i) {
            const u32 size=overhead+byteCount(b[i].n);
            sum+=size;
            if(size<base[i]) {
                ++win;delta+=base[i]-size;
                if(cw[i]) {active+=base[i]-size;++chosen;}
            }
            if(size<best[i]) {extra+=best[i]-size;best[i]=size;}
        }
#if defined(G4_EVIDENCE)
        const auto variant=evidence;
#elif defined(G4_MOTION)
        const auto variant=motion;
#else
        const auto variant=style;
#endif
        std::printf(" %u %u %u %u %u %u %u %.2f %.2f\n",variant,sum,win,delta,chosen,active,extra,t1-t,t2-t1);
    }
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);Engine engine(20);
    for(u32 i=0;i<4;++i) probe(engine,sample(i,0,96,9,31),groups[i]);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
