from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
(dst/'legacy.cpp').write_text(main)
