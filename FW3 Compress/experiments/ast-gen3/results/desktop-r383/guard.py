from pathlib import Path
exec(Path(__file__).with_name('chosen.py').read_text())
(dst/'guard.cpp').write_text((lab/'guard.inc').read_text())
