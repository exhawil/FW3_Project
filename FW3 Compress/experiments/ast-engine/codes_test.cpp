#include "avx_support.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>
extern "C" {
#include "compress/zstd_compress_internal.h"
#include "compress/hist.h"
decltype(HIST_countFast_wksp) ast_code_histogram;
int ast_vector_codes(const SeqStore_t*);
}
static bool checkHistograms() {
    std::mt19937 random(437);
    unsigned work[HIST_WKSP_SIZE_U32];
    for(unsigned limit:{MaxLL,MaxML,MaxOff,255}) {
        for(unsigned n:{1,127,128,129,130,131,132,133,134,135,1499,1500,43690,65534,65535,65536}) {
            std::vector<BYTE> data(n+1);
            for(unsigned kind=0;kind<4;++kind) {
                for(auto& b:data)b=BYTE(kind==0?0:kind==1?limit:random()%(kind==2?8:limit+1));
                std::array<unsigned,258> ref{},got{};
                ref.fill(0xabad1dea);
                got=ref;
                auto a=limit,b=limit;
                auto x=HIST_countFast_wksp(ref.data()+1,&a,data.data()+1,n,work,sizeof work);
                auto y=ast_code_histogram(got.data()+1,&b,data.data()+1,n,work,sizeof work);
                if(x!=y || a!=b || ref!=got) {
                    std::fprintf(stderr,"histogram limit=%u n=%u kind=%u\n",limit,n,kind);
                    return false;
                }
            }
        }
    }
    return true;
}
int main(int argc,char**) {
    if(!checkHistograms())return 1;
    if(!fw3::ast::engine::detail::supportsSequenceISA())return 77;
    constexpr unsigned count=8192;
    std::vector<SeqDef> seq(count);
    using Buffers=std::array<std::array<BYTE,count+1>,3>;
    Buffers ref{},got{};
    SeqStore_t s{};
    s.sequencesStart=seq.data();
    s.maxNbSeq=count;
    auto bind=[&](Buffers& b) {
        s.llCode=b[0].data();s.mlCode=b[1].data();s.ofCode=b[2].data();
    };
    std::mt19937 rng(727);
    for(unsigned batch=0;batch<80;++batch) {
        unsigned n=batch<8?count:batch<40?batch-7:count-(batch%8);
        for(unsigned i=0;i<n;++i) {
            auto k=batch*count+i;
            auto& v=seq[i];
            v.litLength=U16(batch<8?k:rng());
            v.mlBase=U16(batch<8?65535-k:rng());
            v.offBase=batch<8?(1u<<(k%32))-unsigned(k%32 && (k/32)%2):rng()|1u;
        }
        s.sequences=seq.data()+n;
        for(auto kind:{ZSTD_llt_none,ZSTD_llt_literalLength,ZSTD_llt_matchLength}) {
            s.longLengthType=kind;
            s.longLengthPos=n-1;
            ref={};got={};
            bind(ref);ZSTD_seqToCodes(&s);
            bind(got);ast_vector_codes(&s);
            if(ref!=got){std::printf("mismatch batch %u\n",batch);return 1;}
        }
    }
    // Keep all lanes inside the short-code ranges, including plateaus
    // just before the powers of two. A mixed wide batch can mask errors
    // in a short-vector shortcut. Exercise every overlapping tail length.
    for(unsigned i=0;i<count;++i) {
        seq[i].litLength=U16(i/128);
        seq[i].mlBase=U16(i%128);
        seq[i].offBase=1+(i*193u)%1048576;
    }
    for(unsigned tail=0;tail<16;++tail) {
        const auto n=count-tail;
        s.sequences=seq.data()+n;
        for(auto kind:{ZSTD_llt_none,ZSTD_llt_literalLength,ZSTD_llt_matchLength}) {
            s.longLengthType=kind;
            s.longLengthPos=n-16;
            ref={};got={};
            bind(ref);ZSTD_seqToCodes(&s);
            bind(got);ast_vector_codes(&s);
            if(ref!=got){std::fprintf(stderr,"short batch tail=%u\n",tail);return 1;}
        }
    }
    // Cover every byte pair without a wide neighbor forcing fallback.
    // Then put a single 256 in each field and lane of a short batch.
    auto compare=[&](unsigned n) {
        s.longLengthType=ZSTD_llt_none;
        s.sequences=seq.data()+n;
        ref={};got={};
        bind(ref);ZSTD_seqToCodes(&s);
        bind(got);ast_vector_codes(&s);
        return ref==got;
    };
    for(unsigned batch=0;batch<8;++batch) {
        for(unsigned i=0;i<count;++i) {
            seq[i].litLength=U16((batch*count+i)>>8);
            seq[i].mlBase=U16(i&255);
        }
        if(!compare(count))return 1;
    }
    for(unsigned i=0;i<16;++i) {
        for(auto field:{&SeqDef::litLength,&SeqDef::mlBase}) {
            auto& length=seq[i].*field;
            const auto saved=length;
            length=256;
            if(!compare(31))return 1;
            length=saved;
        }
    }
    std::puts("328 code batches matched");
    if(argc<2)return 0;
    s.longLengthType=ZSTD_llt_none;
    s.sequences=seq.data()+count;
    for(unsigned profile=0;profile<3;++profile) {
        for(auto& v:seq) {
            v.litLength=U16(rng()%(profile==0?16:profile==1?80:65536));
            v.mlBase=U16(rng()%(profile==0?32:profile==1?150:65536));
            v.offBase=1+(rng()%8388608);
        }
        for(unsigned j=0;j<18;++j) {
            bool avx=((j+1)/2)%2;
            auto fn=avx?ast_vector_codes:ZSTD_seqToCodes;
            auto start=std::chrono::steady_clock::now();
            for(unsigned iter=0;iter<1024;++iter)fn(&s);
            auto ns=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count();
            if(j>=2)std::printf("%u,%u,%.4f\n",profile,unsigned(avx),ns/(count*1024));
        }
    }
}
