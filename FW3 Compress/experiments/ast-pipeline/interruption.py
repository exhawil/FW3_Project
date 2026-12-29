"""Kill only our own trial process after it has written data, then retry."""
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
import tempfile
import time

exe = Path(sys.argv[1]).resolve()
fixture = Path(__file__).resolve().with_name("fixture.py")
source = Path(sys.argv[2]).resolve()


def hashes(directory):
    return {p.relative_to(directory): sha256(p.read_bytes()).digest()
            for p in directory.rglob("*") if p.is_file()}


with tempfile.TemporaryDirectory(dir=Path.cwd()) as work:
    root = Path(work)
    subprocess.run([sys.executable, fixture, source], cwd=root, check=True)
    original = hashes(root/"corpus")
    marker = root/".fw3-ast-00000000000000000000000000000000.part"
    marker.write_bytes(b"unrelated")
    leftovers = {marker}
    for op, target in [("pack", "trial.bin"), ("unpack", "out")]:
        for workers in ("1", "20"):
            proc = subprocess.Popen([exe, op, workers, "ast"], cwd=root)
            deadline = time.monotonic()+60
            try:
                while proc.poll() is None and time.monotonic()<deadline:
                    pending = set(root.glob(".fw3-ast-*.part"))-leftovers
                    if len(pending)==1:
                        stage = next(iter(pending))
                        if ((op=="pack" and stage.stat().st_size>1048576) or
                                (op=="unpack" and any((stage/"corpus").glob("*/*")))):
                            proc.kill()
                            break
                    time.sleep(0.002)
                else:
                    raise RuntimeError("did not observe an in-progress "+op)
            finally:
                if proc.poll() is None:
                    proc.kill()
                proc.wait(timeout=30)
            if not proc.returncode or (root/target).exists() or not stage.exists():
                raise RuntimeError("interrupted "+op+" published output")
            leftovers.add(stage)
            print(op, workers, "interrupted before publication")
        subprocess.run([exe, op, "20", "ast"], cwd=root, check=True, timeout=90)
        if set(root.glob(".fw3-ast-*.part"))!=leftovers or marker.read_bytes()!=b"unrelated":
            raise RuntimeError("unexpected staging changes")
        if op=="pack":
            archive_hash = sha256((root/"trial.bin").read_bytes()).digest()
    if sha256((root/"trial.bin").read_bytes()).digest()!=archive_hash:
        raise RuntimeError("archive changed during extraction")
    if hashes(root/"corpus")!=original or hashes(root/"out/corpus")!=original:
        raise RuntimeError("file mismatch")
    print(len(original), "source and restored files matched after restart")
