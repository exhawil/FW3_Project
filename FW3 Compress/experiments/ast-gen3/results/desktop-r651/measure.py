from pathlib import Path
exec(Path(__file__).with_name('trace.py').read_text().replace("with_name('batch.py')","with_name('auto.py')"))
(dst/'measure.cpp').write_text(main)
