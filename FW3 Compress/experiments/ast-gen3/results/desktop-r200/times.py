import csv,sys,collections
from pathlib import Path
lab=Path(__file__).resolve().parent
fields='id size opened ready ver closed asked taken reopen check direct read finish elapsed'.split()
def rows(f):
    group=collections.defaultdict(list)
    for a,b,c,d,*rest in csv.reader(open(f)):
        assert len(rest)==len(fields)
        group[(a,b,c,d)].append(dict(zip(fields,map(int,rest))))
    assert len(group) in (16,32)
    return group
def report(f):
    print('panel round pass arm elapsed big_open_last big_read_last small_open_last small_first_request small_tail n_reopen sum_reopen sum_check sum_ver sum_close sum_open sum_wait sum_read')
    for key,rs in rows(f).items():
        assert len(rs)==1000 and sum(r['size'] for r in rs)==610000000
        large=[r for r in rs if r['size']>131072]
        small=[r for r in rs if r['size']<=131072]
        start=min(r['asked'] for r in small)
        end=max(r['finish'] for r in small)
        def ms(*xs):return ' '.join(f'{v/1000:.2f}' for v in xs)
        print(*key,ms(rs[0]['elapsed'],max(max(r['ready'],r['asked']+r['direct']) for r in large),max(r['finish'] for r in large),max(r['ready'] for r in small),start,end-start),sum(r['reopen']>0 for r in small),ms(*(sum(r[k] for r in small) for k in ['reopen','check','ver','closed']),sum(r['ready']-r['opened']+r['direct'] for r in small),sum(max(0,r['taken']-r['asked']) for r in small),sum(r['read'] for r in small)))
def details(f):
    print('panel round pass arm id bytes start ready asked taken direct read finish')
    for key,rs in rows(f).items():
        if key[2]=='fresh':
            for r in rs:
                if r['size']>131072 and (r['taken']-r['asked']>20000 or r['size']==max(x['size'] for x in rs)):
                    print(*key,*(r[k] for k in ('id','size','opened','ready','asked','taken','direct','read','finish')))
if __name__=='__main__':(details if len(sys.argv)>2 else report)(sys.argv[1])
