from pathlib import Path
lab=Path(__file__).resolve().parent
s=(lab.parent/'desktop-r228/resident.cpp').read_text()
s=s.replace('#include "resident-window.hpp"','#include "../desktop-r228/resident-window.hpp"')
s=s.replace('int wmain(','''static unsigned variant;
static void (*setTrial)(unsigned);
struct Bench:RouteBase{
    using RouteBase::RouteBase;
    size_t pack(View x,Out y,Out writable={},bool defer=false,Out predicted={},const B** landed=nullptr){
        setTrial(variant);
        return RouteBase::pack(x,y,writable,defer,predicted,landed);
    }
};
int wmain(''')
s=s.replace('reader(dll.c_str(),false,width>1);','reader(fs::absolute(L"release.dll").c_str(),false,width>1);')
s=s.replace('    Pool<RouteBase> team(width,api);\n    Bytes expected;', '''    setTrial=(decltype(setTrial))GetProcAddress(api.active.mod,"setTrial");need(setTrial!=nullptr);
    Pool<Bench> team(width,api);''')
s=s.replace('need(arm<=1);','need(arm<=5); variant=arm;')
s=s.replace('arm?chooseDepth(x,width):0u','chooseDepth(x,width)')
s=s[:s.index('        if(arms.size()==1)')]+s[s.index('        std::fill(result.begin()'):]
(lab/'bench.cpp').write_text(s)
