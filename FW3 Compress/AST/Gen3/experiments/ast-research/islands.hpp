// Trusted lab format. Separate sparse references from the Zstd literal path.
// One 24-bit count, then records (gap, length, source position) followed
// immediately by gap bytes. The remaining bytes are a verbatim suffix.
namespace islands {
static void put(Byte* p,size_t n){
    p[0]=Byte(n);p[1]=Byte(n>>8);p[2]=Byte(n>>16);
}
static size_t get(const Byte* p){return p[0]+(unsigned(p[1])<<8)+(unsigned(p[2])<<16);}
static uint64_t word(const Byte* p){uint64_t x;std::memcpy(&x,p,8);return x;}
static size_t leftMatch(const Byte* p,const Byte* q,size_t n){
    size_t i=0;
    if constexpr(std::endian::native==std::endian::little){
        for(;n-i>=8;i+=8){
            auto diff=word(p-i-8)^word(q-i-8);
            if(diff)return i+std::countl_zero(diff)/8;
        }
    }
    while(i<n && *(p-i-1)==*(q-i-1))++i;
    return i;
}
static size_t rightMatch(const Byte* p,const Byte* q,size_t n){
    size_t i=8;
    if constexpr(std::endian::native==std::endian::little){
        for(;n-i>=8;i+=8){
            auto diff=word(p+i)^word(q+i);
            if(diff)return i+std::countr_zero(diff)/8;
        }
    }
    while(i<n && p[i]==q[i])++i;
    return i;
}
template<unsigned mask>
static unsigned landmarks(const Byte* p){
    // A content-defined marker is stable across unaligned copies.
#if defined(__AVX2__) || defined(_M_AVX2)
    const auto x=_mm256_loadu_si256((const __m256i*)p);
    auto a=_mm256_and_si256(x,_mm256_set1_epi8(char(mask)));
    return unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(a,_mm256_setzero_si256())));
#else
    unsigned hits=0;
    for(unsigned i=0;i<32;++i)hits|=unsigned(!(p[i]&mask))<<i;
    return hits;
#endif
}
struct Plain {
    void operator()(Byte* dst,const Byte* src,size_t n)const{std::memcpy(dst,src,n);}
};
#include "budget-mini.hpp"
#ifdef LAB_MINI
// The filtered adapter owns this work area. It is idle on profile 42.
static thread_local Byte* recordBuffer=nullptr;
#endif
template<unsigned format>inline constexpr unsigned wireId= format<7?format:
    format==7 || format==12?2:format==9?6:format==10?0:4;
template<unsigned mask,unsigned log,unsigned minimum,bool tagged,unsigned format=0,
         auto ballot=landmarks<mask>,unsigned batch=1,class Copy=Plain>
