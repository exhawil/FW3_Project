from pathlib import Path
exec(Path(__file__).with_name('past.py').read_text())
s=main
s=s.replace('    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','''    puts("arm,group,job,size,kind,weight,spread,structured,ascii,old,bytes,count,copied,maxlen,first,last");''')
s=s.replace('for(int i=-1;', 'for(int i=0;')
s=s[:s.index('        PROCESS_MEMORY_COUNTERS')] + '''        size_t pos=16,cursor=0;
        for(U group=0;cursor<x.size();group++){
            U n=load(wire.data()+pos);auto codes=wire.subspan(pos+4,4*n);pos+=12+4*n;
            size_t sizes[48]{};U j=0;
            for(U k=0;k<n;k++){
                auto z=load(codes.data()+4*k);
                if(z&alias){cursor+=sizes[z^alias];continue;}
                auto w=wire.subspan(pos,z);pos+=z;
                auto v=View(x).subspan(cursor,load(w.data()+4));sizes[j]=v.size();cursor+=v.size();
                Links b;
                if(pastKind(w[11]) || linkedKind(w[11]))b=parseLinks(w,v.size());
                U longest=0;
                for(U h=0;h<b.count;h++)longest=std::max(longest,b.spans[h].length);
                U ascii=0;
                if(v.size()>=1024)for(U a=0;a<8;a++)for(auto b:v.subspan((v.size()-128)*a/7,128))ascii+=b<128;
                printf("%u,%u,%u,%zu,%u,%zu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\\\n",arm,group,j++,v.size(),U(w[11]),weight(v)/v.size(),v.size()>=4096?spread(v):0,Scout::structured(v),ascii,linkedKind(w[11]),z,b.count,b.length,longest,b.count?b.spans[0].dst:0,b.count?b.spans[b.count-1].src:0);
            }
        }
        need(cursor==x.size() && pos+8==wire.size());
''' +s[s.index('    }\n    return 0;\n}catch',s.index('        PROCESS_MEMORY_COUNTERS')):]
(dst/'trace.cpp').write_text(s)
