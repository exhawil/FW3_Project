from pathlib import Path
exec(Path(__file__).with_name('auto.py').read_text())
e=(lab.parent/'desktop-r278/safety.cpp').read_text().split('int wmain')[0]
(dst/'guard.cpp').write_text(main[:main.index('int wmain(')]+e[e.index('struct Edge'):]+(lab/'guard.inc').read_text())
