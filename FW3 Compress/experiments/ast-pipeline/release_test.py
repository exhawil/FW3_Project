"""Round-trip the shipping CLI in a fresh scratch directory."""
import json, os, random, struct, subprocess, sys, tempfile, time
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

    if '--duo' in sys.argv:
        # Exercise the record switch and partial last packets. Read every
        # archive with a different worker count. Use fresh unrelated inputs.
        group=root/'frames'
        group.mkdir()
        randomizer=random.Random(1989)
        for i,n in enumerate((131071,131072,131073,1048575,1048576,1048577,
                              4194303,4194304,4194305,4325375,4325376,
                              8388607,8388608,8388609,8519680)):
            chunk=randomizer.randbytes(12289)
            (group/f'{i:02}.dat').write_bytes((chunk*(n//len(chunk)+1))[:n])
        for n in (1,20):
            arc=root/f'duo{n}.ast'
            run('compress',group,'--output',arc,'--threads',str(n))
            data=bytearray(arc.read_bytes())
            sig,_,meta,count,_,_=struct.unpack_from('<6Q',data)
            assert sig==0x0002545341335746
            records=[struct.unpack_from('<QIIQ',data,48+meta+24*i) for i in range(count)]
            assert all((data[off]==132)==(raw>=131072) for off,z,raw,_ in records)
            assert any(data[off]==132 and z<raw//2 for off,z,raw,_ in records)
            run('test',arc,'--threads',str(21-n))
            target=root/f'frames{n}'
            run('extract',arc,'--output',target,'--threads',str(21-n))
            for p in group.iterdir():
                assert p.read_bytes()==(target/'frames'/p.name).read_bytes()
            off,z,raw,_=next(r for r in records if r[2]==8388608)
            for pos in (6,off,off+1,off+9,off+13,off+z-1):
                data[pos]^=3
                (root/'bad-duo.ast').write_bytes(data)
                run('test','bad-duo.ast',ok=False)
                data[pos]^=3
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
        # Changed-only must preserve identity and timestamps even for a
        # multi-piece file. A late mismatch has to replay the entire prefix.
        stamp=1609459200123456700
        os.utime(f,ns=(stamp,stamp))
        key=f.stat().st_ino
        run('extract',arc,'--output',out,'--changed-only','--on-conflict','fail','--threads',str(n))
        assert (f.stat().st_ino,f.stat().st_mtime_ns)==(key,stamp)
        for at in [0,65535,8*1024*1024-1,8*1024*1024,len(data)-1]:
            with f.open('r+b') as stream:
                stream.seek(at)
                stream.write(bytes([data[at]^1]))
            altered=digest(f)
            for policy in ('skip','fail','overwrite'):
                run('extract',arc,'--output',out,'--include','sample/big1','--changed-only',
                    '--on-conflict',policy,'--threads',str(n),ok=policy!='fail')
                if policy!='overwrite':assert digest(f)==altered
                else:assert f.read_bytes()==data
                assert not list(out.rglob('.fw3tmp-*'))
        # A skipped sibling can be a required source for a missing file.
        same=out/'sample'/'big2'
        same.unlink()
        f.write_bytes(b'keep')
        run('extract',arc,'--output',out,'--on-conflict','skip','--threads',str(n))
        assert same.read_bytes()==data and f.read_bytes()==b'keep'
        run('extract',arc,'--output',out,'--changed-only','--on-conflict','overwrite')
        assert f.read_bytes()==data
        (out/'sample'/'small47').unlink()
        run('extract',arc,'--output',out,'--include','sample/small46','--include','sample/small47',
            '--on-conflict','skip')
        assert digest(out/'sample'/'small47')==digest(src/'small47')
        subset=root/f'subset{n}'
        run('extract',arc,'--output',subset,'--include','sample/한글')
        assert scan(subset/'sample'/'한글')==scan(src/'한글')
        assert not (subset/'sample'/'big0').exists()
    # Damage the first large piece. An independent selection needs only
    # its own history, while a selected copy still needs the shared piece.
    damaged=bytearray((root/'round20.ast').read_bytes())
    _,_,meta,_,_,_=struct.unpack_from('<6Q',damaged)
    first=struct.unpack_from('<Q',damaged,48+meta)[0]
    damaged[first+32]^=1
    (root/'selected.ast').write_bytes(damaged)
    run('test','selected.ast',ok=False)
    run('extract','selected.ast','--output','bad-piece','--include','sample/big0',ok=False)
    assert not (root/'bad-piece'/'sample'/'big0').exists()
    run('extract','selected.ast','--output','bad-copy','--include','sample/big1',ok=False)
    assert not (root/'bad-copy'/'sample'/'big1').exists()
    (root/'members.txt').write_text('sample/한글\nsample/small47\n',encoding='utf8')
    run('extract','selected.ast','--output','independent','--include-file','members.txt')
    chosen=root/'independent'/'sample'
    assert scan(chosen/'한글')==scan(src/'한글')
    assert digest(chosen/'small47')==digest(src/'small47')
    assert not (chosen/'big0').exists() and not (chosen/'small46').exists()
    # A difference in the first piece creates a temporary replacement. A
    # corrupt second piece must discard it and leave the old bytes intact.
    damaged=bytearray((root/'round20.ast').read_bytes())
    second=struct.unpack_from('<Q',damaged,48+meta+24)[0]
    damaged[second+32]^=1
    (root/'late.ast').write_bytes(damaged)
    old=chosen/'big0'
    old.write_bytes(bytes([data[0]^1])+data[1:])
    saved=(old.stat().st_ino,old.stat().st_mtime_ns,digest(old))
    for policy in ('skip','overwrite'):
        run('extract','late.ast','--output','independent','--threads','1','--include','sample/big0',
            '--changed-only','--on-conflict',policy,ok=policy=='skip')
        assert (old.stat().st_ino,old.stat().st_mtime_ns,digest(old))==saved
        assert not list(chosen.rglob('.fw3tmp-*'))
    run('test','late.ast',ok=False)
    # A selected tiny file may depend on the first record of its group.
    # Only the selected path should reach the filesystem.
    copies=root/'distant'
    copies.mkdir()
    for i in range(24):
        (copies/f'{i:02}.bin').write_bytes(b'prefix'+bytes([i%23])+b'123456789')
    run('compress',copies,'--output','distant.ast','--threads','8')
    packed=(root/'distant.ast').read_bytes()
    _,_,meta,count,_,_=struct.unpack_from('<6Q',packed)
    assert count==24
    off,n,raw,_=struct.unpack_from('<QIIQ',packed,48+meta+23*24)
    assert n==5 and raw==16 and packed[off:off+5]==bytes([129,0,0,0,0])
    run('extract','distant.ast','--output','only-last','--include','distant/23.bin')
    chosen_last=root/'only-last'/'distant'
    assert [p.name for p in chosen_last.iterdir()]==['23.bin']
    assert digest(chosen_last/'23.bin')==digest(copies/'00.bin')
    fields=root/'fields'
    fields.mkdir()
    similar=bytearray(bytes(range(250))*40)
    (fields/'a.bin').write_bytes(similar)
    similar[1234]^=1
    (fields/'b.bin').write_bytes(similar)
    run('compress',fields,'--output','fields.ast','--threads','8')
    packed=(root/'fields.ast').read_bytes()
    _,_,meta,count,_,_=struct.unpack_from('<6Q',packed)
    assert count==2
    off,n,raw,_=struct.unpack_from('<QIIQ',packed,48+meta+24)
    assert packed[off]==128 and n==50 and raw==len(similar)
    run('extract','fields.ast','--output','only-field','--include','fields/b.bin')
    chosen_field=root/'only-field'/'fields'
    assert [p.name for p in chosen_field.iterdir()]==['b.bin']
    assert (chosen_field/'b.bin').read_bytes()==similar
    cuts=root/'cuts'
    cuts.mkdir()
    longer=bytearray(bytes(range(251))*40)
    shorter=longer[:500]+longer[510:]
    twice=shorter.copy()
    twice[500]^=128
    twice[1000]^=128
    for name,blob in [('a',longer),('b',shorter),('c',twice)]:
        (cuts/(name+'.bin')).write_bytes(blob)
    run('compress',cuts,'--output','cuts.ast','--threads','8')
    packed=(root/'cuts.ast').read_bytes()
    _,_,meta,count,_,_=struct.unpack_from('<6Q',packed)
    assert count==3
    for i,expected in [(1,49),(2,60)]:
        off,n,raw,_=struct.unpack_from('<QIIQ',packed,48+meta+i*24)
        assert packed[off]==128 and n==expected and raw==len(shorter)
    run('extract','cuts.ast','--output','only-cut','--include','cuts/c.bin')
    chosen_cut=root/'only-cut'/'cuts'
    assert [p.name for p in chosen_cut.iterdir()]==['c.bin']
    assert (chosen_cut/'c.bin').read_bytes()==twice
    scattered=root/'scattered'
    scattered.mkdir()
    (scattered/'first.bin').write_bytes(longer)
    for i in range(1,23):
        (scattered/f'gap{i}.bin').write_bytes(bytes([i])*(len(longer)-i))
    edited=longer[:480]+longer[520:]
    (scattered/'last.bin').write_bytes(edited)
    run('compress',scattered,'--output','scattered.ast','--threads','8')
    packed=(root/'scattered.ast').read_bytes()
    _,_,meta,count,_,_=struct.unpack_from('<6Q',packed)
    assert count==24
    off,n,raw,_=struct.unpack_from('<QIIQ',packed,48+meta+23*24)
    assert packed[off]==128 and n==49 and raw==len(edited)
    assert int.from_bytes(packed[off+10:off+13],'little')==0
    assert int.from_bytes(packed[off+19:off+22],'little')==520
    run('extract','scattered.ast','--output','only-scattered','--include','scattered/last.bin')
    extracted=root/'only-scattered'/'scattered'
    assert [p.name for p in extracted.iterdir()]==['last.bin']
    assert (extracted/'last.bin').read_bytes()==edited
    replicas=root/'replicas'
    for v in range(4):
        folder=replicas/f'v{v}'
        folder.mkdir(parents=True)
        for i in range(48):
            blob=bytearray(random.Random(i).randbytes(4096))
            if i%2:blob[800]=v
            path=folder/f'{i:02}.bin'
            path.write_bytes(blob)
            os.utime(path,ns=(1704067200123456700+v*10000+i*100,)*2)
        if v%2:os.utime(folder,ns=(1704067200123456700+v*10000,)*2)
    run('compress',replicas,'--output','replicas.ast','--threads','8')
    assert (root/'replicas.ast').stat().st_size<240000
    run('extract','replicas.ast','--output','replicas-out','--threads','4')
    restored=root/'replicas-out'/'replicas'
    for folder in replicas.iterdir():
        assert folder.stat().st_mtime_ns==(restored/folder.name).stat().st_mtime_ns
    assert scan(replicas)==scan(restored)
    for p in replicas.rglob('*.bin'):assert digest(p)==digest(restored/p.relative_to(replicas))
    run('extract','replicas.ast','--output','one-copy','--include','replicas/v3/47.bin')
    single=root/'one-copy'/'replicas'/'v3'/'47.bin'
    assert list((root/'one-copy').rglob('*.bin'))==[single]
    assert digest(single)==digest(replicas/'v3'/'47.bin')
    # Same names across folders, but only siblings share content. The
    # planner must keep the original runs, including pre-read samples.
    local=root/'local-copies'
    for v in range(8):
        folder=local/f'v{v}'
        folder.mkdir(parents=True)
        blob=bytearray(random.Random(834+v).randbytes(4096))
        for i in range(24):
            blob[480]=i
            (folder/f'{i:02}.bin').write_bytes(blob)
    run('compress',local,'--output','local.ast','--threads','8')
    assert (root/'local.ast').stat().st_size<80000
    run('extract','local.ast','--output','local-out','--threads','8')
    for p in local.rglob('*.bin'):
        assert digest(p)==digest(root/'local-out'/p.relative_to(root))
    # The even leaves repeat across folders, the odd leaves within a
    # folder. Whole-run reordering loses one of those two histories.
    mixed=root/'mixed-copies'
    for v in range(8):
        folder=mixed/f'v{v}'
        folder.mkdir(parents=True)
        for i in range(48):
            blob=bytearray(random.Random(i if i%2==0 else 500+v).randbytes(4096))
            blob[480]=i
            path=folder/f'{i:02}.bin'
            path.write_bytes(blob)
            os.utime(path,ns=(1704067200123456700+v*10000+i*100,)*2)
        os.utime(folder,ns=(1704067200123456700+v*10000,)*2)
    run('compress',mixed,'--output','mixed.ast','--threads','8')
    assert (root/'mixed.ast').stat().st_size<200000
    run('extract','mixed.ast','--output','mixed-out','--threads','4')
    rebuilt=root/'mixed-out'/'mixed-copies'
    assert scan(mixed)==scan(rebuilt)
    for p in mixed.rglob('*.bin'):assert digest(p)==digest(rebuilt/p.relative_to(mixed))
    for leaf in ['08.bin','09.bin']:
        name='mixed-copies/v7/'+leaf
        run('extract','mixed.ast','--output','selected-'+leaf,'--include',name)
        selected=root/('selected-'+leaf)
        assert list(selected.rglob('*.bin'))==[selected/name]
        assert digest(selected/name)==digest(root/name)
    # The first two folders alone need 12 MiB, above the 8 MiB cache.
    # Exercise the sparse layout through disk input and selective restore.
    wide=root/'wide-copies'
    for v in range(4):
        folder=wide/f'v{v}'
        folder.mkdir(parents=True)
        for i in range(96):
            blob=bytearray(random.Random(i if i%2==0 else 200+v).randbytes(65536))
            blob[480]=i
            (folder/f'{i:03}.bin').write_bytes(blob)
    run('compress',wide,'--output','wide.ast','--threads','8')
    assert (root/'wide.ast').stat().st_size<5*1024*1024
    run('extract','wide.ast','--output','wide-out','--threads','4')
    for p in wide.rglob('*.bin'):
        assert digest(p)==digest(root/'wide-out'/p.relative_to(root))
    leaf='wide-copies/v3/094.bin'
    run('extract','wide.ast','--output','one-wide','--include',leaf)
    assert list((root/'one-wide').rglob('*.bin'))==[root/'one-wide'/leaf]
    assert digest(root/'one-wide'/leaf)==digest(root/leaf)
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
                # Stop on the first live file owned by this child. Traversing
                # all prior fixtures can outlast an entire compression job.
                target=root if cmd[0]=='compress' else root/'abort'/'sample'
                pattern=f'.fw3tmp-{proc.pid}-*'
                limit=time.monotonic()+12
                while proc.poll() is None and time.monotonic()<limit:
                    if next(target.glob(pattern),None) is not None:break
                else:raise AssertionError(('no live temporary file',cmd,proc.poll()))
                assert proc.poll() is None
                proc.kill()
                proc.wait(timeout=10)
            finally:
                if proc.poll() is None:proc.kill();proc.wait()
            run('cleanup-interrupted')
            leftovers=list(root.rglob('.fw3tmp-*'))
            assert not leftovers and not (root/'abort.ast').exists(),(cmd,leftovers,(root/'abort.ast').exists())
            assert scan(src)==before and digest(src/'big0')==digest(out/'sample'/'big0')
            run('test','round20.ast')
    print('Release AST round trips, listing, selection, conflicts, exclusions, corruption and recovery passed')
