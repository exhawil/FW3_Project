import sys
from pathlib import Path
p=Path(sys.argv[1])/'cmd-state.hpp'
s=p.read_text()
s=s.replace('#include "cmd-core.hpp"','#include "cmd-core.hpp"\n#include <cstdio>\n#include <cstdlib>')
a='        U head=0,at[K];B labels[M];'
assert s.count(a)==1
s=s.replace('namespace streamlab {', '''namespace streamlab {
struct Dump125 {
    std::FILE* f=std::fopen("models.tmp","wb");
    ~Dump125(){if(f && std::fclose(f))std::abort();}
};
inline std::FILE* captureFile(){static Dump125 once;return once.f;}
''',1)
s=s.replace(a,r'''        if constexpr(layout==4 && M==256){
            auto f=captureFile();
            if(!f)std::abort();
            uint16_t buf[54]{uint16_t(K)};
            for(U j=0;j<K;++j)buf[j+1]=uint16_t(count[j]);
            if(std::fwrite(buf,sizeof buf,1,f)!=1)std::abort();
        }
'''+a)
p.write_bytes(s.encode())
