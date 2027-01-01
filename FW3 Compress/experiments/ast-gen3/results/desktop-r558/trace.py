from pathlib import Path
exec(Path(__file__).with_name('owned.py').read_text())
main=main.replace('for(int i=-1;', 'for(int i=0;')
s=main[:main.index('    puts("threads')]+'''    puts("raw,kind,bytes,d1,d2,d3,d4,d8,triples,nonzero,ordered");
'''+main[main.index('    for(int i=0;i<int(rounds)'):]
trace=(lab.parent/'desktop-r383/trace.py').read_text()
s=s[:s.index('        PROCESS_MEMORY_COUNTERS')]+trace[trace.index('        size_t pos=16'):trace.index('                Links b;')]+r'''                ++j;
                U counts[9]{},triples=0,nonzero=0,ordered=0;
                if(w[11]==Lanes){
                    auto off=z-v.size()/lanes::tile;
                    for(U a=0;a<v.size()/lanes::tile;++a)if(auto code=w[off+a]){
                        U stride=code-33;++counts[stride];
                        auto p=v.data()+a*lanes::tile;
                        U maxRun=0;
                        for(U phase=0;phase<3;phase++){
                            U hits=0;
                            for(U m=phase*4;m+16<=lanes::tile;m+=12){
                                U first=load(p+m),second=load(p+m+4),next=load(p+m+12);
                                hits+=second-first>0 && second-first<65536 && next-second<65536;
                            }
                            maxRun=std::max(maxRun,hits);
                        }
                        triples+=maxRun;
                        for(U m=4*stride;m<lanes::tile;m+=4){
                            auto d=load(p+m)-load(p+m-4*stride);
                            nonzero+=d!=0;ordered+=d<65536;
                        }
                    }
                }
                printf("%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",v.size(),U(w[11]),z,counts[1],counts[2],counts[3],counts[4],counts[8],triples,nonzero,ordered);
            }
        }
        need(cursor==x.size() && pos+8==wire.size());
'''+s[s.index('    }\n    return 0;\n}catch',s.index('        PROCESS_MEMORY_COUNTERS')):]
(dst/'trace.cpp').write_text(s)
