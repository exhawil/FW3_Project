from pathlib import Path
exec(Path(__file__).with_name('selected.py').read_text())
main=main.replace('need(arm<=1);team.parallelScout=arm!=0;api.predict=api.word=api.fringe=api.history=true;',
                  'need(arm<=2);team.parallelScout=arm==2;api.predict=api.word=api.fringe=true;api.history=arm!=0;')
main=main.replace('        if(expected.empty())expected.assign(wire.begin(),wire.end());\n        else need(expected.size()==wire.size() && !std::memcmp(expected.data(),wire.data(),wire.size()));','')
assert 'api.history=arm!=0' in main and 'expected.assign' not in main
(dst/'three.cpp').write_text(main)
