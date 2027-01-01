from pathlib import Path
exec(Path(__file__).with_name('lift.py').read_text())
patch(f,'namespace strata {',(lab/'tiny.inc').read_text()+'\nnamespace strata {')
patch(f,'U changes=0,raw=0;', 'U changes=0,raw=0,wide=0;')
patch(f,'auto delta=_mm_cmpeq_epi8(q,_mm_alignr_epi8(q,last,12));','''auto diff=_mm_sub_epi8(q,_mm_alignr_epi8(q,last,12));
            auto delta=_mm_cmpeq_epi8(diff,_mm_setzero_si128());
            auto high=_mm_subs_epu8(_mm_add_epi8(diff,_mm_set1_epi8(1)),_mm_set1_epi8(2));
            wide+=16-std::popcount(U(_mm_movemask_epi8(_mm_cmpeq_epi8(high,_mm_setzero_si128()))));''')
patch(f,'bool plain=arm==2 || (arm>=3 && raw+(arm-3)*32<changes);','''if(arm==2 && raw>=896 && raw<=1344 && wide<=4)return 3;
    bool plain=raw<changes;''')
patch(f,'            U mode=signal;', '''            if(signal==3){
                if(auto z=tiny::pack(x,scratch)){
                    std::memcpy(out.data(),scratch,z);
                    put(out.data()+z,hash(x));std::memset(out.data()+z+8,0,12);
                    out[z+20]=3;out[z+21]=x[3];return finish(Strata,z+22);
                }
                signal=2;
            }
            U mode=signal;''')
patch(f,'mode>=1 && mode<=2','mode>=1 && mode<=3')
patch(f,'            s=s.first(s.size()-22);','''            s=s.first(s.size()-22);
            if(mode==3){
                need(!masks && !first && !sz);tiny::restore(s,y,alpha);
                need(hash(y)==key(meta.data()));return;
            }''')
main=main.replace('    if(dir==L"raster"){','''    if(dir==L"steps" || dir==L"near" || dir==L"slopes"){
        b.resize(64u<<20);U seed=6750321;
        auto draw=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
        B c[3]{};
        for(size_t i=0;i<b.size();i+=4){
            for(int j=0;j<3;j++){
                auto v=draw();
                int step=dir==L"steps"?int(v%3)-1:dir==L"near"?int(v%5)-2:int((i/16384+j)%3)-1;
                c[j]=B(c[j]+step);
                if(i%16384==0)c[j]=B(v);
                b[i+j]=c[j];
            }
            b[i+3]=255;
        }
        return b;
    }
    if(dir==L"raster"){''')
(dst/'tiny.cpp').write_text(main)
