from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('route-run.hpp','bool history=false;','bool history=false;\n    U arm=0;')
main=main.replace('need(arm<=1);api.predict=api.word=api.fringe=true;api.history=arm!=0;', 'need(arm<=9);api.arm=arm;api.predict=api.word=api.fringe=api.history=true;')
main=main.replace('need(x==result && hash(x)==orig);','''need(x==result && hash(x)==orig);
        if(expected.empty())expected.assign(wire.begin(),wire.end());
        else need(expected.size()==wire.size() && !std::memcmp(expected.data(),wire.data(),wire.size()));''')
assert 'api.arm=arm;' in main and 'expected.assign' in main
