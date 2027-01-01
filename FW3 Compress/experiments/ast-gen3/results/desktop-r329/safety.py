from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'candidate.py').read_text())
# Reuse the committed R328 edge harness while leaving the candidate headers intact.
src=(lab.parent/'desktop-r298/safety.py').read_text()
exec(src[src.index("s=(lab.parent/"):src.index("(dst/'safety.cpp')")])
s=s.replace('packer.predict=packer.word=true;', 'packer.predict=packer.word=packer.fringe=true;')
s=s.replace('k<8;', 'k<16;').replace('w.back()==3+', 'w.back()==6+')
s=s.replace('                x[2*i+(k&1)]', '''                if(k>=8){
                    // Two to five high-byte exceptions per region, with both
                    // alternating and all-raw cases exercising the fallback.
                    auto count=(k-8)/2+2;
                    if((i%256)<count && (count<5 || (i/256)%2==0))high=B(1+gen()%255);
                }
                x[2*i+(k&1)]''')
s=s.replace('4194303u,4194304u','327679u,327680u,327681u,4194303u,4194304u')
s=s[:s.index('            if((n/512)%8)')]+'''            size_t off=0;
            auto compact=x.size()/512*9;
            auto scratch=enc->residualBytes.get();
            auto len=k&1?fringe::fold<true>(x,scratch+compact,scratch,off):fringe::fold<false>(x,scratch+compact,scratch,off);
            need(len==load(w.data()+size-5));
            auto corrupt=[&](auto edit){
                auto p=y.data()+n-len;
                std::memcpy(p,scratch+off,len);
                edit(p);
                try{
                    if(k&1)fringe::unfold<true>(y,len,before);
                    else fringe::unfold<false>(y,len,before);
                }catch(const std::runtime_error&){++bad;return;}
                need(false);
            };
            corrupt([](B* p){*p=5;});
            corrupt([](B* p){*p=254;});
            corrupt([&](B* p){std::memset(p,255,n/512);});
            corrupt([&](B* p){p[len-1]^=1;});
            if(k>=8 && k<14){
                corrupt([](B* p){p[2]=0;});
                corrupt([](B* p){p[3]=p[1];});
                corrupt([](B* p){p[1]=255;});
            }
'''+s[s.index('            dec->decode(w,y);need(!std::memcmp'):]
(dst/'safety.cpp').write_text(s.replace('total,raw,second,','total,even,odd,',1))
