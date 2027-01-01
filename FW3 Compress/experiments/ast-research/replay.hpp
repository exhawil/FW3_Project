// Offline-only estimator. Replay the exact write order of 278. Both
// probes see the state before either write. The second write wins on alias.
extern "C" void resetVisits();
extern "C" const uint32_t* readVisits(size_t*);
static void replayIndex(const char* name,unsigned block,Codec& codec,Input raw,Output packed,Output out){
    auto ref=codec.pack(278,raw,packed);
    std::vector<Byte> check(packed.begin(),packed.begin()+ref);
    resetVisits();
    size_t bytes=codec.pack(280,raw,packed);
    expect(bytes==ref && !std::memcmp(packed.data(),check.data(),ref));
    codec.unpack(packed.first(bytes),out,280);
    expect(!std::memcmp(raw.data(),out.data(),raw.size()));
    size_t size=0;
    const auto events=readVisits(&size);
    expect(size>0 && raw.size()==limit);
    using Key=uint64_t;
    struct Pair{Key last,older;};
    constexpr unsigned exactBits=23;
    for(unsigned bits:{52u,48u,44u,40u}){
        // Store key+1. At most 4 MiB distinct positions are possible.
        std::vector<Key> exact(1u<<exactBits),direct(1u<<18),large(1u<<19);
        std::vector<Pair> history(1u<<17);
        size_t pairs=0,repeats=0,hits=0,misses=0,possible=0,one=0,two=0,big=0,lost=0;
        for(size_t i=0;i<size;++i){
            unsigned kind=events[i]>>30,offset=events[i]&0x3fffffff;
            expect(offset+(kind?9:8)<=raw.size());
            bool any=false,first=false,second=false,larger=false;
            struct Item{Key key,hash;};
            Item items[2];
            const unsigned n=kind?2u:1u;
            for(unsigned j=0;j<n;++j){
                Key word=0;
                std::memcpy(&word,raw.data()+offset+j,8);
                if constexpr(std::endian::native!=std::endian::little){
                    word=0;
                    for(unsigned k=0;k<8;++k)word|=Key(raw[offset+j+k])<<(8*k);
                }
                const Key key=(word&((Key(1)<<bits)-1))+1;
                const Key hash=(word*58295818150454627ULL)<<(64-bits);
                items[j]={key,hash};
                if(kind!=1 && kind!=2)continue;
                first|=direct[hash>>46]==key;
                larger|=large[hash>>45]==key;
                auto& bucket=history[hash>>47];
                second|=bucket.last==key || bucket.older==key;
                if(kind==1){
                    auto k=hash>>(64-exactBits);
                    while(exact[k] && exact[k]!=key)k=(k+1)&(exact.size()-1);
                    any|=exact[k]==key;
                }
            }
            if(kind)++pairs;
            if(kind==3)++repeats;
            if(kind==2){++hits;lost+=!first;}
            if(kind==1){
                ++misses;possible+=any;one+=first;two+=second;big+=larger;
                expect(any || !(first || second || larger));
            }
            if(bits==52 && (kind==1 || kind==2))expect(first==(kind==2));
            for(unsigned j=0;j<n;++j){
                const auto [key,hash]=items[j];
                auto k=hash>>(64-exactBits);
                while(exact[k] && exact[k]!=key)k=(k+1)&(exact.size()-1);
                exact[k]=key;
                direct[hash>>46]=large[hash>>45]=key;
                auto& bucket=history[hash>>47];
                if(bucket.last!=key){bucket.older=bucket.last;bucket.last=key;}
            }
        }
        printf("%s,%u,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",name,block,bits,bytes,
               pairs,repeats,hits,misses,possible,one,two,big,lost);
        fflush(stdout);
    }
}
