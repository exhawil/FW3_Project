from pathlib import Path
exec(Path(__file__).with_name('tiny.py').read_text())
patch(f,'U changes=0,raw=0,wide=0;', 'U changes=0,raw=0,wide=0,vary=0;')
patch(f,'auto last=fetch(p),prev=last;', 'auto before=_mm_setzero_si128(),last=fetch(p),prev=last;')
patch(f,'auto delta=_mm_cmpeq_epi8(diff,_mm_setzero_si128());','''if(j!=16)vary+=16-std::popcount(U(_mm_movemask_epi8(_mm_cmpeq_epi8(diff,before))));
            before=diff;
            auto delta=_mm_cmpeq_epi8(diff,_mm_setzero_si128());''')
patch(f,'arm==2 && raw>=896 && raw<=1344 && wide<=4','arm==2 && raw>=896 && raw<=1344 && wide<=64 && vary>=768')
patch(f,'_mm_set1_epi8(1)),_mm_set1_epi8(2));','_mm_set1_epi8(1)),_mm_set1_epi8(3));')
patch(f,'_mm256_set1_epi8(1)),_mm256_set1_epi8(2));','_mm256_set1_epi8(1)),_mm256_set1_epi8(3));')
patch(f,'''            // Two-bit signed residuals. Code 2 requires an exception for a valid encoder.
            auto z=_mm256_sub_epi8(_mm256_xor_si256(d,_mm256_set1_epi8(2)),_mm256_set1_epi8(2));''','''            // Codes 0,1,2,3 represent 0,1,2,-1.
            auto z=_mm256_or_si256(d,_mm256_cmpeq_epi8(d,_mm256_set1_epi8(3)));''')
(dst/'quart.cpp').write_text(main)
