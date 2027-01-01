from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'stress.py').read_text())
def patch(f,a,b):
    text=(dst/f).read_text()
    assert text.count(a)==1,a
    (dst/f).write_text(text.replace(a,b))
patch('plan.hpp','Bundle,Short','Bundle,Short,Columns')
patch('engine.hpp','type<=Short','type<=Columns')
patch('engine.hpp','struct Record{',(lab/'lanes.hpp').read_text()+'''
inline bool useColumns;
struct Record{''')
patch('engine.hpp','        if(n>=131072){\n            size_t z=0;', '''        if(useColumns && n>=131072){
            if(auto z=lanes::pack(x,out)){
                put(out.data(),hash(x));
                return finish(Columns,z);
            }
        }
        if(n>=131072){
            size_t z=0;''')
patch('engine.hpp','        case Short:{','''        case Columns:
            need(n>=131072 && s.size()<n);
            lanes::unpack(s,y);break;
        case Short:{''')
basecode=(dst/'clean.cpp').read_text()
s=(dst/'stress.cpp').read_text()
s=s.replace('    }else need(false);','    }else '+basecode[basecode.index('if(dir==L"wow"'):basecode.index('    return b;')])
s=s.replace('need(arm<=1);','need(arm<=1);useColumns=arm!=0;')
s=s.replace('    RouteApi reference(fs::absolute(L"release.dll").c_str(),true,width>1);','')
s=s.replace('Pool<RouteBase> current(width,api),baseline(width,reference);','Pool<RouteBase> team(width,api);')
s=s.replace('auto& team=arm?current:baseline;','')
(dst/'lane.cpp').write_text(s)
(lab/'lane.ps1').write_text((lab/'clean.ps1').read_text().replace('clean.cpp','lane.cpp').replace('clean.exe','lane.exe'))
