from pathlib import Path
import sys,shutil
p=Path(sys.argv[1])
base=Path(__file__).parent
def edit(file,a,b):
    f=p/file
    s=f.read_text()
    assert s.count(a)==1,a
    f.write_bytes(s.replace(a,b).encode())
def stripe():
    shutil.copyfile(base/'stripe.hpp',p/'stripe.hpp')
    edit('cmd-state.hpp','#include "cmd-core.hpp"','#include "cmd-core.hpp"\n#include "stripe.hpp"')
    edit('cmd-state.hpp','uint16_t index[M];','uint16_t index[M+15];')
    edit('cmd-weave.hpp','uint16_t states[6*M];','uint16_t states[6*M+15];')
    edit('cmd-state.hpp','U head=0,at[K];B labels[M];','U head=0;')
    f=p/'cmd-state.hpp'
    s=f.read_text()
    a=s.index('            at[i]=head;')
    b=s.index('#ifdef CMD_PEAK',a)
    s=s[:a]+'''            static_assert(M==256 && layout==4 && !mapOrder);
            stripe::emit((flat?states:enc.index)+head,head,f);
            head+=f;
        }
'''+s[b:]
    f.write_bytes(s.encode())
if sys.argv[2]=='stripe126':
    stripe()
elif sys.argv[2]=='vector127':
    stripe()
    edit('cmd-state.hpp','#include "stripe.hpp"','#include "stripe.hpp"\n#define CHANNEL_VEC 1')
else:
    raise ValueError(sys.argv[2])
