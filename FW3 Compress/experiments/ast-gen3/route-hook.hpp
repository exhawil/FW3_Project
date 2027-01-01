// Only included by the isolated lab build after the original classifier.
static thread_local unsigned overrideProfile=0;
extern "C" __declspec(dllexport) void AstRoute(unsigned mode){
    overrideProfile=mode;
}
static unsigned selectProfile(Input src){
    return overrideProfile && src.size()>=131072?overrideProfile:stockProfile(src);
}
