from pathlib import Path
import sys,shutil
base=Path(__file__).parent
p=Path(sys.argv[1])
shutil.copyfile(base/'suffix.hpp',p/'suffix.hpp')
f=p/'phrase.hpp'
s=f.read_text()
a='U c=U(std::max_element(row,row+256)-row);'
assert s.count(a)==1
s=s.replace(a,'U c=choice::best(row);')
f.write_bytes(('#include "suffix.hpp"\n'+s).encode())
