#pragma once
// Shared experimental frame path for the instrumented driver and the
// frozen benchmark adapter. The wrapper identifies the inverse filter.
namespace filtered {
static thread_local Byte* exclusive;
static thread_local size_t exclusiveSize;
static size_t pack(unsigned mode,ZSTD_CCtx* enc,std::vector<uint32_t>& positions,
                   Output scratch,Input s,Output dst,bool parallel){
    expect(s.size()<=limit && scratch.size()>=s.size() && dst.size()>10);
    const unsigned variant=mode;
    const unsigned tune=mode>=545?534:mode==490?488:mode;
    if(mode==490)mode=466;
    uint64_t digest=0;
    const unsigned minCoverage=mode>=485?25:0;
    if(mode>=545)mode=mode==545?473:mode==546?475:481;
    else if(mode>=485)mode=mode==485?475:483;
    unsigned policy=mode>=473?mode:420;
    if(mode>=473)mode=466;
    if(selectProfile(s)!=74)return mix::seal(enc,positions,s,dst,420,214,parallel);
    auto tmp=scratch.first(s.size());
    size_t extra=0;
    if(mode<=460)targets::filter<false>(mode,s,tmp);
    else{
        extra=targets::mapBytes(mode,s.size());
        expect(dst.size()>10+extra);
        auto map=dst.subspan(9,extra);
        unsigned hits=0;
        bool active;
        MEASURE_STEP(7,active=targets::choose(mode,s,map,minCoverage,variant>=548?&hits:nullptr));
        if(active && variant>=548)policy=targets::selectSearch(variant,hits,s.size());
        if(!active || !policy){
            if(variant>=566 && variant<=603){
                struct Clear {~Clear(){mix::researchSplit(0);}} clear;
                mix::researchSplit(variant);
                return mix::seal(enc,positions,s,dst,316,214,parallel);
            }
            return mix::seal(enc,positions,s,dst,420,214,parallel);
        }
        if(variant==573 && s.data()==exclusive && s.size()==exclusiveSize)tmp={exclusive,exclusiveSize};
        if(tune>=487)MEASURE_STEP(8,digest=targets::striped<false>(s,tmp,map,tune));
        else{
            std::memcpy(tmp.data(),s.data(),s.size());
            targets::apply<false>(mode,map,tmp);
        }
    }
    struct Clear {~Clear(){mix::researchSplit(0);}} clear;
    mix::researchSplit(policy);
    const unsigned matcher=variant>=566 && variant<=603?290:285;
    auto bytes=mix::pack(enc,positions,tmp,dst.subspan(9+extra),74,matcher,true);
    dst[0]=Byte(224+mode-447);
    if(tune<487)digest=XXH3_64bits(s.data(),s.size());
    for(unsigned j=0;j<8;++j)dst[j+1]=Byte(digest>>(8*j));
    return bytes+9+extra;
}
static void unpack(unsigned tune,ZSTD_DCtx* dec,Output scratch,Input s,Output d){
    expect(s.size()>10 && ((s[0]>=224 && s[0]<=249) || s[0]==130) && scratch.size()>=d.size());
    expect(d.size()<=limit);
    const unsigned id=s[0]<224?466:447+s[0]-224;
    const size_t extra=id>=461?targets::mapBytes(id,d.size()):0;
    expect(s.size()>10+extra && s[9+extra]==175);
    if(tune>=545 && tune<=603)tune=534;
    const bool fused=id==466 && tune>=487 && tune<=544;
    auto tmp=fused && tune==489?scratch.first(d.size()):d;
    expect(checked(ZSTD_decompressDCtx(dec,tmp.data(),tmp.size(),s.data()+10+extra,s.size()-10-extra))==d.size());
    uint64_t digest;
    if(fused)MEASURE_STEP(9,digest=targets::striped<true>(tmp,d,s.subspan(9,extra),tune==490?488:tune));
    else{
        if(extra)targets::apply<true>(id,s.subspan(9,extra),d);
        else targets::filter<true>(id,d,d);
        digest=XXH3_64bits(d.data(),d.size());
    }
    for(unsigned j=0;j<8;++j)expect(Byte(digest>>(8*j))==s[j+1]);
}
}
