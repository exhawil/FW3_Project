#include "ast.hpp"
#include "references.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
using namespace fw3::ast;
using Buffer = std::vector<Byte>;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)

static void reference_tests() {
    // Last legal source byte is history.size()-1. Reject invalid
    // commands here, independently of any subsequent file digest.
    Buffer window(320,42),resultBytes(160,0);
    Buffer command{0,0,0,160,0,0,160,0,0};
    CHECK(References::join(window,{},command,resultBytes));
    CHECK(resultBytes==Buffer(160,42));
    for(unsigned from:{161u,320u,321u}) {
        command[3]=Byte(from);
        command[4]=Byte(from>>8);
        CHECK(!References::join(window,{},command,resultBytes));
    }
    References refs;
    std::mt19937 rng(631);
    Buffer previous(16384),tmp(previous.size()),meta(previous.size());
    for(auto& x:previous)x=Byte(rng());
    for(unsigned k=0;k<128;++k) {
        refs.reset();
        CHECK(!refs.split({},previous,tmp,meta).metadata);
        Buffer source=previous,restored(source.size());
        for(unsigned j=0;j<k;++j)source[rng()%source.size()]^=Byte(1+rng()%255);
        auto result=refs.split(previous,source,tmp,meta);
        CHECK(result.metadata && result.metadata%References::entry==0);
        auto literals=Bytes(tmp).first(result.literals);
        auto commands=Bytes(meta).first(result.metadata);
        CHECK(References::join(previous,literals,commands,restored));
        CHECK(source==restored);
        CHECK(!References::join(previous,literals,commands.first(commands.size()-1),restored));
        CHECK(!References::join({},literals,commands,restored));
        CHECK(!References::join(previous,literals,commands,Output(restored).first(restored.size()-1)));
        for(auto field:{0,3,6}) {
            auto bad=meta;
            bad[field]=bad[field+1]=bad[field+2]=255;
            CHECK(!References::join(previous,literals,Bytes(bad).first(result.metadata),restored));
        }
    }
    refs.reset();
    Buffer unique(previous.size());
    for(auto& x:unique)x=Byte(rng());
    CHECK(!refs.split({},previous,tmp,meta).metadata);
    CHECK(!refs.split(previous,unique,tmp,meta).metadata);
    CHECK(!refs.split(previous,previous,tmp,{}).metadata);

    // Literal prefix, local copy, then a copy sourced in that first copy.
    Buffer chain{0,4,0,0,0,0,0,4,0, 0,0,0,0,4,0,0,4,0};
    Buffer output(3072);
    auto prefix=Bytes(previous).first(1024);
    CHECK(References::join({},prefix,chain,output));
    for(unsigned i=0;i<output.size();++i)CHECK(output[i]==prefix[i%1024]);
    for(auto field:{3u,12u}) {
        auto overlap=chain;
        ++overlap[field];
        CHECK(!References::join({},prefix,overlap,output));
    }
    for(unsigned stride:{1024u,1025u,2047u,4096u,8192u}) {
        Buffer input(previous.size()),restored(input.size());
        for(unsigned i=0;i<input.size();++i)input[i]=previous[i%stride];
        input[0]=input[stride]=0x5d;
        refs.reset();
        auto r=refs.split({},input,tmp,meta);
        CHECK(r.metadata && r.literals<input.size());
        CHECK(References::join({},Bytes(tmp).first(r.literals),Bytes(meta).first(r.metadata),restored));
        CHECK(input==restored);
    }
}

// Compare the encoded byte planes independently. Symmetric mistakes in
// forward and inverse would pass a round trip alone.
static void check_planes(Filter f,Bytes a,Bytes b) {
    if(f!=Filter::delta1 && f!=Filter::delta2 && f!=Filter::delta2be && f!=Filter::stereo)return;
    const unsigned stride=f==Filter::delta1?1:f==Filter::stereo?4:2;
    const auto count=a.size()/stride;
    unsigned last=0,side=0;
    for(std::size_t i=0;i<count;++i) {
        auto p=a.data()+stride*i;
        unsigned x=p[0];
        if(stride>1)x=f==Filter::delta2be?256u*p[0]+p[1]:256u*p[1]+p[0];
        CHECK(b[i]==Byte(x-last));
        if(stride>1)CHECK(b[count+i]==Byte((x-last)>>8));
        if(stride==4) {
            unsigned s=256u*p[3]+p[2]-x;
            CHECK(b[2*count+i]==Byte(s-side));
            CHECK(b[3*count+i]==Byte((s-side)>>8));
            side=s;
        }
        last=x;
    }
    for(auto i=stride*count;i<a.size();++i)CHECK(a[i]==b[i]);
}

