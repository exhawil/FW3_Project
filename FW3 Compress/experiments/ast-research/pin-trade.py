"""Aggregate net differences in command count, Wide input and packet size."""
from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1])
print('run mode deltaBytes deltaCommands deltaWideInput bytesSavedPerAddedCommand slotPct encoderPct commandPct decoderPct')
for i in (1849,1857,1859):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        raw=[{k:int(v) for k,v in row.items()} for row in csv.DictReader(f)]
    inputs={r['frame'] for r in raw if r['changed']}
    assert len(inputs)==94
    data={(r['frame'],r['mode'],r['pass']):r for r in raw}
    assert len(raw)==len(data)==3504
    def total(m,k):
        return sum(median(data[f,m,t][k] for t in range(3)) for f in inputs)
    for m in range(1,8):
        size,count,wide=[total(m,k)-total(0,k) for k in ('packed','commands','residual')]
        print(i,m,size,count,wide,round(-size/count,3) if count else None,
              *[round(100*(total(m,k)/total(0,k)-1),3) for k in ('slot','ns','command','decode')])
