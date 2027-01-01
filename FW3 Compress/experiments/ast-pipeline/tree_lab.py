"""Time a private local tree round trip once, then verify outside the timer."""
import concurrent.futures, csv, hashlib, json, os, struct, subprocess, sys, tempfile, time
from pathlib import Path

def scan(root):
    result={}
    def visit(folder,key):
        with os.scandir(folder) as children:
            for item in children:
                s=item.stat(follow_symlinks=False)
                if item.is_symlink() or getattr(s,'st_file_attributes',0)&1024:
                    raise ValueError('Unexpected link')
                name=os.path.join(key,item.name)
                isdir=item.is_dir(follow_symlinks=False)
                result[name]=(None if isdir else s.st_size,s.st_mtime_ns)
                if isdir:visit(item.path,name)
    visit(root,'')
    return result

def digest(path):
    with open(path,'rb') as f:return hashlib.file_digest(f,'sha256').digest()

def summarize(archive):
    # Read the fixed-size records only. No second decompression or path output.
    with archive.open('rb') as f:
        magic=struct.unpack('<Q',f.read(8))[0]
        if magic==0x3154454552545341:
            packed,count,_,_=struct.unpack('<4Q',f.read(32))
        elif magic in (0x0001545341335746,0x0002545341335746):
            _,packed,count,_,_=struct.unpack('<5Q',f.read(40))
        else:raise ValueError('Unknown study format')
        if count>1000000:raise ValueError('Invalid record count')
        f.seek(packed,1)
        table=f.read(24*count)
    if len(table)!=24*count:raise ValueError('Short index')
    buckets={limit:[0,0,0] for limit in [4096,65536,1048576,8388608]}
    seen=set()
    for pos,stored,raw,_ in struct.iter_unpack('<QIIQ',table):
        bucket=next(v for k,v in buckets.items() if raw<=k)
        bucket[0]+=1
        bucket[1]+=raw
        if pos not in seen:bucket[2]+=stored
        seen.add(pos)
    print('record upper bound -> count, raw, stored',buckets,flush=True)

def run(exe,source,log,workers,manifest=None,codec='ast'):
    if codec not in ('ast','zip','ast-release'):raise ValueError('Unknown codec')
    exe=Path(exe).resolve(strict=True)
    source=Path(source).resolve(strict=True)
    log=Path(log).absolute()
    if log.is_relative_to(source) or log.exists():raise ValueError('Use a fresh external log')
    before=scan(source)
    files=[k for k,v in before.items() if v[0] is not None]
    if manifest:
        sizes,dirs=json.loads(Path(manifest).read_text(encoding='utf8'))
        if sizes!={k:before[k][0] for k in files} or set(dirs)!={k for k,v in before.items() if v[0] is None}:
            raise ValueError('Reference input changed')
    total=sum(before[k][0] for k in files)
    print('input',len(files),len(before)-len(files),total,flush=True)
    with log.open('x',newline='',encoding='utf8') as f,tempfile.TemporaryDirectory(dir=log.parent) as folder:
        work=Path(folder)
        report=csv.writer(f)
        report.writerow(['stage','workers','seconds','bytes','files','directories','exe_sha256','content_fingerprint'])
        key=digest(exe).hex()
        archive=work/('bundle.'+codec.split('-')[0])
        restored=work/'ast-out'
        inputs=sorted(source.iterdir(),key=lambda p:p.name.lower())
        folder_input=codec=='ast-release' and sum(len(str(p))+3 for p in inputs)>30000
        for mode in ['pack','unpack']:
            args=[exe,mode,str(workers)]
            if mode=='pack':args.append(source)
            if codec!='ast':
                if mode=='pack':
                    args=[exe,'compress',*([source] if folder_input else inputs),'--output',archive,'--threads',str(workers)]
                else:
                    args=[exe,'extract',archive,'--output',restored,'--threads',str(workers),'--on-conflict','fail']
            t=time.perf_counter()
            subprocess.run(args,cwd=work,check=True,stdout=subprocess.DEVNULL if codec!='ast' else None)
            elapsed=time.perf_counter()-t
            size=archive.stat().st_size
            report.writerow([mode,workers,round(elapsed,6),size,len(files),len(before)-len(files),key,''])
            f.flush()
            print(mode,round(elapsed,6),size,flush=True)
        if codec!='zip':summarize(archive)
        if folder_input:
            restored=restored/source.name
        elif codec!='ast' and [p.name for p in restored.iterdir()]==[archive.stem] and len(inputs)>1:
            restored=restored/archive.stem
        after=scan(restored)
        missing=before.keys()-after.keys()
        extra=after.keys()-before.keys()
        changed=[k for k in before.keys() & after.keys() if after[k][0]!=before[k][0]]
        if missing or extra or changed:
            print('missing',len(missing),'extra',len(extra),'changed',len(changed),flush=True)
            print('missing files',sum(before[k][0]!=None for k in missing),
                  'extra files',sum(after[k][0]!=None for k in extra),flush=True)
            if codec!='zip' or changed or any(before[k][0]!=None for k in missing) or any(after[k][0]!=None for k in extra):
                raise ValueError('Path, kind or size mismatch')
        time_errors=[abs(before[k][1]-after[k][1]) for k in before.keys() & after.keys() if before[k][1]!=after[k][1]]
        if time_errors and codec!='zip':raise ValueError('Time mismatch')
        print('mtime mismatches files',sum(before[k][1]!=after[k][1] for k in files),
              'total',len(time_errors),'max_ns',max(time_errors,default=0),flush=True)
        def check(chunk):
            h=hashlib.sha256()
            for name in chunk:
                a=digest(source/name)
                if a!=digest(restored/name):raise ValueError('SHA256 mismatch')
                h.update(name.encode('utf8')+b'\0'+a)
            return h.digest()
        ordered=sorted(files)
        groups=[ordered[i:i+96] for i in range(0,len(files),96)]
        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
            fingerprint=hashlib.sha256(b''.join(pool.map(check,groups))).hexdigest()
        if scan(source)!=before:raise ValueError('Source changed')
        report.writerow(['verified-files' if missing or extra else 'verified',workers,'',total,len(files),len(before)-len(files),key,fingerprint])
        print('verified file paths, sizes and SHA256',len(files),fingerprint,flush=True)
        if missing or extra:raise ValueError('Directory inventory mismatch')

if __name__=='__main__':
    run(*sys.argv[1:])

