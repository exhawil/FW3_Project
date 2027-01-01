from pathlib import Path
exec(Path(__file__).with_name('whole.py').read_text())
exec(Path(__file__).with_name('grouped.py').read_text())
s=(dst/'whole.cpp').read_text()
s=s.replace('U width,U readWidth)','U width,U readWidth,bool candidate)').replace('reader(r.c_str(),false,readWidth>1)','reader(r.c_str(),false,candidate && readWidth>1)').replace('width,readWidth);','width,readWidth,!old);')
assert 'candidate &&' in s and 'readWidth,!old' in s
(dst/'comboall.cpp').write_text(s)
