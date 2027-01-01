from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1])
exec((lab/'rank.py').read_text())
s=(dst/'schedule.hpp').read_text()
s=s[:s.index('    if(!policyId')]+'''    if(!policyId || n<128)return weight(x);
    const U left=n-std::min(n,job.borrow.length);
'''+s[s.index('    // Estimate the share'):]
s=s.replace('policyId && policyId!=5','policyId')
(dst/'schedule.hpp').write_text(s)
s=(dst/'rank.cpp').read_text()
s=s.replace('need(arm<=5); policyId=arm;','need(arm<=1);')
s=s.replace('auto depth=chooseDepth(x,width);','auto depth=chooseDepth(x,width);\n        policyId=arm && depth==4?4:0;')
s=s.replace('if(dir==L"drivers" || dir==L"managed"', '''if(dir==L"wow" || dir==L"fonts" || dir==L"late" || dir==L"drivers" || dir==L"managed"''')
s=s.replace('if(system)base=fs::path(root)/L"System32";','''system=system || dir==L"wow" || dir==L"fonts" || dir==L"late";
        if(system)base=fs::path(root)/(dir==L"wow"?L"SysWOW64":dir==L"fonts"?L"Fonts":L"System32");''')
s=s.replace('native?L".sys":dir==L"programs"?L".exe":L".dll"', 'native?L".sys":dir==L"programs"?L".exe":dir==L"fonts"?L".ttf":L".dll"')
s=s.replace('for(auto& p:files){','''if(dir==L"late")std::reverse(files.begin(),files.end());
        for(auto& p:files){''')
(dst/'guard.cpp').write_text(s)
(lab/'guard.ps1').write_text((lab/'rank.ps1').read_text().replace('rank.cpp','guard.cpp').replace('rank.exe','guard.exe'))
