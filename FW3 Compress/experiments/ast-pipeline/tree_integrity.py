"""Exercise only a newly created synthetic tree. No project files needed."""
from pathlib import Path
import os, random, struct, subprocess, sys, tempfile
from tree_lab import scan, digest

exe=Path(sys.argv[1]).resolve(strict=True)
rng=random.Random(293891)
unit=8*1024*1024
with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
    work=Path(directory)
    source=work/'sample'
    source.mkdir()
    (source/'empty'/'folder').mkdir(parents=True)
    (source/'한글 α').mkdir()
    for group in range(4):
        folder=source/f'crowded-{group}'
        folder.mkdir()
        for j in range(96):
            (folder/str(j)).write_bytes(bytes([group,j])*240)
    for i in range(18):
        (source/'한글 α'/str(i)).write_bytes(bytes(range(i)))
    repeated=rng.randbytes(2048)
    for i in range(52):
        (source/('duplicate'+str(i))).write_bytes(repeated)
    changed=bytearray(repeated)
    changed[101]^=1
    (source/'changed').write_bytes(changed)
    (source/'constant').write_bytes(bytes([107])*3000)
    (source/'exact').write_bytes(bytes(unit))
    (source/'many').write_bytes(bytes(unit)+repeated*4096+b'x')
    (source/'many-copy').write_bytes(bytes(unit)+repeated*4096+b'x')
    (source/'many-near').write_bytes(bytes(unit)+repeated*4096+b'y')
    for j in range(9):
        (source/('split'+str(j))).write_bytes(bytes([51])*(unit//2+1))
    (source/'tail').write_bytes(rng.randbytes(unit+997))
    (source/'long'/('q'*110)/('r'*110)).mkdir(parents=True)
    (source/'long'/('q'*110)/('r'*110)/'end').write_bytes(b'last')
    for p in source.rglob('*'):
        os.utime(p,ns=(1654220000123456700,1654240000123456700))
    expected=scan(source)
    def run(op,workers,success=True):
        args=[exe,op,str(workers)]
        if op=='pack':args.append(source)
        result=subprocess.run(args,cwd=work,capture_output=True,timeout=90)
        if result.returncode!=(0 if success else 1):
            raise RuntimeError((op,workers,result.stdout,result.stderr))
    archive=work/'bundle.ast'
    dest=work/'ast-out'
    for workers in [1,20]:
        run('pack',workers)
        original=archive.read_bytes()
        run('pack',workers,False)
        assert archive.read_bytes()==original
        run('unpack',21-workers)
        assert expected==scan(dest)
        for k,(size,stamp) in expected.items():
            if size is not None:assert digest(source/k)==digest(dest/k)
        run('unpack',workers,False)
        assert scan(dest)==expected
        dest.rename(work/('ok'+str(workers)))
        _,raw,packed,count,_,_=struct.unpack_from('<6Q',original)
        first=48+packed
        offsets=[struct.unpack_from('<Q',original,first+24*j)[0] for j in range(count)]
        assert len(offsets)-len(set(offsets))>=12
        assert max(offsets.count(pos) for pos in offsets)==8
        def tagged(tag):return next(pos for pos in offsets if original[pos]==tag)
        for pos in [0,48,first,tagged(129)+4,tagged(130)+1,tagged(131),len(original)-1]:
            bad=bytearray(original)
            bad[pos]^=128
            archive.write_bytes(bad)
            run('unpack',workers,False)
            assert not dest.exists()
        archive.write_bytes(original[:-1])
        run('unpack',workers,False)
        assert not dest.exists()
        archive.unlink()
    assert expected==scan(source)
    print('Tree round trips, timestamps, collisions, corruptions and truncations passed.')

