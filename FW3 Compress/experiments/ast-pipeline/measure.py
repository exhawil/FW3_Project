"""Run from the fixture directory. Only the AST result is refreshable."""
from pathlib import Path
from hashlib import sha256
from time import perf_counter
import csv, shutil, subprocess, sys

exe = Path(sys.argv[1]).resolve()

def hashes(root):
    return {p.relative_to(root):sha256(p.read_bytes()).hexdigest()
            for p in root.rglob('*') if p.is_file()}

def run(op, threads, codec):
    start = perf_counter()
    subprocess.run([exe,op,str(threads),codec],check=True,timeout=90)
    return round((perf_counter()-start)*1000,3)

truth = hashes(Path('corpus'))
digest = sha256()
for i in range(3112):
    p = Path('corpus')/str(i%32)/str(i)
    data = p.read_bytes()
    digest.update(len(data).to_bytes(4,'little'))
    digest.update(data)
if len(truth)!=3112 or digest.hexdigest()!='549254ee19a23768f8632b8ba3a76bdc934c6958cfc47112db07e61c6f7bd31a':
    raise ValueError('different corpus')
with open(sys.argv[2],'x',newline='') as log:
    writer = csv.writer(log)
    writer.writerow(['codec','threads','trial','bytes','pack_ms','unpack_ms'])
    for i in range(4):
        for n in (1,20):
            if Path('out').exists() or Path('trial.bin').exists():
                raise FileExistsError('use an empty scratch directory with corpus only')
            a = run('pack',n,'ast')
            b = run('unpack',n,'ast')
            if hashes(Path('out/corpus'))!=truth:
                raise ValueError('round trip mismatch')
            row = ['ast',n,i,Path('trial.bin').stat().st_size,a,b]
            writer.writerow(row)
            log.flush()
            print(row,flush=True)
            Path('trial.bin').unlink()
            shutil.rmtree('out')
