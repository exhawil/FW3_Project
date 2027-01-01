from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'lane.py').read_text())
patch('plan.hpp','Short,Columns','Short,Columns,Trio')
patch('engine.hpp','type<=Columns','type<=Trio')
patch('engine.hpp','inline bool useColumns;',(lab/'pixels.hpp').read_text()+'''
inline bool useColumns;''')
patch('engine.hpp','        if(useColumns && n>=131072){','''        if(rgb::trial && rgb::eligible(x)){
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            rgb::forward(x,residualBytes.get(),rgb::trial);
            auto z=base.pack({residualBytes.get(),3*n/4},out.subspan(10));
            if(z && z+10<n){
                put(out.data(),hash(x));out[8]=B(rgb::trial);out[9]=x[3];
                return finish(Trio,z+10);
            }
        }
        if(useColumns && n>=131072){''')
patch('engine.hpp','        case Columns:', '''        case Trio:
            need(n>=262144 && !(n&15) && s.size()>=13 && s.size()<n-8);
            need(s[0]>=1 && s[0]<=5 && (s[1]==0 || s[1]==255));
            if(!residualBytes)residualBytes=std::make_unique_for_overwrite<B[]>(frame);
            base.unpack(s.subspan(2),{residualBytes.get(),3*n/4});
            std::memset(residualBytes.get()+3*n/4,0,4);
            rgb::inverse(residualBytes.get(),y,s[0],s[1]);break;
        case Columns:''')
s=(dst/'lane.cpp').read_text()
s='#include <wincodec.h>\n#include <wrl/client.h>\n#pragma comment(lib,"windowscodecs.lib")\n#pragma comment(lib,"ole32.lib")\n'+s
s=s.replace('    if(dir==L"rows"',(lab/'decode.inc').read_text()+'\n    if(dir==L"rows"')
s=s.replace('need(arm<=1);useColumns=arm!=0;','need(arm<=5);rgb::trial=arm;')
(dst/'pixels.cpp').write_text(s)
(lab/'pixels.ps1').write_text((lab/'clean.ps1').read_text().replace('clean.cpp','pixels.cpp').replace('clean.exe','pixels.exe'))
