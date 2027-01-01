from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
s=Path(__file__).resolve().parent.parent/'desktop-r632'
import tempfile
with tempfile.TemporaryDirectory(dir=dst) as temp:
    import subprocess
    subprocess.run([sys.executable,'-B',str(s/'strict.py'),str(Path(temp)/'strict')],check=True)
    seed=(Path(temp)/'strict/strict.cpp').read_text()
main=main[:main.index('    RouteApi writer(')]+seed[seed.index('    struct Test {'):]
(dst/'whole.cpp').write_text(main)
