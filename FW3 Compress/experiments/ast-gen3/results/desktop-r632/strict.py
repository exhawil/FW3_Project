from pathlib import Path
exec(Path(__file__).with_name('compare.py').read_text())
s=main.replace('puts("threads,trial','Bytes reference;\n    puts("threads,trial')
assert 'Bytes reference;' in s
s=s.replace('need(x==result && hash(x)==orig);','''need(x==result && hash(x)==orig);
        if(reference.empty())reference.assign(wire.begin(),wire.end());
        need(wire.size()==reference.size() && !std::memcmp(wire.data(),reference.data(),wire.size()));''')
assert 'reference.assign' in s
(dst/'strict.cpp').write_text(s)
