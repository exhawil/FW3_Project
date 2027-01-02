#include "contrast.hpp"
#include "holes.hpp"
using namespace g4;
int main(int argc,char **argv) {
    return contrast(argc,argv,[](Contrast &c) {
        for(u32 method:{1u,2u,3u,0u}) for(u32 stride:{0u,2u})
            for(u32 log=0;log<=6;++log)
                c.measure(100*(1+method)+10*stride+log,[&](const Tape &x) {
                    return puncture(x,{log,stride,c.predict(x),method});
                },unpuncture,false);
    });
}
