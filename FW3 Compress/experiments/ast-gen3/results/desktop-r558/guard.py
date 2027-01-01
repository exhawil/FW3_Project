from pathlib import Path
exec(Path(__file__).with_name('compare.py').read_text())
exec((lab/'choice.py').read_text())
s=main[:main.index('int wmain(')]
edge=(lab.parent/'desktop-r278/safety.cpp').read_text().split('int wmain')[0]
s+=edge[edge.index('struct Edge'):]
s+='using Byte=B;using Output=Out;\n'+code()+'\n'+(lab/'guard.inc').read_text()
(dst/'guard.cpp').write_text(s)
