from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
mark='                            io::dispatch(parts.size(),std::min(depth,workers),1,24,[&]{'
assert s.count(mark)==1
s=s.replace('#include <future>','#include <future>\n#include <cstdio>')
s=s.replace(mark,'''                            std::fprintf(stderr,"suffix=%zu bytes=%zu\\n",parts.size(),tailBytes);
                            std::fflush(stderr);
'''+mark)
p.write_text(s)
