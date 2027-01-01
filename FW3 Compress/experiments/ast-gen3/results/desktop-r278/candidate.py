from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'select.py').read_text())
patch('route-run.hpp','struct RouteApi {','struct RouteApi {\n    bool predict=false;')
patch('engine.hpp','inline bool enableTest;','')
patch('engine.hpp','if(enableTest && rgb::eligible(x))','if(base.api.predict && rgb::eligible(x))')
s=(dst/'select.cpp').read_text()
s=s.replace('enableTest=arm!=0;', 'api.predict=arm!=0;')
s=s.replace('if(dir==L"images" || dir==L"holdout")','if(dir==L"images" || dir==L"holdout" || dir==L"middle")')
s=s.replace('        files.resize(files.size()/2);','''        if(dir==L"middle"){
            auto third=files.size()/3;
            files=std::vector<fs::path>(files.begin()+third,files.begin()+third*2);
        }else files.resize(files.size()/2);
        size_t used=0;''')
s=s.replace('            pos+=bytes;if(pos>=192u<<20)break;', '''            pos+=bytes;++used;if(pos>=192u<<20)break;''')
s=s.replace('        need(pos>=8u<<20);','''        if(dir!=L"middle")need(used<=files.size()*2/3);
        need(pos>=8u<<20);''')
(dst/'candidate.cpp').write_text(s)
(lab/'candidate.ps1').write_text((lab/'select.ps1').read_text().replace('select.cpp','candidate.cpp').replace('select.exe','candidate.exe'))
