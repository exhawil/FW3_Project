from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
main=main.replace('restoreArm(arm,wire,Out(result),decoder)','resident::restore(wire,Out(result),decoder)')
(dst/'legacy.cpp').write_text(main)
