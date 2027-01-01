# Reproduce just the adopted R328 headers in an empty private scratch tree.
from pathlib import Path
import sys, runpy
from tempfile import TemporaryDirectory
out=Path(sys.argv[1]).resolve()
out.mkdir(exist_ok=True,parents=True)
if any(out.iterdir()):raise ValueError('expected an empty scratch directory')
with TemporaryDirectory(dir=out) as scratch:
    sys.argv=[__file__,scratch]
    runpy.run_path(str(Path(__file__).with_name('candidate.py')))
    for header in Path(scratch).glob('*.hpp'):
        (out/header.name).write_bytes(header.read_bytes())