int main() {
    reference_tests();
    std::mt19937 rng(734);
    unsigned count = 0;
    for (unsigned n = 0; n <= 4096; ++n) {
        Buffer a(n), b(n), c(n);
        for (auto& x : a) x = Byte(rng());
        for (unsigned i = 0; i+4 < n; i += 23) {
            a[i] = Byte(232+(rng()&1));
            a[i+4] = Byte(0u-(rng()&1));
        }
        CHECK(analyze(a).sampled <= 4352);
        for (unsigned id = 0; id <= unsigned(Filter::last); ++id) {
            CHECK(forward(Filter(id),a,b));
            check_planes(Filter(id),a,b);
            CHECK(inverse(Filter(id),b,c));
            if (a != c) std::fprintf(stderr,"n=%u id=%u\n",n,id);
            CHECK(a == c);
            ++count;
        }
    }
    Buffer a(65536), b(a.size());
    CHECK(!forward(Filter(255),a,b));
    CHECK(!inverse(Filter::branch,a,Output(b).first(1)));
    CHECK(analyze(a).kind == Kind::repetitive);
    for (auto& x : a) x = Byte(rng());
    CHECK(analyze(a).kind == Kind::dense);
    for (auto& x : a) x = Byte('a'+rng()%26);
    CHECK(analyze(a).kind == Kind::text);
    for (unsigned i = 1; i < a.size(); i += 2) a[i] = 0;
    CHECK(analyze(a).filter == Filter::split2);
    for (unsigned w : {2,4,8}) {
        std::uint64_t v = 0;
        for (unsigned i = 0; i < a.size(); i += w) {
            v += 1+rng()%7;
            for (unsigned j=0; j<w; ++j) a[i+j] = Byte(v >> (8*j));
        }
        CHECK(analyze(a).filter == (w==2 ? Filter::delta2 : w==4 ? Filter::delta4 : Filter::delta8));
    }
    for (unsigned w : {3,4}) {
        for (unsigned i = 0; i < a.size(); ++i) a[i] = Byte(60*(i%w) + (i/w)%55);
        CHECK(analyze(a,Format::pe).filter == Filter::none);
        CHECK(analyze(a).filter == (w==3 ? Filter::rgb : Filter::rgba));
    }
    for (unsigned i=0; i<a.size(); ++i) a[i]=Byte("\xed\x95\x9c\xea\xb8\x80"[i%6]);
    CHECK(analyze(a).kind==Kind::text);
    for (unsigned i=0;i<a.size();++i) a[i]=i<a.size()*3/4 ? Byte('T') : Byte(rng());
    CHECK(analyze(a).kind==Kind::mixed);
    // Overlapping opcode candidates once changed the decoder's skip count.
    Buffer nested{0xe8,0xe9,0xff,0xff,0xfe,0,0,0}, packed(8), restored(8);
    CHECK(forward(Filter::branch,nested,packed));
    CHECK(inverse(Filter::branch,packed,restored) && restored==nested);
    for (auto& x : a) x = 0xff;
    a[0]='M'; a[1]='Z';
    CHECK(identify(a)==Format::unknown);
    a[60]=64; a[61]=a[62]=a[63]=0;
    a[64]='P'; a[65]='E'; a[66]=a[67]=0;
    CHECK(identify(a)==Format::pe);
    for (unsigned i = 80; i+5 < a.size(); i += 10) a[i]=0xe8;
    CHECK(analyze(a).filter==Filter::branch);
    CHECK(analyze(a,Format::compound).filter==Filter::branch);
    const Byte ole[] = {0xd0,0xcf,0x11,0xe0,0xa1,0xb1,0x1a,0xe1};
    CHECK(identify(ole)==Format::compound);
    // Validate the wire bytes independently of the SIMD inverse.
    for (auto& x : a) x=Byte(rng());
    for (auto f : {Filter::split2,Filter::split4,Filter::delta4}) {
        CHECK(forward(f,a,b));
        const unsigned width=f==Filter::split2 ? 2 : 4;
        std::uint32_t previous=0;
        for (unsigned i=0;i<a.size()/width;++i) {
            std::uint32_t word=0;
            for (unsigned k=0;k<width;++k) word|=std::uint32_t(a[i*width+k])<<(8*k);
            auto v=f==Filter::delta4 ? word-previous : word;
            for (unsigned k=0;k<width;++k) CHECK(b[k*(a.size()/width)+i]==Byte(v>>(8*k)));
            previous=word;
        }
    }
    for (unsigned offset=0;offset<64;++offset) {
        Buffer src(100,0x90), expected=src, out(100);
        expected[offset]=src[offset]=0xe9;
        for (unsigned i=1;i<=4;++i) expected[offset+i]=src[offset+i]=0;
        expected[offset+1]=Byte(offset+5);
        CHECK(forward(Filter::branch,src,out) && out==expected);
    }
    Buffer wav(1024);
    auto put = [&](unsigned i,const char* tag) {
        for (unsigned k=0;k<4;++k) wav[i+k]=Byte(tag[k]);
    };
    put(0,"RIFF"); put(8,"WAVE"); put(12,"JUNK"); wav[16]=1;
    put(22,"fmt "); wav[26]=16; wav[30]=1; wav[32]=2; wav[42]=4; wav[44]=16;
    CHECK(identify(wav)==Format::stereo16);
    CHECK(analyze(wav).kind==Kind::audio);
    wav[32]=1; wav[42]=2;
    CHECK(analyze(wav).filter==Filter::delta2);
    for (unsigned i=12;i<46;++i) CHECK(identify(Bytes(wav).first(i))==Format::wave);
    wav[19]=0xff;
    CHECK(identify(wav)==Format::wave);
    for (unsigned i=0;i<8;++i) wav[i]=Byte("\x89PNG\r\n\x1a\n"[i]);
    CHECK(analyze(wav).filter==Filter::none);
    for (bool big : {false,true}) {
        Buffer t(16384);
        t[0]=t[1]=big ? 'M' : 'I';
        auto field=[&](unsigned pos,unsigned width,unsigned x) {
            for (unsigned i=0;i<width;++i) t[pos+(big ? width-1-i : i)]=Byte(x>>(8*i));
        };
        field(2,2,42); field(4,4,8); field(8,2,1);
        field(10,2,258); field(12,2,3); field(14,4,1); field(18,2,16);
        CHECK(identify(t)==(big ? Format::gray16be : Format::gray16));
        CHECK(analyze(t).filter==Filter::none);
        for (unsigned i=32;i<t.size();++i) t[i]=Byte(i);
        CHECK(analyze(t).filter==(big ? Filter::delta2be : Filter::delta2));
        for (unsigned n=4;n<22;++n) CHECK(identify(Bytes(t).first(n))==Format::tiff);
        field(8,2,3); field(14,4,3); field(18,4,64);
        for (unsigned i=0;i<3;++i) field(64+2*i,2,8);
        field(22,2,277); field(24,2,3); field(26,4,1); field(30,2,3);
        field(34,2,284); field(36,2,3); field(38,4,1); field(42,2,1);
        CHECK(identify(t)==Format::rgb8);
        field(42,2,2);
        CHECK(identify(t)==Format::planar8);
        field(18,4,0xffffffffu);
        CHECK(identify(t)==Format::tiff);
        field(4,4,0xffffffffu);
        CHECK(identify(t)==Format::tiff);
    }
    Buffer mask(65536);
    mask[0]='B'; mask[1]='M'; mask[14]=40; mask[28]=32;
    CHECK(analyze(mask).filter==Filter::none);
    for (unsigned i=54;i<mask.size();++i) mask[i]=Byte(i);
    CHECK(analyze(mask).filter==Filter::rgba);
    Buffer icu(65536);
    for (auto& x:icu) x=Byte(rng());
    icu[2]=0xda; icu[3]=0x27;
    for (unsigned i=0;i<4;++i) icu[12+i]=Byte("CmnD"[i]);
    for (unsigned i=17;i<icu.size();i+=2) icu[i]=Byte(i%11);
    CHECK(identify(icu)==Format::icu);
    CHECK(analyze(icu).filter==Filter::split2);
    std::printf("%u round trips OK\n",count);
}
