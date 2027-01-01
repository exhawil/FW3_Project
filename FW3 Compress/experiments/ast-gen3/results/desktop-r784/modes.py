from pathlib import Path
import sys
exec(Path(__file__).with_name('prior.py').read_text())
root=Path(sys.argv[1]).resolve()
p=root/'cmd-native.cpp'
s=p.read_text()
at='extern "C" size_t commandRead('
assert s.count(at)==1
s=s.replace(at,'''static unsigned selection;
extern "C" __declspec(dllexport) void AstTrial(unsigned n){selection=n;}
'''+at)
key='    const auto produced=spanrun::Fast<CMD_SPAN>{}.finish(dst,cap,prior,lit,len,w.cmds,count);'
assert s.count(key)==1
s=s.replace(key,'''    size_t produced;
#define STEP784(id) case id:produced=spanrun::Fast<CMD_SPAN,id>{}.finish(dst,cap,prior,lit,len,w.cmds,count);break
    switch(selection){
        STEP784(1);STEP784(2);STEP784(3);STEP784(4);
        STEP784(5);STEP784(6);STEP784(7);STEP784(8);
        default:produced=spanrun::Fast<CMD_SPAN>{}.finish(dst,cap,prior,lit,len,w.cmds,count);break;
    }
#undef STEP784''')
p.write_text(s)
p=root/'range-rank.hpp'
s=p.read_text()
s=s.replace('template<U mode>struct Fast{','template<U mode,U variant=0>struct Fast{')
start=s.index('        auto out=dst;')
stop=s.index('    }\n    size_t finish',start)
def add(custom):
    p.write_text(s[:start]+'        if constexpr(variant){\n'+custom+'\n        }else{\n'+s[start:stop]+'        }\n'+s[stop:])
