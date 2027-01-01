from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
main=main[:main.index('    puts("threads')]+r'''    auto counted=resident::restore(wire,Out(result),decoder);
    need(x==result && hash(wire)==fingerprint && counted.jobs==stats.jobs && hash(x)==orig);
    auto read=(unsigned long long(*)(unsigned))GetProcAddress(reader.active.mod,"getProfile");
    need(read);puts("id,value,raw,bytes,source,wire");
    for(unsigned i=0;i<1024;++i)printf("%u,%llu,%zu,%zu,%016llx,%016llx\n",i,read(i),x.size(),wire.size(),orig,fingerprint);
'''+main[main.index('    return 0;\n}catch'):]
(dst/'histogram.cpp').write_text(main)
