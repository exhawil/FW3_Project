from pathlib import Path
exec(Path(__file__).with_name('planes.py').read_text())
s=(dst/f).read_text()
lo=s.index('inline bool eligible(')
hi=s.index('inline bool forward(',lo)
r=s[lo:hi]
r=r.replace('inline bool eligible(View x)','inline U probe(View x,U arm)').replace('U changes=0;', 'U changes=0,raw=0;')
r=r.replace('auto prev=fetch(p);','auto last=fetch(p),prev=last;')
r=r.replace('auto q=fetch(p+j);','''auto q=fetch(p+j);
            auto delta=_mm_cmpeq_epi8(q,_mm_alignr_epi8(q,last,12));
            raw+=16-std::popcount(U(_mm_movemask_epi8(delta)));last=q;''')
r=r.replace('return changes>=4 && changes<=768;', '''if(!arm)return changes>=4 && changes<=768;
    bool plain=arm==2 || (arm>=3 && raw+(arm-3)*32<changes);
    auto count=plain?raw:changes;
    return count>=4 && count<=1344?(plain?2:1):0;''')
s=s[:lo]+r+s[hi:]
a=s.index('inline bool forward(')
b=s.index('namespace diffmap')
r=s[a:b].replace('inline bool forward','template<bool lift=true> inline bool forward').replace('inline void inverse','template<bool lift=true> inline void inverse').replace('q=_mm_sub_epi8(q,greens(q));','if constexpr(lift)q=_mm_sub_epi8(q,greens(q));').replace('q=_mm_add_epi8(q,greens(q));','if constexpr(lift)q=_mm_add_epi8(q,greens(q));')
s=s[:a]+r+s[b:]
s=s.replace('template<int mode>','template<bool lift>').replace('rgb::forward(x.subspan(i,n),data,x[3]))return {};','rgb::forward<lift>(x.subspan(i,n),data,x[3]))return {};')
a=s.index('namespace strata')
b=s.index('namespace words',a)
r=s[a:b].replace('mode!=2','true').replace('mode>=4','false').replace('rgb::inverse(', 'rgb::inverse<lift>(')
s=s[:a]+r+s[b:]
a=s.index('        if(base.api.variant && base.api.predict')
b=s.index('            if(auto len=r.data.size()',a)
s=s[:a]+'''        auto signal=base.api.predict?rgb::probe(x,base.api.variant):0;
        if(base.api.variant && signal){
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            auto scratch=residualBytes.get();
            U mode=signal;
            auto r=mode==1?strata::compact<true>(x,scratch):strata::compact<false>(x,scratch);
'''+s[b:]
s=s.replace('base.api.variant>3?32768:131072','32768').replace('!base.api.variant && base.api.predict && rgb::eligible(x)','!base.api.variant && signal')
s=s.replace('mode>=2 && mode<=4','mode>=1 && mode<=2')
a=s.index('            if(mode==4)strata')
b=s.index('            need(hash(y)',a)
s=s[:a]+'''            if(mode==1)strata::restore<true>(s,y,alpha,masks,first);
            else strata::restore<false>(s,y,alpha,masks,first);
'''+s[b:]
(dst/f).write_text(s)
(dst/'lift.cpp').write_text(main)
