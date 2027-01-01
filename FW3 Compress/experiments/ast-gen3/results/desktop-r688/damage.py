from pathlib import Path
exec(Path(__file__).with_name('auto.py').read_text())
sub('    U option=0,ranks=0;','''    U option=0,ranks=0;
    std::vector<const B*> hints;''')
sub('            mapped+=(tag==Duo || link) && wire.size()>header &&','''            if((tag==Duo || link) && wire.size()>header)hints.push_back(wire.data()+header);
            mapped+=(tag==Duo || link) && wire.size()>header &&''')
s=main[:main.index('    puts("threads,trial')]+r'''    decoder.option=1;
    auto verify=[&]{
        decoder.ranks=0;decoder.hints.clear();
        std::fill(result.begin(),result.end(),0xcd);
        auto c=resident::restore(wire,Out(result),decoder);
        need(decoder.ranks && x==result && c.jobs==stats.jobs && hash(x)==orig && hash(wire)==fingerprint);
    };
    verify();
    auto hints=decoder.hints;
    need(hints.size()>8);
    unsigned rejected=0,active=0;
    for(size_t i=0;i<8;i++){
        auto offset=hints[(hints.size()-1)*i/7]-wire.data();
        need(offset>=0 && size_t(offset)<wire.size());
        auto saved=data[offset];
        data[offset]=(saved==243 || saved==130)?151:243;
        decoder.ranks=0;decoder.hints.clear();
        bool ok=true;
        try{resident::restore(wire,Out(result),decoder);}catch(const std::runtime_error&){ok=false;}
        need(!ok);++rejected;active+=decoder.ranks!=0;
        data[offset]=saved;verify();
    }
    need(active==8);
    printf("threads,source,wire,passed,rejected,rankedFailures\n%u,%016llx,%016llx,9,%u,%u\n",width,orig,fingerprint,rejected,active);
'''+main[main.index('    return 0;\n}catch'):]
(dst/'damage.cpp').write_text(s)
