from pathlib import Path
import sys,shutil
src,work=map(Path,sys.argv[1:])
work.mkdir()
for name in ['*.hpp','bench.cpp']:
 for f in src.glob(name):shutil.copy(f,work)
file=work/'borrow.hpp'
s=file.read_text()
s=s.replace('struct Scout {','inline size_t stages[12]{};struct Scout {')
for i,pattern in enumerate(['U i=at(k,id)','U lane=((old','U j=at((old','if constexpr(witness){','if constexpr(!local){','end=i+after;']):
 assert s.count(pattern)==1
 s=s.replace(pattern,'++stages[%s];'%i+pattern)
s=s.replace('auto hash=bits*','stages[6]+=bits==key(p+i+1);auto hash=bits*').replace('compared+=before','stages[7]+=before+after; stages[8]+=len>=minimum; stages[9]+=len>=minimum?len:0;compared+=before')
file.write_text(s)

