#pragma once
// Research only. All model state comes from the stream or prior decoded bytes.
#include <array>
#include <bit>
namespace lab {
inline size_t zip(In s,Out d){
    size_t n=ZSTD_compress(d.data(),d.size(),s.data(),s.size(),1);
    check(!ZSTD_isError(n));return n;
}
inline void unzip(In s,Out d){check(ZSTD_decompress(d.data(),d.size(),s.data(),s.size())==d.size());}

// A two-context predictor. Use a byte of confidence per long context.
// Prediction errors are modular, so every possible input is reversible.
template<bool inverse>
void predict(In s,Out d){
    std::array<B,256> shortModel{};
    struct Cell{B value,score;};
    std::array<Cell,65536> longModel{};
    unsigned history=0;
    for(size_t i=0;i<s.size();++i){
        auto& a=shortModel[history&255];
        auto& b=longModel[history];
        B guess=b.score?b.value:a;
        B x=inverse?B(s[i]+guess):s[i];
        d[i]=inverse?x:B(x-guess);
        if(b.value==x)b.score=B(std::min(3,b.score+1));
        else {if(b.score)--b.score;b.value=x;}
        a=x;history=((history<<8)+x)&65535;
    }
}

// Split branch displacement bytes into four planes. The opcode stays in
// the main stream. Parsing is determined only by that stream and raw size.
inline size_t branches(In s,Out d){
    size_t count=0;
    for(size_t i=0;i+5<=s.size();++i)if((s[i]&254)==232){++count;i+=4;}
    size_t body=s.size()-4*count,k=0,j=0;
    for(size_t i=0;i<s.size();){
        B x=d[j++]=s[i++];
        if((x&254)!=232 || s.size()-i<4)continue;
        uint32_t w=0;
        for(unsigned b=0;b<4;++b)w|=uint32_t(s[i+b])<<(8*b);
        w+=uint32_t(i+4);
        for(unsigned b=0;b<4;++b)d[body+count*b+k]=B(w>>(8*b));
        i+=4;++k;
    }
    check(k==count && j==body);return count;
}
inline void unbranch(In s,Out d,size_t count){
    check(count<=s.size()/5);
    size_t body=s.size()-4*count,k=0,j=0;
    for(size_t i=0;i<d.size();){
        check(j<body);B x=d[i++]=s[j++];
        if((x&254)!=232 || d.size()-i<4)continue;
        check(k<count);uint32_t w=0;
        for(unsigned b=0;b<4;++b)w|=uint32_t(s[body+count*b+k])<<(8*b);
        w-=uint32_t(i+4);
        for(unsigned b=0;b<4;++b)d[i+b]=B(w>>(8*b));
        i+=4;++k;
    }
    check(k==count && j==body);
}

// Select a previous page with a sparse content sketch. Each window casts
// one vote via its minimum 8-byte fingerprint. Avoid counting a key twice
// by replacing its owner on the first observation in the current page.
struct Library {
    static constexpr size_t page=128*1024;
    struct Entry{uint32_t key,owner;};
    std::vector<Entry> table=std::vector<Entry>(65536);
    std::vector<unsigned> votes;
    unsigned select(In s,unsigned i,unsigned interval=256,unsigned width=256){
        votes.resize(i+1);
        unsigned selected=0,best=2;
        for(size_t p=0;p+256<=s.size();p+=interval){
            uint64_t key=UINT64_MAX;
            for(size_t j=0;j<width;j+=8){
                uint64_t v=get64(s.data()+p+j);
                key=std::min(key,(v^(v>>29))*uint64_t(0x9e3779b185ebca87ULL));
            }
            key^=key>>32;
            auto& e=table[key&65535];
            if(e.owner && e.owner!=i+1 && e.key==uint32_t(key)){
                unsigned v=++votes[e.owner-1];
                if(v>best){best=v;selected=e.owner;}
            }
            e={uint32_t(key),i+1};
        }
        std::fill(votes.begin(),votes.end(),0u);
        return selected;
    }
};
inline size_t pageSize(int id){
    if(id==12 || id==19)return 1u<<20;
    if(id==17)return 1u<<18;
    if(id==18)return 1u<<19;
    return Library::page;
}
inline size_t pages(int id,In s,Out d){
    std::unique_ptr<ZSTD_CCtx,decltype(&ZSTD_freeCCtx)> c(ZSTD_createCCtx(),ZSTD_freeCCtx);
    check(bool(c));std::unique_ptr<Library> lib;
    if(id==10 || id>=14)lib=std::make_unique<Library>();
    check(!ZSTD_isError(ZSTD_CCtx_setParameter(c.get(),ZSTD_c_compressionLevel,1)));
    if(id==16)check(!ZSTD_isError(ZSTD_CCtx_setParameter(c.get(),ZSTD_c_windowLog,18)));
    const size_t unit=pageSize(id);
    size_t pos=0;
    for(size_t at=0;at<s.size();at+=unit){
        auto block=s.subspan(at,std::min(unit,s.size()-at));
        unsigned ref=lib?lib->select(block,unsigned(at/unit),id==15?2048:256,id==20?32:256):0;
        if(id==13 || (id==14 && !ref))ref=unsigned(at/unit);
        In dict=ref?s.subspan((ref-1)*unit,unit):In{};
        check(d.size()-pos>=8);
        check(!ZSTD_isError(ZSTD_CCtx_refPrefix(c.get(),dict.data(),dict.size())));
        size_t z=ZSTD_compress2(c.get(),d.data()+pos+8,d.size()-pos-8,
                   block.data(),block.size());
        check(!ZSTD_isError(z));
        put64(d.data()+pos,(uint64_t(ref)<<32)|z);pos+=8+z;
    }
    return pos;
}
inline void unpages(int id,In s,Out d){
    std::unique_ptr<ZSTD_DCtx,decltype(&ZSTD_freeDCtx)> c(ZSTD_createDCtx(),ZSTD_freeDCtx);
    check(bool(c));const size_t unit=pageSize(id);
    for(size_t at=0;at<d.size();at+=unit){
        check(s.size()>=8);auto word=get64(s.data());s=s.subspan(8);
        auto z=uint32_t(word),ref=uint32_t(word>>32);
        check(z<=s.size() && ref<=at/unit);
        In dict=ref?In(d).subspan((ref-1)*unit,unit):In{};
        auto block=d.subspan(at,std::min(unit,d.size()-at));
        check(!ZSTD_isError(ZSTD_DCtx_refPrefix(c.get(),dict.data(),dict.size())));
        check(ZSTD_decompressDCtx(c.get(),block.data(),block.size(),
             s.data(),z)==block.size());
        s=s.subspan(z);
    }
    check(s.empty());
}
// Uniform byte counts alone can hide a repeated random region. Also check
// sampled word collisions across the record before selecting raw storage.
inline B choose(In s){
    if(s.size()<Library::page*2)return 1;
    std::array<unsigned,256> hist{};
    std::array<uint64_t,2048> seen{};
    unsigned repeats=0,printable=0;
    for(size_t j=0;j<128;++j){
        const size_t at=j*((s.size()-128)/127);
        for(B b:s.subspan(at,128))++hist[b];
        for(size_t i=0;i<128;i+=8){
            auto w=get64(s.data()+at+i);
            auto& cell=seen[(w*uint64_t(0x9e3779b185ebca87ULL))>>53];
            repeats+=cell==w;
            cell=w;
        }
    }
    unsigned variance=0;
    for(unsigned i=0;i<256;++i){
        int diff=int(hist[i])-64;
        variance+=unsigned(diff*diff);
        if(i>=32 && i<127)printable+=hist[i];
    }
    if(variance<384*64 && !repeats)return 0;
    if(variance<2048*64 || printable>16384*2/3)return 1;
    return repeats>=16?10:1;
}
inline size_t encode(int id,In s,Out d){
    if(id==21){
        check(d.size()>=s.size()+1);
        auto method=choose(s);
        if(method){
            size_t n=method==1?zip(s,d.subspan(1)):pages(10,s,d.subspan(1));
            if(n<s.size()){d[0]=method;return 1+n;}
        }
        d[0]=0;std::memcpy(d.data()+1,s.data(),s.size());return 1+s.size();
    }
    if(id>=10 && id<=20)return pages(id,s,d);
    auto tmp=std::make_unique_for_overwrite<B[]>(s.size());Out t(tmp.get(),s.size());
    if(id==8){predict<false>(s,t);return zip(t,d);}
    check(id==9);put64(d.data(),branches(s,t));return 8+zip(t,d.subspan(8));
}
inline void decode(int id,In s,Out d){
    if(id==21){
        check(!s.empty());B method=s.front();s=s.subspan(1);
        if(method==0){check(d.size()==s.size());std::memcpy(d.data(),s.data(),d.size());return;}
        if(method==1)return unzip(s,d);
        check(method==10);return unpages(10,s,d);
    }
    if(id>=10 && id<=20)return unpages(id,s,d);
    auto tmp=std::make_unique_for_overwrite<B[]>(d.size());Out t(tmp.get(),d.size());
    if(id==8){unzip(s,t);return predict<true>(t,d);}
    check(id==9 && s.size()>=8);unzip(s.subspan(8),t);unbranch(t,d,get64(s.data()));
}
}
