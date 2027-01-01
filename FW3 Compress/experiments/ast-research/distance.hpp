// Private 4 MiB codec. Offsets >=2^23-3 cannot occur here, so the last
// nine symbols can describe short residuals. No changes to repeat codes.
namespace distance {
struct State{
    uint32_t extra[65536];
    unsigned profile=0,prior=0,decoded=0;
    uint64_t hits=0,bits=0,total=0;
};
static thread_local State state;
static unsigned shift(){
    constexpr unsigned table[]={0,2,3,4,5,6,8,0,0,0,0};
    return table[state.profile];
}
}
extern "C" unsigned labCode(unsigned base,unsigned code,unsigned i){
    auto& s=distance::state;
    if(i==0)s.prior=0;
    if(!s.profile || base<4)return code;
    unsigned d=base-3;
    auto prior=s.prior;
    s.prior=d;
    if(s.profile<=6){
        unsigned sh=distance::shift();
        if(d%(1u<<sh))return code;
        unsigned k=std::bit_width(d)-1;
        if(k<sh+5 || k>sh+13)return code;
        s.extra[i]=d>>sh;
        return k-sh+18;
    }
    if(!prior)return code;
    int delta=int(d)-int(prior);
    unsigned z=4+2*unsigned(delta<0?-delta:delta)-unsigned(delta<0);
    unsigned k=std::bit_width(z)-1;
    if(k>10 || k+(s.profile-6)*2>code)return code;
    s.extra[i]=z;
    return k+21;
}
extern "C" unsigned labBits(unsigned code){
    return code<23?code:code-(distance::state.profile<=6?18:21);
}
extern "C" unsigned labValue(unsigned code,unsigned base,unsigned index){
    return code<23?base:distance::state.extra[index];
}
extern "C" void labStart(){distance::state.decoded=0;}
extern "C" unsigned labDistance(unsigned code,unsigned v){
    auto& s=distance::state;
    ++s.total;
    if(code>=23){
        unsigned width=labBits(code);
        unsigned z=(1u<<width)+v;
        if(s.profile<=6)v=z<<distance::shift();
        else{
            z-=4;
            v=s.decoded+((z&1)?0u-((z+1)>>1):z>>1);
        }
        ++s.hits;
        s.bits+=std::bit_width(v+3)-1-width;
    }
    s.decoded=v;
    return v;
}
