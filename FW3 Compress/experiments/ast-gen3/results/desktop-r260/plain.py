from pathlib import Path
lab=Path(__file__).resolve().parent
s=(lab/'bench.cpp').read_text()
s=s[:s.index('static unsigned variant;')]+s[s.index('int wmain('):]
s=s[:s.index('    setTrial=')]+'''    RouteApi reference(fs::absolute(L"release.dll").c_str(),true,width>1);
    Pool<RouteBase> current(width,api),baseline(width,reference);
'''+s[s.index('    Pool<RouteBase> decoder'):]
s=s.replace('need(arm<=5); variant=arm;', 'need(arm<=1); auto& team=arm?current:baseline;')
(lab/'plain.cpp').write_text(s)
(lab/'plain.ps1').write_text((lab/'bench.ps1').read_text().replace('bench.cpp','plain.cpp').replace('bench.exe','plain.exe'))
