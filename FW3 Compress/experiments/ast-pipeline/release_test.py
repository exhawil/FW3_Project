"""Round-trip the shipping CLI in a fresh scratch directory."""
import json, os, random, subprocess, sys, tempfile, time
from pathlib import Path
from tree_lab import scan, digest

exe=Path(sys.argv[1]).resolve(strict=True)
with tempfile.TemporaryDirectory(dir=Path.cwd()) as scratch:
    root=Path(scratch)
    def run(*args,ok=True):
        r=subprocess.run([exe,*args],cwd=root,capture_output=True,timeout=120)
        if (r.returncode==0)!=ok or r.returncode not in (0,1):
            raise RuntimeError(args,r.returncode,r.stdout[:160],r.stderr[:200])
        return r.stdout

    src=root/'sample'
    (src/'한글'/'empty').mkdir(parents=True)
    (src/'한글'/'zero').touch()
    (src/'한글'/'text').write_text('왕복 확인',encoding='utf8')
    (src/'skip.tmp').write_bytes(b'skip')
    (src/'.git').mkdir()
    (src/'.git'/'ignore').write_bytes(b'git')
    rng=random.Random(87)
    data=rng.randbytes(9*1024*1024+57)
    for i in range(3):(src/f'big{i}').write_bytes(data)
    for i in range(120):(src/f'small{i}').write_bytes(bytes([i%11])*120)
    for p in src.rglob('*'):os.utime(p,ns=(1704067200123456700,)*2)
    before=scan(src)
    for n in (1,20):
        arc=root/f'round{n}.ast'
        run('compress',src,'--output',arc,'--threads',str(n))
        run('test',arc,'--threads',str(21-n))
        rows=json.loads(run('list',arc,'--json'))
        assert len(rows)==len(before)+1 and any(r['path']=='sample/한글/text' for r in rows)
        out=root/f'out{n}'
        run('extract',arc,'--output',out,'--threads',str(21-n),'--on-conflict','fail')
        assert scan(out/'sample')==before
        for name,(size,stamp) in before.items():
            if size is not None:assert digest(out/'sample'/name)==digest(src/name)
        run('extract',arc,'--output',out,'--on-conflict','fail',ok=False)
        f=out/'sample'/'big1'
        f.write_bytes(b'keep')
        run('extract',arc,'--output',out,'--include','sample/big1','--on-conflict','skip')
        assert f.read_bytes()==b'keep'
        run('extract',arc,'--output',out,'--include','sample/big1','--on-conflict','overwrite')
        assert f.read_bytes()==data
        subset=root/f'subset{n}'
        run('extract',arc,'--output',subset,'--include','sample/한글')
        assert scan(subset/'sample'/'한글')==scan(src/'한글')
        assert not (subset/'sample'/'big0').exists()
    run('compress',src,'--output','filtered.ast','--exclude-common')
    assert not any('skip.tmp' in r['path'] or '.git' in r['path'] for r in json.loads(run('list','filtered.ast','--json')))
    run('compress',src,'--output',src/'recursive.ast',ok=False)
    run('compress',src,'--output','level.ast','--level','2',ok=False)
    run('compress',src/'big0',src/'big1','--output','pair.ast')
    run('extract','pair.ast','--output','multi')
    assert digest(root/'multi'/'pair'/'big1')==digest(src/'big1')
    original=(root/'pair.ast').read_bytes()
    corrupt=root/'damaged.ast'
    for pos in [0,48,len(original)//2,len(original)-1]:
        bad=bytearray(original)
        bad[pos]^=32
        corrupt.write_bytes(bad)
        run('test',corrupt,ok=False)
    dest=root/'guard'/'damaged'
    dest.mkdir(parents=True)
    (dest/'big0').write_bytes(b'keep')
    run('extract',corrupt,'--output','guard','--on-conflict','overwrite',ok=False)
    assert (dest/'big0').read_bytes()==b'keep'
    corrupt.write_bytes(original[:-1])
    run('test',corrupt,ok=False)
    assert scan(src)==before and not list(root.rglob('.fw3tmp-*'))
    if '--interrupt' in sys.argv:
        for cmd in [['compress',src,'--output','abort.ast'],['extract','round20.ast','--output','abort']]:
            proc=subprocess.Popen([exe,*cmd,'--threads','1'],cwd=root,stdout=subprocess.DEVNULL)
            try:
                limit=time.monotonic()+12
                while proc.poll() is None and time.monotonic()<limit:
                    if list(root.rglob('.fw3tmp-*')):break
                assert proc.poll() is None
                proc.kill()
                proc.wait(timeout=10)
            finally:
                if proc.poll() is None:proc.kill();proc.wait()
            run('cleanup-interrupted')
            assert not list(root.rglob('.fw3tmp-*')) and not (root/'abort.ast').exists()
            assert scan(src)==before and digest(src/'big0')==digest(out/'sample'/'big0')
            run('test','round20.ast')
    print('Release AST round trips, listing, selection, conflicts, exclusions, corruption and recovery passed')
