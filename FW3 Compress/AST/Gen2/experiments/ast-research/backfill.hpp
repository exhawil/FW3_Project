// Additional writes only, after the paired lookup and the primary copy.
// Both parsers consume at least six bytes beyond the original probe.
// Every inserted position must be earlier than the next probe.
template<unsigned policy,class Put>
static inline void fillMatch(Put put,const BYTE* probe,const BYTE* after){
    if constexpr(policy==348)put(probe+2);
    if constexpr(policy==349)put(after-2);
    if constexpr(policy==350)put(after-1);
    if constexpr(policy==351)put(after-3);
    if constexpr(policy==352)put(after-4);
    // 353 intentionally makes no extra writes.
    if constexpr(policy==354){put(after-3);put(after-1);}
    if constexpr(policy==355){put(after-2);put(after-1);}
    if constexpr(policy==356){put(probe+2);put(after-1);}
    if constexpr(policy==357){put(probe+2);put(after-3);}
    if constexpr(policy==358){put(probe+2);put(after-4);}
    if constexpr(policy==359){put(after-6);put(after-2);}
    if constexpr(policy==360){put(probe+2);put(probe+3);}
    if constexpr(policy==361){put(after-5);put(after-1);}
    if constexpr(policy>=376 && policy<=389){
        if constexpr(policy!=383 && policy!=384)put(probe+2);
        if constexpr(policy==376 || policy==381 || policy==382)put(probe+3);
        if constexpr(policy==377 || policy==382 || policy==383 || policy==384)put(after-4);
        if constexpr(policy==378 || policy==380 || policy==382 || policy==383)put(after-3);
        if constexpr(policy==385)put(probe+(after-probe)/2);
        if constexpr(policy==386)put(after-5);
        if constexpr(policy==387 || policy==388 || policy==389){
            constexpr unsigned gap=policy==387?16:policy==388?32:64;
            if(after-probe>=gap){
                put(probe+gap/2);
                put(after-gap/4);
            }
        }
        put(after-2);
        if constexpr(policy>=379 && policy<=384)put(after-1);
    }
}
