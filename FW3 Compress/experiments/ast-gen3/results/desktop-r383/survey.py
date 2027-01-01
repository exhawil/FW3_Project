from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
(dst/'survey.cpp').write_text(main[:main.index('int wmain(')]+(lab/'survey.inc').read_text())
