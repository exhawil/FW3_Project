from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1])
root=Path(__file__).resolve().parent
subprocess.run([sys.executable,str(root/'prepare.py'),str(out)],check=True)
p=out/'stream/stream.hpp'
s=p.read_text(encoding='utf8')
def change(a,b):
 global s
 assert s.count(a)==1,a
 s=s.replace(a,b)
change('template<bool regions=false>\n    void plan(Out data,Counts& stats)', '''template<bool regions=false,class T>
    void plan(std::span<T> data,Counts& stats)''')
change('jobs.back().disposable=v;', 'if constexpr(!std::is_const_v<T>)jobs.back().disposable=v;')
change('''        Out data;
        if constexpr(requires{src.readGroup''','''        constexpr bool resident=requires{src.borrow(n);};
        std::conditional_t<resident,View,Out> data;
        if constexpr(resident){
            data=src.borrow(n);
            need(data.size()==n);
        }else if constexpr(requires{src.readGroup''')
p.write_text(s,encoding='utf8')
