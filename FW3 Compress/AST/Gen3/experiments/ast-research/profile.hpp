#pragma once
static unsigned stockProfile(Input src){
    if(src.size()<4096)return 1;
    // Sample 16 windows. Avoid a single file header dominating a mixed block.
    unsigned counts[16]={},printable=0;
    for(unsigned j=0;j<16;++j){
        auto part=src.subspan((src.size()-128)*j/15,128);
        for(auto b:part){
            ++counts[b>>4];
            printable+=unsigned(b-32)<95;
        }
    }
    unsigned spread=0;
    for(auto n:counts){
        int delta=int(n)-128;
        spread+=unsigned(delta*delta);
    }
    if(spread<8192)return 42;
    if(printable>1536)return 77;
    return 74;
}

// Only included by the isolated lab build after the original classifier.
static thread_local unsigned overrideProfile=0;
extern "C" __declspec(dllexport) void AstRoute(unsigned mode){
    overrideProfile=mode;
}
static unsigned selectProfile(Input src){
    return overrideProfile && src.size()>=131072?overrideProfile:stockProfile(src);
}
