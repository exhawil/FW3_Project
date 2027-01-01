from pathlib import Path
exec(Path(__file__).with_name('paired.py').read_text())
exec(Path(__file__).with_name('grouped.py').read_text())
s=(dst/'paired.cpp').read_text()
key='reader(fs::absolute(L"release.dll").c_str(),false,width>1)'
assert s.count(key)==1
(dst/'combo.cpp').write_text(s.replace(key,key.replace('width>1','false')))
