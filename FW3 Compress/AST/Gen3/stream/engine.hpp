#pragma once
#include "plan.hpp"
#include "borrow.hpp"
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <libdeflate.h>
namespace ast3 {
// A complete independent packet, including lengths and encoded checksum.
// The Duo payload includes the original checksum internally. New records
// append the original checksum before their data.
constexpr size_t header=20;
constexpr U magic=0x01334741;
inline uint64_t hash(View bytes,uint64_t seed=0){
    return XXH3_64bits_withSeed(bytes.data(),bytes.size(),seed);
}
struct Record{
    Kind kind;
    U n;
    View body;
};
inline Record read(View wire){
    need(wire.size()>=header && load(wire.data())==magic);
    auto n=load(wire.data()+4),field=load(wire.data()+8);
    U type=field>>24;
    need(type<=Short && n<=frame && (field&0xffffffu)==wire.size()-header && wire.size()<=header+room);
    auto body=wire.subspan(header);
    if(type==Direct){
        need(n>=131072 && n==body.size());
        return {Direct,n,body}; // verify while materializing the output
    }
    need(hash(body,(uint64_t(field)<<32)|n)==key(wire.data()+12));
    if(type==Duo)need(n>=131072 && body.size()>=11);
    else need(body.size()>=8);
    return {Kind(type),n,body};
}
inline size_t seal(Out out,Kind kind,U raw,size_t bytes){
    need(bytes<=room && out.size()>=header+bytes);
    auto p=out.data();
    U field=(U(kind)<<24)|U(bytes);
    put(p,magic);put(p+4,raw);put(p+8,field);
    put(p+12,hash(out.subspan(header,bytes),(uint64_t(field)<<32)|raw));
    return header+bytes;
}
// Keep the uncompressed bytes where Duo has already written them. The
// first 13 bytes are consumed by the end of the replacement header.
inline size_t direct(Out wire,U n,uint64_t digest){
    put(wire.data(),magic);
    put(wire.data()+4,n);put(wire.data()+8,(U(Direct)<<24)|n);
    put(wire.data()+12,digest^hash(wire.first(12)));
    return header+n;
}
inline uint64_t materialize(View x,Out y){
    need(x.size()==y.size() && x.size()>=131072);
#if defined(__AVX2__) || defined(_M_AVX2)
    // Keep the XXH3 stripe boundaries independent of the destination
    // alignment. Only stream entire cache lines and fence before publish.
    static_assert(XXH_STRIPE_LEN==64 && sizeof(XXH3_kSecret)==192 && XXH_SECRET_CONSUME_RATE==8);
    const auto n=x.size();
    const auto* p=x.data();auto* q=y.data();
    const auto* secret=XXH3_kSecret;
    alignas(64) xxh_u64 acc[XXH_ACC_NB]=XXH3_INIT_ACC;
    size_t shift=(-uintptr_t(q))&63;
    if(shift)std::memcpy(q,p,shift);
    size_t at=0,copied=shift;
    for(;n-at>1024;at+=1024){
        if(n-at>=5120)_mm_prefetch((const char*)(p+at+4096),_MM_HINT_T0);
        XXH3_accumulate(acc,p+at,secret,16);
        XXH3_scrambleAcc(acc,secret+128);
        if(n-copied>=1024){
            for(size_t b=0;b<1024;b+=64){
                auto src=(const __m256i*)(p+copied+b);
                auto dst=(__m256i*)(q+copied+b);
                _mm256_stream_si256(dst,_mm256_loadu_si256(src));
                _mm256_stream_si256(dst+1,_mm256_loadu_si256(src+1));
            }
            copied+=1024;
        }
    }
    if(copied<n)std::memcpy(q+copied,p+copied,n-copied);
    XXH3_accumulate(acc,p+at,secret,(n-at-1)/64);
    XXH3_accumulate_512(acc,p+n-64,secret+128-XXH_SECRET_LASTACC_START);
    _mm_sfence();
    return XXH3_finalizeLong_64b(acc,secret,n);
#else
    std::memcpy(y.data(),x.data(),x.size());
    return hash(x);
#endif
}
inline void expand(View seed,Out y){
    need(!seed.empty() && seed.size()<=65536 && seed.size()<=y.size()/2);
    if(seed.size()==1){std::memset(y.data(),seed[0],y.size());return;}
    std::memcpy(y.data(),seed.data(),seed.size());
    for(size_t i=seed.size();i<y.size();i*=2)
        std::memcpy(y.data()+i,y.data(),std::min(i,y.size()-i));
}
inline void ramp(Out y,U a,U d){
    need(y.size()>=64 && !(y.size()%4));
    size_t i=0;
#if defined(__AVX2__) || defined(_M_AVX2)
    auto step=_mm256_set1_epi32(int(8*d));
    auto next=_mm256_add_epi32(_mm256_set1_epi32(int(a)),
        _mm256_mullo_epi32(_mm256_set1_epi32(int(d)),_mm256_setr_epi32(0,1,2,3,4,5,6,7)));
    for(;i+32<=y.size();i+=32){
        _mm256_storeu_si256((__m256i*)(y.data()+i),next);
        next=_mm256_add_epi32(next,step);
    }
    a+=U(i/4)*d;
#endif
    for(;i<y.size();i+=4,a+=d)put(y.data()+i,a);
}
inline void slide(Out y,size_t start,size_t distance,size_t len){
    need(distance && distance<=start && start<=y.size() && len<=y.size()-start);
    while(len){
        size_t n=std::min(distance,len);
        std::memcpy(y.data()+start,y.data()+start-distance,n);
        len-=n;start+=n;distance+=n;
    }
}
inline Links parseLinks(View wire,size_t n){
    need(wire.size()>=header+35 && n<=frame && load(wire.data()+4)==n);
    Links links;
    if(wire[11]==Linked)links.count=1;
    else{
        need(wire[11]==Bundle);
        links.count=load(wire.last(4).data());
        need(links.count>=2 && links.count<=Links::limit);
    }
    need(wire.size()>=header+11+links.trailer());
    auto p=wire.last(links.trailer()).data();
    links.check=key(p);p+=8;
    for(U i=0;i<links.count;++i,p+=16){
        auto& b=links.spans[i];
        b={load(p),load(p+4),load(p+8),load(p+12)};
        links.length+=b.length;
    }
    links.validate(n);
    return links;
}
// Keep the largest gap in place. Move the gaps on each side toward
// it during compaction and away from it when opening the holes again.
struct Gaps {
    struct Range{U original,packed,len;};
    std::array<Range,Links::limit+1> r;
    U count,pivot=0,offset=0;
    Gaps(const Links& links,U n):count(links.count+1){
        U pos=0,packed=0;
        for(U i=0;i<count;++i){
            U end=i==links.count?n:links.spans[i].dst;
            r[i]={pos,packed,end-pos};
            if(r[i].len>r[pivot].len)pivot=i;
            packed+=end-pos;
            if(i<links.count)pos=end+links.spans[i].length;
        }
        offset=r[pivot].original-r[pivot].packed;
    }
    void shift(B* data,bool opening)const{
        auto move=[&](U i){
            auto [from,to,n]=r[i];
            if(!n)return;
            to+=offset;
            if(opening)std::swap(from,to);
            std::memmove(data+to,data+from,n);
        };
        if(opening){
            for(U i=0;i<pivot;++i)move(i);
            for(U i=count-1;i>pivot;--i)move(i);
        }else{
            for(U i=pivot;i>0;--i)move(i-1);
            for(U i=pivot+1;i<count;++i)move(i);
        }
    }
};
template<class Base>
struct Engine{
    Base base;
    Scout scout;
    std::unique_ptr<B[]> residualBytes;
    PagePlan map;
    std::vector<B> temp;
    explicit Engine(auto& backend):base(backend){}
    size_t compress(View x,Out y,Out writable){
        if constexpr(requires {base.pack(x,y,writable);})return base.pack(x,y,writable);
        else return base.pack(x,y);
    }
    size_t link(View x,Out wire,const Links& links,Out disposable={}){
        need(wire.size()>=header+room);
        links.validate(x.size());
        const auto digest=hash(x);
        const auto left=x.size()-links.length;
        Gaps gaps(links,U(x.size()));
        View residual;
        if(!disposable.empty()){
            need(disposable.data()==x.data() && disposable.size()==x.size());
            gaps.shift(disposable.data(),false);
            residual=disposable.subspan(gaps.offset,left);
        }else{
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto gap=residualBytes.get();
            for(U i=0;i<gaps.count;++i){
                auto [from,to,n]=gaps.r[i];
                if(n)std::memcpy(gap+to,x.data()+from,n);
            }
            residual={gap,left};
        }
        auto writable=disposable.empty()?Out{}:disposable.subspan(gaps.offset,left);
        size_t z=compress(residual,wire.subspan(header,room),writable);
        need(z<=room-links.trailer());
        auto p=wire.data()+header+z;
        put(p,digest);p+=8;
        for(U i=0;i<links.count;++i,p+=16){
            auto b=links.spans[i];
            put(p,b.back);put(p+4,b.src);put(p+8,b.dst);put(p+12,b.length);
        }
        if(links.count>1)put(p,links.count);
        return seal(wire,links.count>1?Bundle:Linked,U(x.size()),links.trailer()+z);
    }
    void residual(View wire,Out y,const Links& links){
        auto [kind,n,s]=read(wire);
        need((kind==Linked || kind==Bundle) && n==y.size());
        Gaps gaps(links,n);
        base.unpack(s.first(s.size()-links.trailer()),y.subspan(gaps.offset,n-links.length));
        gaps.shift(y.data(),true);
    }
    size_t encode(View x,Out wire,Plan p,bool pages,size_t* skip=nullptr,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        if(skip)*skip=0;
        need(x.size()<=frame && wire.size()>=header+room);
        auto out=wire.subspan(header,room);
        U n=U(x.size());
        auto finish=[&](Kind k,size_t z){return seal(wire,k,n,z);};
        if(confirm(x,p)){
            put(out.data(),hash(x));
            if(p.kind==Cycle){
                std::memcpy(out.data()+8,x.data(),p.param);
                return finish(Cycle,p.param+8);
            }
            put(out.data()+8,load(x.data()));put(out.data()+12,p.param);
            return finish(Linear,16);
        }
        if(p.kind==Cycle){
            // Predictor is the already decoded byte one period behind.
            // Losing a speculative anchor can only force a fallback.
            const size_t d=p.param;
            size_t pos=12+d,cap=n/32;
            if(pos+5<=cap){
                for(size_t at=d;at<n && pos<=cap;){
                    size_t stop=std::min<size_t>(at+1024,n);
                    if(std::memcmp(x.data()+at,x.data()+at-d,stop-at)){
                        for(size_t i=at;i<stop && pos<=cap;++i)if(x[i]!=x[i-d]){
                            put(out.data()+pos,U(i));out[pos+4]=x[i];pos+=5;
                        }
                    }
                    at=stop;
                }
                if(pos<=cap){
                    put(out.data(),hash(x));put(out.data()+8,p.param);
                    std::memcpy(out.data()+12,x.data(),d);
                    return finish(Repair,pos);
                }
            }
        }
        if(pages && p.inspect && x.size()>=page*2 && map.plan(x)){
            auto prefix=13+map.used*6;
            bool direct=weight(x)<=4*n;
            if(!direct && temp.empty())temp.resize(frame+room);
            B* literals=direct?out.data()+prefix:temp.data();
            size_t taken=0,pos=0;
            put(out.data(),hash(x));put(out.data()+8,U(map.used));
            auto table=out.data()+13;
            for(size_t i=0;i<map.used;++i){
                auto [start,from,count]=map.edits[i];
                put(table+6*i,start);put(table+6*i+2,from);put(table+6*i+4,count);
                size_t gap=start*page-pos;
                std::memcpy(literals+taken,x.data()+pos,gap);
                taken+=gap;pos=(start+count)*page;
            }
            std::memcpy(literals+taken,x.data()+pos,n-pos);taken+=n-pos;
            need(taken==n-map.removed);
            if(direct){out[12]=0;return finish(Pages,prefix+taken);}
            size_t z=taken>=131072?base.pack({temp.data(),taken},{temp.data()+frame,room}):0;
            bool compact=z && z<taken;
            out[12]=compact;
            auto size=compact?z:taken;
            need(size+prefix<=room);
            std::memcpy(out.data()+prefix,temp.data()+(compact?frame:0),size);
            return finish(Pages,prefix+size);
        }
        if(n>=131072){
            size_t z=0;
            if(defer){
                need(skip && writable.empty());
                z=base.pack(x,out,writable,true,predicted,landed);
            }else z=compress(x,out,writable);
            if(skip && z==n+13 && out[0]==151 && load(out.data()+9)==139){
                *skip=13;
                return direct(wire.subspan(13),n,key(out.data()+1));
            }
            if(z)return finish(Duo,z);
        }
        put(out.data(),hash(x));
        if(n>=96 && n<131072){
            auto codec=libdeflate_alloc_compressor(4);
            if(codec){
                auto z=libdeflate_deflate_compress(codec,x.data(),n,out.data()+8,n-1);
                libdeflate_free_compressor(codec);
                if(z)return finish(Short,z+8);
            }
        }
        if(n)std::memcpy(out.data()+8,x.data(),n);
        return finish(Raw,n+8);
    }
    void decode(View wire,Out y){
        auto [kind,n,s]=read(wire);
        need(n==y.size());
        if(kind==Direct){
            auto expected=key(wire.data()+12)^hash(wire.first(12));
            need(materialize(s,y)==expected);return;
        }
        if(kind==Duo){base.unpack(s,y);return;}
        const auto original=key(s.data());
        s=s.subspan(8);
        switch(kind){
        case Short:{
            need(n>=96 && n<131072 && !s.empty() && s.size()<n);
            auto reader=libdeflate_alloc_decompressor();
            if(!reader)throw std::bad_alloc();
            size_t consumed=0;
            auto rc=libdeflate_deflate_decompress_ex(reader,s.data(),s.size(),y.data(),n,&consumed,nullptr);
            libdeflate_free_decompressor(reader);
            need(rc==LIBDEFLATE_SUCCESS && consumed==s.size());
            break;
        }
        case Raw:
            need(s.size()==n);
            if(n)std::memcpy(y.data(),s.data(),n);
            break;
        case Cycle:expand(s,y);break;
        case Linear:
            need(s.size()==8);
            ramp(y,load(s.data()),load(s.data()+4));break;
        case Repair:{
            need(s.size()>=4);
            size_t step=load(s.data());s=s.subspan(4);
            need(step && step<=65536 && step<=n/2 && step<s.size() && (s.size()-step)%5==0);
            std::memcpy(y.data(),s.data(),step);s=s.subspan(step);
            size_t pos=step;
            while(!s.empty()){
                size_t ix=load(s.data());need(ix>=pos && ix<n);
                slide(y,pos,step,ix-pos);
                y[ix]=s[4];pos=ix+1;s=s.subspan(5);
            }
            slide(y,pos,step,n-pos);break;
        }
        case Pages:{
            need(s.size()>=5);
            auto k=load(s.data());B method=s[4];
            need(k && k<=n/page && method<=1 && s.size()>=5+6*k);
            auto data=s.subspan(5+6*k);
            size_t pos=0,removed=0;
            for(size_t i=0;i<k;++i){
                auto q=s.data()+5+6*i;
                auto& e=map.edits[i];
                e={get<uint16_t>(q),get<uint16_t>(q+2),get<uint16_t>(q+4)};
                need(e.first>=pos && e.from<e.first && e.count && e.first+e.count<=n/page);
                pos=e.first+e.count;removed+=page*e.count;
            }
            size_t left=n-removed;
            if(method){
                need(left>=131072 && data.size()>=11 && data.size()<left);
                if(temp.empty())temp.resize(frame+room);
                base.unpack(data,{temp.data(),left});
                data={temp.data(),left};
            }
            need(data.size()==left);
            pos=0;
            for(size_t i=0;i<k;++i){
                auto [start,from,count]=map.edits[i];
                auto gap=start*page-pos;
                need(data.size()>=gap);
                std::memcpy(y.data()+pos,data.data(),gap);
                data=data.subspan(gap);
                slide(y,page*start,page*(start-from),page*count);
                pos=page*(start+count);
            }
            need(data.size()==n-pos);
            std::memcpy(y.data()+pos,data.data(),data.size());break;
        }
        default:need(false);
        }
        need(hash(y)==original);
    }
};
}
