from pathlib import Path
exec(Path(__file__).with_name('observe.py').read_text())
s=(dst/'schedule.hpp').read_text()
p=s[s.index('    static size_t sequences('):s.index('    void orderSeq(')]
q=p
for i in range(p.count('return 0;')):q=q.replace('return 0;',f'return {900000000+i};',1)
q=q.replace('if(load(s.data())!=0xfd2fb528u)return 900000002;', 'if(load(s.data())!=0xfd2fb528u)return 900000002;')
sub(p,q)
(dst/'reason.cpp').write_text((dst/'observe.cpp').read_text())
