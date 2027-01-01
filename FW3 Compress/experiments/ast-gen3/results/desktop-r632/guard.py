from pathlib import Path
exec(Path(__file__).with_name('compare.py').read_text())
s=main[:main.index('int wmain(')]
e=(lab.parent/'desktop-r278/safety.cpp').read_text().split('int wmain')[0]
s+=e[e.index('struct Edge'):]
(dst/'guard.cpp').write_text(s+(lab/'guard.inc').read_text())
