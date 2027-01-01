from pathlib import Path
exec(Path(__file__).with_name('bounds.py').read_text())
s=s[:s.index('    puts("n,t,arm')]+(lab/'all.inc').read_text()
(dst/'all.cpp').write_text(s)
