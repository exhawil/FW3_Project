from pathlib import Path
exec(Path(__file__).with_name('command.py').read_text())
sub('            cost[i]=bytes+n+map*2+seq*64+wire.size();',r'''            cost[i]=bytes+n+map*2+seq*64+wire.size();
            printf("%u,%zu,%u,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",option,i,U(tag),bytes,n,map,seq,wire.size(),height[i],cost[i]);''')
s=(dst/'command.cpp').read_text()
s=s.replace('    puts("threads,trial,arm,raw,bytes,pack,restore,peak,source,wire,jobs,links,saved,depth");','    puts("opt,i,tag,bytes,residual,map,seq,z,height,cost");')
s=s[:s.index('        PROCESS_MEMORY_COUNTERS')]+'''    }
'''+s[s.index('    return 0;\n}catch'):]
(dst/'counts.cpp').write_text(s)
