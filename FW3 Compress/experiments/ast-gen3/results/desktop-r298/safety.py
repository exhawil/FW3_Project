from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'candidate.py').read_text())
s=(lab.parent/'desktop-r278/safety.cpp').read_text().replace('packer.predict=true;', 'packer.predict=packer.word=true;')
s=s.replace('524288u,','262657u,524289u,').replace('4190208u,','4194303u,')
s=s[:s.index('            U v=0;')]+'''            for(size_t i=0;i<n/2;++i){
                B low=B(gen()%95+32),high=0;
                if(k==2 || k==3)high=i%1029==1?B(gen()|1):0;
                if(k==4 || k==5)high=B(gen()|1);
                if(k==6 || k==7){
                    low=i%33?low:255;
                    high=i>=n/2-41?255:0;
                }
                x[2*i+(k&1)]=low;
                x[2*i+1-(k&1)]=high;
            }
            if(n&1)x[n-1]=255;
'''+s[s.index('            auto before='):]
s=s[:s.index('            if(w[11]')]+'''            if(w[11]!=Shrink){need(n<262144 || k==4 || k==5);++fallback;continue;}
            need(n>=262144 && k!=4 && k!=5 && w.back()==3+8*(k&1));
            if(k&1)++second;else ++raw;
'''+s[s.index('            auto rejects='):]
s=s.replace('seal(w,DiffMap','seal(w,Shrink')
s=s[:s.index('            if(!load(w.data()')]+'''            negative([&]{w.back()^=8;});
            negative([&]{w.back()=2;});
            negative([&]{put(w.data()+size-5,~0u);});
            negative([&]{put(w.data()+size-5,load(w.data()+size-5)+1);});
            negative([&]{w[size-14]^=1;});
            if((n/512)%8)negative([&]{w[size-14]|=128;});
            if(n>=262657 && k>=2 && k<=3){
                size_t first=size-13-(n/512+7)/8;
                negative([&]{w[first]^=3;});
            }
'''+s[s.index('            dec->decode(w,y);need(!std::memcmp'):]
(dst/'safety.cpp').write_text(s.replace('total,raw,second,','total,even,odd,',1))
