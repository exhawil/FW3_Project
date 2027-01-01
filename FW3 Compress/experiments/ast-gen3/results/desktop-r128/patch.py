from pathlib import Path
import sys,shutil
p=Path(sys.argv[1])
trial=sys.argv[2]
base=Path(__file__).parent
shutil.copyfile(base/'dist128.hpp',p/'dist128.hpp')
f=p/'cmd-state.hpp'
s=f.read_text()
s=s.replace('#include "stripe.hpp"','#include "stripe.hpp"\n#include "dist128.hpp"')
i=s.index('        U total=0,top=0;')
j=s.index('        if(!total)',i)
s=s[:i]+'''        U total,top;
        dist128::scan<K>(count,total,top);
'''+s[j:]
if trial=='fit129':
    s=s.replace('        U sum=channel::normalize<K>(count,total);','''        U copy[K];
        std::copy_n(count,K,copy);
        U sum=channel::normalize<K>(count,total);
        if(sum>M)sum=dist128::reweight<K>(count,copy,total,512-sum);''')
elif trial!='scan130':raise ValueError(trial)
f.write_bytes(s.encode())
