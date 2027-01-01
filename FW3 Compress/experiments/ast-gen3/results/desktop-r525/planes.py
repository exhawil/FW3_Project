from pathlib import Path
exec(Path(__file__).with_name('split.py').read_text())
f='engine.hpp'
patch(f,'green=values+1024*units;', 'green=values+1024*units+8; // isolate both gather tails')
patch(f,'auto flags=dst,maps=dst+(mode==1?0:12*units);','''auto flags=dst,maps=dst+12*units;
    auto other=maps+128*units;''')
patch(f,'''            auto head=mode==1?maps:flags;
            if constexpr(mode==1)maps+=4;else flags+=4;
            U active=0;
            bool second=mode==3 && (j<n/4 || j>=n/2);''','''            bool chroma=j<n/4 || j>=n/2;
            auto head=flags;flags+=4;
            auto& index=(mode>=4 && chroma)?other:maps;
            U active=0;
            bool second=mode!=2 && chroma;''')
patch(f,'put(maps,mask);maps+=4;', 'put(index,mask);index+=4;')
patch(f,'''    U used=U(maps-dst),first=U(a-values);
    auto end=mode==3?b:a;
    auto begin=mode==3?green-first:values;''','''    if constexpr(mode>=4){
        // Offset of the chroma maps follows from the luma flag popcounts.
        auto moved=other-(dst+140*units);
        std::memmove(maps,dst+140*units,moved);
        maps+=moved;
    }
    U used=U(maps-dst),first=U(a-values);
    auto end=mode!=2?b:a;
    auto begin=mode!=2?green-first:values;''')
patch(f,'if constexpr(mode==3)std::memmove','if constexpr(mode!=2)std::memmove')
patch(f,'auto flags=in.first(mode==1?0:12*units),maps=in.subspan(flags.size(),size-flags.size());','''auto flags=in.first(12*units),maps=in.subspan(flags.size(),size-flags.size());
    View other;
    if constexpr(mode>=4){
        size_t cut=0;
        for(size_t i=0;i<units;i+=4){
            size_t step=std::min(size_t(4),units-i);
            for(size_t t=0;t<step;++t)cut+=4*std::popcount(load(flags.data()+12*i+4*(step+t)));
        }
        need(cut<=maps.size());other=maps.subspan(cut);maps=maps.first(cut);
    }''')
patch(f,'(mode==3 || first==in.size())', '(mode!=2 || first==in.size())')
patch(f,'auto& head=mode==1?maps:flags;', 'auto& head=flags;')
patch(f,'bool second=mode==3 && (j<n/4 || j>=n/2);','''bool chroma=j<n/4 || j>=n/2;
            auto& index=(mode>=4 && chroma)?other:maps;
            bool second=mode!=2 && chroma;''')
patch(f,'need(maps.size()>=4);auto mask=load(maps.data());maps=maps.subspan(4);','''need(index.size()>=4);auto mask=load(index.data());index=index.subspan(4);''')
patch(f,'flags.empty() && maps.empty()', 'flags.empty() && other.empty() && maps.empty()')
patch(f,'''                uint64_t tail[4]{};
                if(values.size()<32){std::memcpy(tail,src,used);src=(const B*)tail;}
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);
                    put(p+m,_pdep_u64(key(src),expand[bits]));src+=std::popcount(bits);
                }''','''                uint64_t tail[4];
                if(values.size()<32){
                    std::memset(tail,0,32);
                    std::memcpy(tail,src,used);src=(const B*)tail;
                }
                put(p,_pdep_u64(key(src),expand[B(mask)]));
                put(p+8,_pdep_u64(key(src+std::popcount(mask&255)),expand[B(mask>>8)]));
                put(p+16,_pdep_u64(key(src+std::popcount(mask&65535)),expand[B(mask>>16)]));
                put(p+24,_pdep_u64(key(src+std::popcount(mask&16777215)),expand[mask>>24]));''')
patch(f,'''                put(index,mask);index+=4;
                for(unsigned m=0;m<32;m+=8){
                    U bits=B(mask>>m);
                    put(out,_pext_u64(key(p+m),expand[bits]));
                    out+=std::popcount(bits);
                }''','''                put(index,mask);index+=4;
                put(out,_pext_u64(key(p),expand[B(mask)]));
                put(out+std::popcount(mask&255),_pext_u64(key(p+8),expand[B(mask>>8)]));
                put(out+std::popcount(mask&65535),_pext_u64(key(p+16),expand[B(mask>>16)]));
                put(out+std::popcount(mask&16777215),_pext_u64(key(p+24),expand[mask>>24]));
                out+=std::popcount(mask);''')
patch(f,'U mode=base.api.variant==4?2:base.api.variant;', 'U mode=2+(base.api.variant-1)%3;')
patch(f,'mode==1?strata::compact<1>', 'mode==4?strata::compact<4>')
patch(f,'base.api.variant==4?8192:131072','base.api.variant>3?32768:131072')
patch(f,'mode>=1 && mode<=3','mode>=2 && mode<=4')
patch(f,'if(mode==1)strata::restore<1>', 'if(mode==4)strata::restore<4>')
patch(f,'sz>=8192 && sz<=limit','sz>=32768 && sz<=limit')
(dst/'planes.cpp').write_text(main)
