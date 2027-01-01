// Specialize short independent groups. Write low 16 bits, then
// overwrite the second byte on a one-byte token. The output has
// room for two bytes per input and eight extra escape reads.
namespace duo {
static thread_local unsigned kernel;
extern "C" FWEXPORT void setDuoKernel(unsigned k){kernel=k;}
template<unsigned group,bool branched>
static inline size_t emit(Byte* out,const Byte* input,size_t n,const Byte* side,size_t m){
    size_t i=0,o=0,s=0;
    const auto table=book.atom;
    for(;i+group<=n;i+=group){
        unsigned v[group];
        for(unsigned j=0;j<group;++j)v[j]=table[input[i+j]];
        if constexpr(branched){
            for(unsigned j=0;j<group;++j){
                auto x=v[j];
                if(x==0x20000)x=side[s++];
                auto y=uint16_t(x);
                std::memcpy(out+o,&y,2);
                o+=1+(x>>16);
            }
        }else{
            unsigned count=0;
            for(unsigned j=0;j<group;++j){
                auto x=v[j];
                auto sub=side[s+(count>>8)];
                auto y=uint16_t(x==0x1000000?sub:x);
                std::memcpy(out+o+j+Byte(count),&y,2);
                count+=x>>16;
            }
            s+=count>>8;o+=group+Byte(count);
        }
        if(s>m)return size_t(-1);
    }
    for(;i<n;++i){
        auto v=table[input[i]];
        if(v==(branched?0x20000u:0x1000000u))v=side[s++];
        auto x=uint16_t(v);
        std::memcpy(out+o,&x,2);o+=1+(v>>16);
    }
    return s==m?o:size_t(-1);
}
}
