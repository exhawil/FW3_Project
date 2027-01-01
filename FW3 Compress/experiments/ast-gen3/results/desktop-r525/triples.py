from pathlib import Path
exec(Path(__file__).with_name('quart.py').read_text())
patch(f,'wide=0,vary=0;', 'wide=0,vary=0,large=0;')
patch(f,'wide+=16-', '''auto high3=_mm_subs_epu8(_mm_add_epi8(diff,_mm_set1_epi8(4)),_mm_set1_epi8(7));
            large+=16-std::popcount(U(_mm_movemask_epi8(_mm_cmpeq_epi8(high3,_mm_setzero_si128()))));
            wide+=16-''')
patch(f,'if(arm==2 && raw>=896 && raw<=1344 && wide<=64 && vary>=768)return 3;', '''if(arm>=2 && raw>=896 && raw<=1344 && vary>=768){
        if(wide<=64)return 3;
        if(arm>=3 && large<=64)return 4;
    }''')
patch(f,'constexpr uint64_t pairs=0x0303030303030303ull;\ninline size_t pack(View x,B* dst){','''template<int bits> inline constexpr uint64_t maskBits=bits==2?0x0303030303030303ull:0x0707070707070707ull;
template<int bits> inline size_t pack(View x,B* dst){
    constexpr auto pairs=maskBits<bits>;''')
patch(f,'size_t prefix=x.size()*3/16;', 'size_t prefix=x.size()*3*bits/32;')
patch(f,'_mm256_add_epi8(v,_mm256_set1_epi8(1)),_mm256_set1_epi8(3)','_mm256_add_epi8(v,_mm256_set1_epi8(bits==2?1:4)),_mm256_set1_epi8(bits==2?3:7)')
patch(f,'''            put(out,_pext_u64(key(p),pairs)|(_pext_u64(key(p+8),pairs)<<16)|
                    (_pext_u64(key(p+16),pairs)<<32)|(_pext_u64(key(p+24),pairs)<<48));
            out+=8;''','''            auto a=_pext_u64(key(p),pairs),b=_pext_u64(key(p+8),pairs);
            auto c=_pext_u64(key(p+16),pairs),d=_pext_u64(key(p+24),pairs);
            if constexpr(bits==2)put(out,a|(b<<16)|(c<<32)|(d<<48));
            else {put(out,a|(b<<24)|(c<<48));put(out+8,U((c>>16)|(d<<8)));}
            out+=4*bits;''')
patch(f,'inline void restore(View s,Out y,B alpha){\n    alignas(32) B data[tile];\n    size_t prefix=y.size()*3/16;', '''template<int bits> inline void restore(View s,Out y,B alpha){
    constexpr auto pairs=maskBits<bits>;
    alignas(32) B data[tile];
    size_t prefix=y.size()*3*bits/32;''')
patch(f,'''            auto v=key(src);src+=8;
            auto d=_mm256_setr_epi64x(_pdep_u64(v,pairs),_pdep_u64(v>>16,pairs),
                _pdep_u64(v>>32,pairs),_pdep_u64(v>>48,pairs));
            // Codes 0,1,2,3 represent 0,1,2,-1.
            auto z=_mm256_or_si256(d,_mm256_cmpeq_epi8(d,_mm256_set1_epi8(3)));''','''            auto v=key(src);
            __m256i z;
            if constexpr(bits==2){
                auto d=_mm256_setr_epi64x(_pdep_u64(v,pairs),_pdep_u64(v>>16,pairs),
                    _pdep_u64(v>>32,pairs),_pdep_u64(v>>48,pairs));
                // Codes 0,1,2,3 represent 0,1,2,-1.
                z=_mm256_or_si256(d,_mm256_cmpeq_epi8(d,_mm256_set1_epi8(3)));
            }else{
                auto hi=load(src+8);
                auto d=_mm256_setr_epi64x(_pdep_u64(v,pairs),_pdep_u64(v>>24,pairs),
                    _pdep_u64((v>>48)|(uint64_t(hi)<<16),pairs),_pdep_u64(hi>>8,pairs));
                z=_mm256_sub_epi8(_mm256_xor_si256(d,_mm256_set1_epi8(4)),_mm256_set1_epi8(4));
            }
            src+=4*bits;''')
patch(f,'if(signal==3){\n                if(auto z=tiny::pack(x,scratch)){', '''if(signal>=3){
                if(auto z=signal==3?tiny::pack<2>(x,scratch):tiny::pack<3>(x,scratch)){''')
patch(f,'out[z+20]=3;', 'out[z+20]=B(signal);')
patch(f,'mode>=1 && mode<=3','mode>=1 && mode<=4')
patch(f,'if(mode==3){\n                need(!masks && !first && !sz);tiny::restore(s,y,alpha);','''if(mode>=3){
                need(!masks && !first && !sz);
                if(mode==3)tiny::restore<2>(s,y,alpha);else tiny::restore<3>(s,y,alpha);''')
(dst/'triples.cpp').write_text(main)
