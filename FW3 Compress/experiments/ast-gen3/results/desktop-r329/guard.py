from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'selected.py').read_text())
exec((lab/'safe.py').read_text().split("exec((lab/'final.py').read_text())")[1])
s=(dst/'safe.cpp').read_text()
s=s.replace('int raw=0,second=0,','int omitted=0,raw=0,second=0,')
s=s.replace('w.back()==6+8*(k&1)','(w.back()&14)==6+8*(k&1)')
s=s.replace('            need(len==load(w.data()+size-5));','''            bool empty=len==257*(n/512)+n%512;
            need((w.back()&1)==empty);
            need(len-(empty?n/512:0)==load(w.data()+size-5));
            negative([&]{w.back()^=1;});
            if(empty){
                ++omitted;
                auto used=len-n/512;
                auto p=y.data()+n-used;
                std::memcpy(p,scratch+off+n/512,used);
                p[used-1]^=128;
                bool caught=false;
                try{
                    if(k&1)fringe::unfold<true,true>(y,used,before);
                    else fringe::unfold<false,true>(y,used,before);
                }catch(const std::runtime_error&){caught=true;++bad;}
                need(caught);
            }''')
s=s.replace('need(raw && second && fallback);','need(raw && second && fallback && omitted && omitted<raw+second);')
s=s.replace('fallback,rejected','fallback,rejected,omitted').replace(r'%d\n",total,raw,second,fallback,bad',r'%d,%d\n",total,raw,second,fallback,bad,omitted')
(dst/'guard.cpp').write_text(s)
