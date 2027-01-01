"""Compile-time inventory of the six modified TU inputs, not a measure of invention."""
from pathlib import Path
from collections import defaultdict
import csv,re,subprocess,sys
scratch,lib,clang=map(Path,sys.argv[1:])
src=Path(__file__).resolve().parent
units=['duo-enc.c','duo-dec.c','duo-dispatch.c','duo-pair.cpp','duo-gate.cpp','cmd-native.cpp']
flags=['--target=x86_64-pc-windows-msvc','/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw','/DLAB_SEGMENTS','/DLAB_WALK','/DWALK_FIXED=654','/I.',f'/I{src}',f'/I{lib}','/E']
cpp=['/std:c++20','/EHsc','/DNOMINMAX','/DSEALED_GATE','/DFUSED_GATE','/DSTREAM_GATE','/DSHORT_PARSER=573',f'/I{src}/../../build/_deps/engine_xxhash-src']
c=[f'/I{lib}/compress',f'/I{lib}/decompress']
seen=defaultdict(set)
for unit in units:
    pp=subprocess.run([clang,*flags,*(c if unit.endswith('.c') else cpp),unit],cwd=scratch,stdout=subprocess.PIPE,check=True)
    key=None
    line=0
    for text in pp.stdout.decode('utf8','replace').splitlines():
        marker=re.match(r'^#(?:line)?\s+(\d+)\s+"([^"]+)"',text)
        if marker:
            line=int(marker[1])
            key=None
            name=marker[2]
            if name.startswith('<'):continue
            path=(scratch/name).resolve()
            if path.parent==scratch:
                kind='mixed' if path.name in units[:2] else 'bridge' if path.name=='codecs.h' else 'lab'
                key=(kind,path.name)
            elif path.is_relative_to(src):key=('lab',path.relative_to(src).as_posix())
            elif path.is_relative_to(lib):key=('zstd',path.relative_to(lib).as_posix())
            elif path.is_relative_to(src.parents[1]):key=('other',path.name)
            continue
        if key and text.strip() and not text.lstrip().startswith('#'):seen[key].add(line)
        line+=1
assert all(any(k[1]==u for k in seen) for u in units)
out=csv.writer(sys.stdout,lineterminator='\n')
out.writerow(['origin','file','lines'])
for key,lines in sorted(seen.items()):out.writerow([*key,len(lines)])
