from pathlib import Path
exec(Path(__file__).with_name('valid.py').read_text())
exec(Path(__file__).with_name('grouped.py').read_text())
s=(dst/'valid.cpp').read_text()
s=s.replace('int wmain()try{','int wmain(int argc,wchar_t**)try{')
s=s.replace('L"newread.dll").c_str(),false,false','L"newread.dll").c_str(),false,argc==2')
assert 'argc==2' in s
(dst/'verify.cpp').write_text(s)
