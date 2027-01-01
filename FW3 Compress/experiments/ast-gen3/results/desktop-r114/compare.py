import csv
from pathlib import Path
p=Path(__file__).parent/'replay'
for panel in ['01-easy','02-medium']:
    for name in ['base','extra']:
        label=panel+'-'+name+'.csv'
        with (p/label).open() as f:a,b=list(csv.DictReader(f))
        assert (a['source'],a['wire'],a['bytes'])==(b['source'],b['wire'],b['bytes'])
        with (p/('counts-'+label)).open() as f:rows=list(csv.reader(f))[1:]
        assert len(rows)==24
        header=list(map(int,rows[3][3:]))
        assert header[-1]==0
        print(label,header[:3],a['bytes'])
        for i,row in enumerate(rows[4:21]):
            blocks,cmd,base,size,win,loss,saved,cost=map(int,row[3:])
            assert [blocks,cmd,base]==header[:3] and saved-cost==base-size and win+loss<=blocks
            assert i or (not win and not loss)
            print(i,base-size,win,loss,saved,cost)
