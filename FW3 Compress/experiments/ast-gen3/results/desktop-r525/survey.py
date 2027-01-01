from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
s=main.replace('for(int i=-1;','for(int i=0;')
s=s[:s.index('    puts("threads')]+'''    puts("raw,kind,wire,eligible,map,active,dense,one,two,four,eight");
'''+s[s.index('    for(int i=0;i<int(rounds)'):]
trace=(lab.parent/'desktop-r383/trace.py').read_text()
s=s[:s.index('        PROCESS_MEMORY_COUNTERS')]+trace[trace.index('        size_t pos=16'):trace.index('                Links b;')]+r'''                ++j;
                Bytes tmp(v.size());
                size_t len=v.size()>=262144 && !(v.size()&4095)?diffmap::compact(v,tmp.data()):0;
                U active=0,dense=0,hist[256]{};
                for(size_t h=0;h<len;){
                    auto a=load(tmp.data()+h);h+=4;
                    for(;a;a&=a-1){
                        ++active;
                        unsigned l=std::popcount(load(tmp.data()+h));h+=4;
                        dense+=l;
                        while(l--){int m=tmp[h++];++hist[std::min(m,256-m)];}
                    }
                }
                for(int q=1;q<256;++q)hist[q]+=hist[q-1];
                printf("%zu,%u,%u,%u,%zu,%u,%u,%u,%u,%u,%u\n",v.size(),U(w[11]),z,U(rgb::eligible(v)),len,active,dense,hist[1],hist[2],hist[4],hist[8]);
            }
        }
        need(cursor==x.size() && pos+8==wire.size());
'''+s[s.index('    }\n    return 0;\n}catch',s.index('        PROCESS_MEMORY_COUNTERS')):]
(dst/'survey.cpp').write_text(s)
