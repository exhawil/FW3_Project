from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'pixels.py').read_text())
f=dst/'engine.hpp'
s=f.read_text().replace('3*n/4},out.subspan(10)','3*n/4},out')
s=s.replace('put(out.data(),hash(x));out[8]=B(rgb::trial);out[9]=x[3];','put(out.data()+z,hash(x));out[z+8]=B(rgb::trial);out[z+9]=x[3];')
s=s[:s.index('        case Trio:')]+s[s.index('        case Columns:'):]
f.write_text(s)
patch('engine.hpp','        const auto original=key(s.data());','''        if(kind==Trio){
            need(n>=262144 && !(n&15) && s.size()>=21 && s.size()<n);
            auto meta=s.last(10);auto mode=meta[8],alpha=meta[9];
            need(mode>=1 && mode<=5 && (alpha==0 || alpha==255));
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            base.unpack(s.first(s.size()-10),{residualBytes.get(),3*n/4});
            std::memset(residualBytes.get()+3*n/4,0,4);
            rgb::inverse(residualBytes.get(),y,mode,alpha);
            need(hash(y)==key(meta.data()));return;
        }
        const auto original=key(s.data());''')
(dst/'trio.cpp').write_text((dst/'pixels.cpp').read_text())
(lab/'trio.ps1').write_text((lab/'pixels.ps1').read_text().replace('pixels.cpp','trio.cpp').replace('pixels.exe','trio.exe'))
