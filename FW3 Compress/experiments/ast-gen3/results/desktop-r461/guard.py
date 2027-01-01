from pathlib import Path
exec(Path(__file__).with_name('compact.py').read_text())
source=(base.parent/'desktop-r383/guard.inc').read_text().split('int wmain()try')[0]
(dst/'guard.cpp').write_text(source+(lab/'guard.inc').read_text())
