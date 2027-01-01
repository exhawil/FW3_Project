from pathlib import Path
exec(Path(__file__).with_name('fuse.py').read_text().replace("'fuse.inc'","'vector.inc'"))
