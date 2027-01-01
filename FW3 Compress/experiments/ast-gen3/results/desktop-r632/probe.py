from pathlib import Path
exec(Path(__file__).with_name('sweep.py').read_text())
s=s.replace('for(int i=-1;','for(int i=0;')
s=s[:s.index('    puts("threads')]+'''    puts("raw,bytes,source,wire,kind,blocks,input,output,literals,parse,write");
'''+s[s.index('    for(int i=0;i<int(rounds)'):]
s=s[:s.index('        PROCESS_MEMORY_COUNTERS')]+r'''        auto f=(void(*)(void*))GetProcAddress(api.active.mod,"GetMeter632");need(f);
        uint64_t v[8][8]{};f(v);
        for(unsigned j=0;j<8;j++){
            printf("%zu,%zu,%016llx,%016llx,%u",x.size(),wire.size(),orig,hash(wire),j);
            for(unsigned i=0;i<6;i++)printf(",%llu",v[j][i]);
            puts("");
        }
'''+s[s.index('    }\n    return 0;\n}catch',s.index('        PROCESS_MEMORY_COUNTERS')):]
(dst/'probe.cpp').write_text(s)
