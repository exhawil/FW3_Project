#include "contrast.hpp"
#include "mirror.hpp"
using namespace g4;
int scalar(const Tape &x,u32 w,u32 off) {
    const Tape y=w==1?x:mirror(x,{w,off});
    std::array<int,1024> cnt{},sum{};
    for(u32 j=0;j<256;++j) {
        const u32 start=off+(j*(x.n-128)/256/w)*w;
        for(u32 b=0;b<32;++b) {
            const auto h=u32(y.at(start+b));
            cnt[h&1023]++;sum[h&1023]+=int((h>>10)&1)*2-1;
        }
    }
    int s=0;
    for(u32 i=0;i<1024;++i) s+=int((sum[i]*sum[i]-cnt[i])*int64_t(256)/(cnt[i]+8));
    return s;
}
int main(int argc,char **argv) {
    return contrast(argc,argv,[](Contrast &c) {
        std::vector<ScanResult> r(c.count);
        const auto t=now();scanMirrors(c.src,r.data());
        std::printf(" scan %.2f\n",now()-t);
        for(u32 i=0;i<c.count;++i) {
            const auto m=r[i].turn;
            require(r[i].original==scalar(c.src[i],1,0) && r[i].score==scalar(c.src[i],m.width,m.offset));
        }
        c.measure(1,[&](const Tape &x) {
            const auto &z=r[&x-c.src.data()];
            if(z.turn.valid()) return mirrorMesh(x,z.turn,c.predict(mirror(x,z.turn)));
            return mirrorMesh(x,{2,0},c.predict(x));
        },undoMirrorMesh);
        for(u32 i=0;i<c.count;++i) {
            const auto &z=r[i];
            std::printf(" r %u %u %u %d %d %u\n",i,z.turn.width,z.turn.offset,z.original,z.score,c.baseline[i]-c.best[i]);
        }
    });
}
