from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'meter.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
s=s.replace('#include <chrono>','#include <chrono>\n#include <array>\n#include <thread>')
old='                io::dispatch(count,workers,1,24,[&]{'
assert s.count(old)==1
s=s.replace(old,'''                std::array<unsigned short,1024> order;
                size_t head=0;
                for(size_t j=0;j<count;++j)
                    if(!tree.entries[base+j].directory && tree.entries[base+j].size>131072)order[head++]=static_cast<unsigned short>(j);
                auto n=head;
                for(size_t j=0;j<count;++j)
                    if(tree.entries[base+j].directory || tree.entries[base+j].size<=131072)order[n++]=static_cast<unsigned short>(j);
                if(arm==201)std::reverse(order.begin(),order.begin()+head);
                auto deadline=Clock::now()+std::chrono::milliseconds(arm==202?28:90);
                std::atomic<size_t> active{head};
'''+old)
old='''                    return [&](size_t index){
                        auto id=base+index;'''
assert s.count(old)==1
s=s.replace(old,'''                    return [&](size_t ticket){
                        struct Done {
                            std::atomic<size_t>* count;
                            ~Done(){if(count)count->fetch_sub(1);}
                        } done{ticket<head?&active:nullptr};
                        if(compact && arm>=202 && ticket>=head)
                            while(active.load() && Clock::now()<deadline && !w.stop.load())
                                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        auto index=arm==199?ticket:order[ticket];
                        auto id=base+index;''')
p.write_text(s)
