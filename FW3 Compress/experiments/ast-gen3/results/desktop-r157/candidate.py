from pathlib import Path
import sys,subprocess
lab=Path(__file__).resolve().parent
out=Path(sys.argv[1])
subprocess.run([sys.executable,'-X','utf8',str(lab/'confirm.py'),str(out)],check=True)
path=out/'archive.cpp'
s=path.read_text()
s=s[:s.index('    using Clock=')]+s[s.index('    constexpr U group='):]
s=s.replace('#include <chrono>\n#include <cstdio>\n','')
s=s.replace('arm>=163 && ahead.size()>=64','workers>=8 && ahead.size()>=128').replace('start>last && last &&','start>last && last>=group*2 &&')
s=s.replace('std::min(lanes,std::max(2u,workers-2)),1,16','std::min(4u,workers/2),1,4')
s=s.replace('if(arm>=160 && peek)','if(peek)')
s=s.replace('opening.get();joined=us();','opening.get();')
s=s[:s.index('    auto done=us();')]+s[s.index('    if(extraction && extraction->finish)'):]
s='\n'.join(line for line in s.splitlines() if not any(t in line for t in ('launched=us','opened.fetch_add','finished=us','auto when=us','initial=when','scatterTime+=')))+'\n'
assert 'arm' not in s and 'us()' not in s and 'trace.csv' not in s
path.write_text(s)
path=out/'ast_commands.h'
s=path.read_text()
s=s[:s.index('        if(size>=(16ull')]+s[s.index('    }\n    void closeExisting'):]
assert 'AST_TRIAL' not in s
path.write_text(s)
