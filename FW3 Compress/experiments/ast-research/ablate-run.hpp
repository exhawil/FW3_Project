#include "ablate.hpp"
static void ablateFrame(const char* label,unsigned i,Codec& codec,std::vector<Byte>& src,
                        std::vector<Byte>& packed,std::vector<Byte>& dst){
    unsigned profile=selectProfile(src);
    if(profile!=74 && profile!=77)return;
    ablate::data={};
    auto n=codec.pack(316,src,packed);
    std::vector<Byte> ref(packed.begin(),packed.begin()+n);
    codec.unpack(Input(packed).first(n),dst,316);
    expect(src==dst);
    for(unsigned t=0;t<ablate::cases;++t){
        auto& a=ablate::data;
        a={};a.test=t;
        auto bytes=codec.pack(316,src,packed);
        if(!t)expect(n==bytes && !std::memcmp(ref.data(),packed.data(),n));
        std::fill(dst.begin(),dst.end(),Byte(0xcd));
        codec.unpack(Input(packed).first(bytes),dst,316);
        expect(src==dst && packed[9]==175 && a.blocks>=32);
        ZSTD_frameHeader h{};
        expect(!ZSTD_getFrameHeader(&h,packed.data()+10,bytes-10));
        size_t at=10+h.headerSize;
        unsigned raw=0,discarded=0;
        for(unsigned b=0;b<a.blocks;++b){
            expect(at+3<=bytes);
            unsigned v=packed[at]+256u*packed[at+1]+65536u*packed[at+2];
            unsigned type=(v>>1)&3;
            expect(type<3 && (v&1)==(b+1==a.blocks));
            if(type!=2){++raw;discarded+=a.byBlock[b];}
            at+=3+(type==1?1:v>>3);
        }
        expect(at+4*h.checksumFlag==bytes);
        std::printf("%s,%u,%u,%u,%zu,%u,%u,%u,%u,%u,%u,%u,%u\n",label,i,profile,t,
            bytes,a.commands,a.matched,a.removed,a.omitted,a.changed,raw,discarded,a.blocks);
    }
    ablate::data={};
}
