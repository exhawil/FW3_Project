from pathlib import Path
exec(Path(__file__).with_name('guard.py').read_text())
s=s[:s.index('    int modes')] + (lab/'edges.inc').read_text()+s[s.index('    return 0;\n}catch'):]
(dst/'edges.cpp').write_text(s)
