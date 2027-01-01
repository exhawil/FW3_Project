// Lab only. Frame format is mode byte, self-contained rank dictionary,
// then the original tagged stream with remapped pre-match literals.
#include "sequence-driver.hpp"
#include <chrono>
namespace {
using Clock=std::chrono::steady_clock;
using SetterRank=void(*)(const Byte*,unsigned);
static double us(Clock::duration t){return std::chrono::duration<double,std::micro>(t).count();}
struct Model {unsigned shift,keep,sample=0;};
#ifdef RANK_STREAM
// Training variants. A zero sample count learns from the first sequence
// block. Otherwise distribute the indicated number of KiB over the frame.
constexpr Model tests[]={{8,0},{0,16,0},{0,16,32},{0,16,256},{2,32,0},{2,32,64},{0,4,64}};
#else
constexpr Model tests[]={{8,0},{4,16},{4,256},{0,16},{0,256},{2,32},{0,4}};
#endif
using Count=std::array<unsigned,256>;
using Row=std::array<Byte,256>;
static Count histogram[256],global;
static Row enc[256];
static Byte dec[65536];
static unsigned shift;
static bool failed;
template<bool train> void visit(void* store,const unsigned*,const unsigned*,const void* raw,size_t n)noexcept try{
    auto& s=*static_cast<SeqStore_t*>(store);
    auto data=static_cast<const Byte*>(raw);
    size_t pos=0,at=0;
    for(auto seq=s.sequencesStart;seq!=s.sequences;++seq){
        auto len=ZSTD_getSequenceLength(&s,seq);
        check(pos+len.litLength+len.matchLength<=n && at+len.litLength<=size_t(s.lit-s.litStart));
        unsigned prev=pos?data[pos-1]:0;
        for(unsigned i=0;i<len.litLength;++i){
            const Byte b=data[pos++];
            if constexpr(train){++histogram[prev][b];++global[b];}
            else s.litStart[at+i]=enc[prev>>shift][b];
            prev=b;
        }
        at+=len.litLength;
        pos+=len.matchLength;
    }
    // Trailing literals are copied outside the sequence loop in the decoder.
}catch(...){failed=true;}
static Row sorted(const Count& c,unsigned k=256){
    Row r;std::iota(r.begin(),r.end(),Byte(0));
    std::partial_sort(r.begin(),r.begin()+k,r.end(),[&](Byte a,Byte b){return c[a]!=c[b]?c[a]>c[b]:a<b;});
    return r;
}
static size_t prefix(Model m){
    return m.keep?1+(m.keep<256?256:0)+(256u>>m.shift)*m.keep:1;
}
static void writeModel(Byte* header,unsigned mode){
    auto m=tests[mode];shift=m.shift;
    *header++=Byte(mode);
    if(m.keep<256)std::memcpy(header,sorted(global).data(),256),header+=256;
    for(unsigned row=0;row<(256u>>shift);++row){
        Count sum{};
        for(unsigned j=row<<shift;j<(row+1)<<shift;++j)
            for(unsigned k=0;k<256;++k)sum[k]+=histogram[j][k];
        auto sortedRow=sorted(sum,m.keep);
        std::memcpy(header,sortedRow.data(),m.keep);header+=m.keep;
    }
}
// Derive either map from the actual model bytes. The decoder cannot access
// the learned counts or encoder maps.
template<bool inverse> static void readModel(const Byte* header,size_t n){
    check(n>0 && header[0] && header[0]<std::size(tests));
    auto m=tests[*header++];check(n>=prefix(m));
    const Byte* backoff=header;
    if(m.keep<256)header+=256;
    for(unsigned row=0;row<(256u>>m.shift);++row){
        bool used[256]{};unsigned next=0;
        auto add=[&](Byte symbol){
            check(!used[symbol]);used[symbol]=true;
            if constexpr(inverse)dec[256*row+next]=symbol;
            else enc[row][symbol]=Byte(next);
            ++next;
        };
        for(unsigned j=0;j<m.keep;++j)add(*header++);
        if(m.keep<256)for(unsigned j=0;j<256;++j)if(!used[backoff[j]])add(backoff[j]);
        check(next==256);
    }
}
#ifdef RANK_STREAM
static Byte* pending;
static unsigned testing;
static void prepare(){
    writeModel(pending,testing);
    readModel<false>(pending,prefix(tests[testing]));
    pending=nullptr;
}
static void stream(void* store,const unsigned* in,const unsigned* out,const void* raw,size_t n)noexcept try{
    if(pending){
        visit<true>(store,in,out,raw,n);
        prepare();
    }
    visit<false>(store,in,out,raw,n);
}catch(...){failed=true;}
static void sample(Byte* header,unsigned mode,const Byte* src,size_t n){
    std::fill_n(histogram,256,Count{});global={};
    testing=mode;pending=header;
    const size_t windows=tests[mode].sample;
    if(!windows)return;
    const auto size=std::min(n,size_t(1024));
    for(size_t w=0;w<windows;++w){
        const auto p=src+(n-size)*w/(windows-1);
        for(size_t j=1;j<size;++j){
            ++histogram[p[j-1]][p[j]];
            ++global[p[j]];
        }
    }
    prepare();
}
#endif
}
#ifndef RANK_CHECK
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    Context ref(a),trial(b);
    auto hook=reinterpret_cast<Setter>(GetProcAddress(b.lib,"setSequenceHook"));
    auto map=reinterpret_cast<SetterRank>(GetProcAddress(b.lib,"setRankTable"));
    check(hook && map);
    Bytes original(capacity),packed(capacity+65537),out(block);
    puts("set,frame,route,raw,mode,packed,prefix,train_us,encode_us,decode_us");
    visitFrames(argv[1],[&](const char* group,unsigned id,char* src,size_t n){
        auto base=ref.pack(src,n,original.data());
        ref.restore(original.data(),base,src,out.data(),n);
        unsigned route=Byte(original[0])==243?243:selectProfile({reinterpret_cast<Byte*>(src),n});
#ifdef RANK_STREAM
        double train=0;
#else
        auto start=Clock::now();
        std::fill_n(histogram,256,Count{});global={};
        hook(visit<true>);
        auto size=trial.pack(src,n,packed.data());
        hook(nullptr);
        double train=us(Clock::now()-start);
        check(!failed && size==base && !std::memcmp(original.data(),packed.data(),size));
#endif
        for(unsigned j=0;j<std::size(tests);++j){
            unsigned mode=route==42?0:(id+j)%std::size(tests);
            auto pre=prefix(tests[mode]);
            auto mark=Clock::now();
            auto header=reinterpret_cast<Byte*>(packed.data());
            if(mode){
#ifdef RANK_STREAM
                sample(header,mode,reinterpret_cast<const Byte*>(src),n);
                hook(stream);
#else
                writeModel(header,mode);
                readModel<false>(header,pre);
                hook(visit<false>);
#endif
            }else header[0]=0;
            auto bytes=trial.pack(src,n,packed.data()+pre);
            hook(nullptr);
#ifdef RANK_STREAM
            if(mode && pending)prepare();
#endif
            auto encode=us(Clock::now()-mark);
            check(!failed && (mode || (bytes==base && !std::memcmp(original.data(),packed.data()+pre,bytes))));
            std::fill_n(out.data(),n,char(0xcd));
            mark=Clock::now();
            check(header[0]<std::size(tests));
            const auto method=header[0];
            const auto offset=prefix(tests[method]);
            check(offset<bytes+pre);
            if(method){
                readModel<true>(header,bytes+pre);
                map(dec,tests[method].shift);
            }
            auto raw=b.decode(packed.data()+offset,bytes+pre-offset,out.data(),n,&trial.opt);
            map(nullptr,0);
            auto decode=us(Clock::now()-mark);
            check(raw==int64_t(n) && !std::memcmp(src,out.data(),n));
            std::printf("%s,%u,%u,%zu,%u,%zu,%zu,%.2f,%.2f,%.2f\n",group,id,route,n,mode,bytes+pre,pre,
                        mode?train:0.,encode,decode);
            if(route==42)break;
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
