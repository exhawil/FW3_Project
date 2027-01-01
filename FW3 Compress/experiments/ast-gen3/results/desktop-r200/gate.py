from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
mark='                                file->close();'
assert s.count(mark)==1
s=s.replace('#include <future>','#include <future>\n#include <cstdio>')
s=s.replace(mark,mark+'''
                                static std::atomic<bool> tested{};
                                if(slot.version.size && !tested.exchange(true)){
                                    auto name=source(id).get().filename().string();
                                    std::fprintf(stderr,"closed=%s\\n",name.c_str());
                                    std::fflush(stderr);
                                    require(std::fgetc(stdin)=='G');
                                }''')
p.write_text(s)
