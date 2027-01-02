#include "contrast.hpp"
#include "mirror.hpp"
using namespace g4;
int main(int argc,char **argv) {
    return contrast(argc,argv,[](Contrast &c) {
        for(u32 w:{2u,3u,4u,5u,6u,7u,8u,9u,10u,11u,12u,13u,14u,15u,16u,20u,24u,32u,64u}) {
            c.measure(100*w, [&](const Tape &x) {
                auto y=mirror(x,{w,0});
                return mirrorMesh(x,{w,0},c.predict(y));
            },undoMirrorMesh);
        }
        for(u32 id=0;id<16;++id) c.measure(8000+id,[&](const Tape &x) {
            return mirrorMesh(x,{8,0},id);
        },undoMirrorMesh,false);
    });
}
