from pathlib import Path
exec(Path(__file__).with_name('selected.py').read_text())
prefix=(base/'guard.inc').read_text().split('int wmain()try')[0]
(dst/'guard.cpp').write_text(prefix+(lab/'guard.inc').read_text())
