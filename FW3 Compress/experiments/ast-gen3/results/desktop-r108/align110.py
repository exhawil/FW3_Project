from pathlib import Path
import sys
src,dst=map(Path,sys.argv[1:3])
dst.mkdir()
def stage(file,old,new):
    s=(src/file).read_text(encoding='utf8')
    assert s.count(old)==1,old
    (dst/file).write_bytes(s.replace(old,new).encode())
(dst/'main.cpp').write_bytes((src/'main.cpp').read_bytes())
stage('stream.hpp','if(total>=n*3/4 && moved>=4*frame)','if(total>=n/4 && moved>=4*frame)')