static size_t encode(Input s,Output dst,std::span<uint32_t> table,Copy&& copy={}){
    expect(s.size()<=limit && dst.size()>=s.size()+3 && table.size()>=(1u<<log));
    std::fill_n(table.data(),1u<<log,0u);
    size_t anchor=0,used=3,count=0,previous=0;
    size_t recordBytes=0;
    const auto base=s.data();
    auto scan=[&](size_t pos){
        auto p=base+pos;
        auto key=word(p);
        const auto h=key*0x9e3779b185ebca87ULL;
        auto& cell=table[h>>(64-log)];
        const uint32_t old=cell;
        const uint32_t tag=tagged?(uint32_t(h>>9)&0xffc00000u):0;
        cell=tag|uint32_t(pos+1);
        if(!old || (old&0xffc00000u)!=tag)return;
        size_t prev=(old&0x3fffffu)-1;
        auto q=base+prev;
        if(key!=word(q))return;
        auto back=leftMatch(p,q,std::min(prev,pos-anchor));
        auto forward=rightMatch(p,q,s.size()-pos);
        if(back+forward<minimum)return;
        auto gap=pos-back-anchor;
        auto wr=dst.data()+used;
#ifdef LAB_MINI
        if constexpr(format>=7)wr=recordBuffer+recordBytes;
#endif
        size_t record=9;
        if constexpr(wireId<format>){
            static_assert(minimum>=12);
            record=mini::write<wireId<format>>(wr,gap,back+forward,pos-prev,previous);
            previous=pos-prev;
        }else{put(wr,gap);put(wr+3,back+forward);put(wr+6,prev-back);}
        if constexpr(format>=7)recordBytes+=record;
        else used+=record;
        if(gap)copy(dst.data()+used,base+anchor,gap);
        used+=gap;++count;
        anchor=pos+forward;
    };
    size_t i=0;
    while(i+39<=s.size()){
        if constexpr(batch>1){
            // Skip only wholly empty groups. A successful extension can
            // change the next vector boundary, so never queue future hits.
            while(i+batch*32+7<=s.size()){
                unsigned any=0;
                for(unsigned k=0;k<batch;++k)any|=ballot(base+i+32*k);
                if(any)break;
                i+=batch*32;
            }
            if(i+39>s.size())break;
        }
        auto bits=ballot(base+i);
        while(bits){
            auto pos=i+std::countr_zero(bits);
            bits&=bits-1;
            scan(pos);
            if(anchor>=i+32)break;
            if(anchor>pos)bits&=~0u<<unsigned(anchor-i);
        }
        i=std::max(i+32,anchor);
    }
    put(dst.data(),count);
    if(anchor<s.size())copy(dst.data()+used,base+anchor,s.size()-anchor);
    used+=s.size()-anchor;
#ifdef LAB_MINI
    if constexpr(format>=7)if(count){
        // Each match removed at least 12 bytes and needs at most 9.
        expect(used+recordBytes+3<=dst.size());
        std::memcpy(dst.data()+used,recordBuffer,recordBytes);
        put(dst.data()+used+recordBytes,recordBytes);
        used+=recordBytes+3;
    }
#endif
    return used;
}
template<unsigned format=0,class Copy=Plain>
static void decode(Input s,Output out,Copy&& copy={}){
    expect(s.size()>=3);
    auto count=get(s.data());s=s.subspan(3);
    Input table;
    if constexpr(format>=7){
        expect(count && s.size()>=3);
        auto bytes=get(s.last(3).data());
        s=s.first(s.size()-3);
        expect(bytes<=s.size() && count<=bytes/2);
        table=s.last(bytes);s=s.first(s.size()-bytes);
    }
    auto& stream=format>=7?table:s;
    size_t pos=0,previous=0;
    while(count--){
        size_t gap,n,from;
        if constexpr(wireId<format>){
            auto r=mini::read<wireId<format>>(stream,previous);
            gap=r.gap;n=r.length;previous=r.distance;
            expect(r.distance && r.distance<=pos+gap);
            from=pos+gap-r.distance;
        }else{
            expect(stream.size()>=9);
            gap=get(stream.data());n=get(stream.data()+3);from=get(stream.data()+6);
            stream=stream.subspan(9);
        }
        expect(gap<=s.size() && gap<=out.size()-pos);
        if(gap)copy(out.data()+pos,s.data(),gap);
        pos+=gap;s=s.subspan(gap);
        expect(n>=10 && n<=out.size()-pos && from<pos);
        // Copy only initialized history, including overlapping periodic repeats.
        size_t remaining=n;
        while(remaining){
            auto part=std::min(remaining,pos-from);
            std::memcpy(out.data()+pos,out.data()+from,part);
            pos+=part;remaining-=part;
        }
    }
    if constexpr(format>=7)expect(table.empty());
    expect(out.size()-pos==s.size());
    if(!s.empty())copy(out.data()+pos,s.data(),s.size());
}
static size_t pack(unsigned mode,Input s,Output d,std::span<uint32_t> table){
    switch(mode){
    case 139:return encode<255,14,12,false>(s,d,table);
    case 140:return encode<127,15,12,false>(s,d,table);
    case 141:return encode<63,16,12,false>(s,d,table);
    case 142:return encode<31,16,12,false>(s,d,table);
    case 143:return encode<127,15,12,true>(s,d,table);
    case 144:return encode<63,16,12,true>(s,d,table);
    case 145:return encode<31,16,12,true>(s,d,table);
    case 146:return encode<63,17,12,true>(s,d,table);
    case 147:return encode<63,16,32,true>(s,d,table);
    default:throw std::runtime_error("unknown profile");
    }
}
}
