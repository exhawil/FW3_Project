// Exercise the same default, unprepared record path as the archive CLI.
#include "../../AST/Gen2/src/ast/codec.hpp"
#include <random>
#include <vector>

using Vec=std::vector<Byte>;
int main() {
    auto enc=std::make_unique<Encoder>();
    auto dec=std::make_unique<Decoder>();
    std::mt19937 rng(91503);
    Vec raw(eng::limit*2+311),out(raw.size()),packed(raw.size()+4096);
    auto mixed=[&] {return rng()%3 ? Byte(32+rng()%95) : Byte(rng());};
    auto roundTrip=[&](size_t first,size_t n) {
        std::fill(out.begin()+first,out.begin()+first+n,Byte(0));
        auto [bytes,digest]=(*enc)(io::View(raw).first(first+n),first,packed);
        (*dec)(io::Data(out).first(first+n),first,io::View(packed).first(bytes),digest);
        require(std::equal(raw.begin(),raw.begin()+first+n,out.begin()));
        return bytes;
    };
    // An exact period, a near miss and a multi-block tail with reused state.
    constexpr unsigned period=331;
    for(unsigned i=0;i<period;++i)raw[i]=mixed();
    raw[0]=']';
    for(unsigned i=1;i<period;++i)if(raw[i]==']')raw[i]='x';
    for(size_t i=period;i<raw.size();++i)raw[i]=raw[i-period];
    for(auto n:{Engine::localMinimum-1,Engine::localMinimum,eng::limit,raw.size()}) {
#ifdef AST_LOCAL_SCREEN
        require(eng::research::wantsLocalMatches(io::View(raw).first(n))==
                (n>=Engine::localMinimum && n<=eng::limit));
#endif
        auto bytes=roundTrip(0,n);
        if(n>=Engine::localMinimum) {
            require(packed[0]==0 && packed[5+4]==Byte(eng::Method::match));
            require(bytes<4096);
        }
        raw[n/2]^=1;
        roundTrip(0,n);
        raw[n/2]^=1;
    }
    // Keep history intact across a mixture of local runs and archive copies.
    unsigned external=0,local=0,skipped=0;
    for(unsigned trial=0;trial<18;++trial) {
        for(auto& b:raw)b=mixed();
        const auto length=192+32*(trial%10);
        for(size_t i=0;i+512<=eng::limit;i+=512) {
            raw[i]=']';
            if(i%4096)std::copy_n(raw.data()+i-512,length,raw.data()+i);
        }
        require(ast::analyze(io::View(raw).first(eng::limit)).recipe()==ast::Recipe::balanced);
#ifdef AST_LOCAL_SCREEN
        const bool selected=eng::research::wantsLocalMatches(io::View(raw).first(eng::limit));
#else
        constexpr bool selected=true;
#endif
        enc->repeatSession.plan.reset();
        roundTrip(0,eng::limit);
        if(selected)local+=enc->repeatSession.plan.runs().size()>512;
        else {
            require(enc->repeatSession.plan.runs().empty());
            ++skipped;
        }
        std::copy_n(raw.data(),eng::limit,raw.data()+eng::limit);
        raw[eng::limit+65536]^=1;
        roundTrip(eng::limit,eng::limit);
        external+=packed[0]==128;
    }
    require(local && external);
#ifdef AST_LOCAL_SCREEN
    require(skipped);
#endif

    // Candidate coverage never authorizes a mismatched copy.
    Engine engine;
    ast::Repeat wrong{0,period,unsigned(eng::limit-period)};
    auto data=io::View(raw).first(eng::limit);
    raw[period]=Byte(raw[0]^1);
    auto bad=engine.encodeBalanced(data,packed,{&wrong,1},wrong.length);
    require(bad.error==eng::Error::invalid);
    std::printf("local=%u external=%u skipped=%u\n",local,external,skipped);
}
