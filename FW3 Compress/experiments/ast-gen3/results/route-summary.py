import csv,sys
from pathlib import Path
from statistics import median
fingerprints={}
for p in sorted(Path(sys.argv[1]).glob('*.csv')):
    data=list(csv.DictReader(p.open()))
    assert len(data)==21 and len({r['source'] for r in data})==1
    times={}
    name,width=p.stem.rsplit('-',1)
    arms='034' if any(r['policy']=='4' for r in data) else '012'
    for arm in arms:
        rows=[r for r in data if r['policy']==arm]
        assert list(map(lambda r:int(r['trial']),rows))==list(range(-1,6))
        assert all(r['threads']==width for r in rows)
        keys={tuple(r[k] for k in ('source','wire','raw','bytes','links','parts')) for r in rows}
        assert len(keys)==1
        value=keys.pop()
        assert fingerprints.setdefault((name,arm),value)==value
        if arm=='0' and name[:2].isdigit():
            ref=Path(sys.argv[2])/p.name
            prev=next(csv.DictReader(ref.open()))
            assert value==tuple(prev[k] for k in ('source','wire','raw','bytes','links','parts'))
        times[arm]={key:[float(r[key+'_ms']) for r in rows[1:]] for key in ['pack','unpack']}
    print(p.stem, fingerprints[name,'0'][3],end=' ')
    if arms=='034':assert fingerprints[name,'3']==fingerprints[name,'0']
    for arm in arms:
        print(' |',int(fingerprints[name,arm][3])-int(fingerprints[name,'0'][3]),end=' ')
        for key in ('pack','unpack'):
            t=times[arm][key]
            base=times['0'][key]
            print('%.2f'%median(t),end=' ')
            if arm!='0':
                print('%+.2f%%'%(100*median(a/b-1 for a,b in zip(t,base))),end=' ')
    print('same' if fingerprints[name,arms[1]]==fingerprints[name,arms[2]] else 'different')
