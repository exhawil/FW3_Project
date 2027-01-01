"""Validate all timed and untimed trials before aggregating."""
import csv
from pathlib import Path
from statistics import median
import sys

root = Path(sys.argv[1])
for workers, name in ((1, 'one.csv'), (20, 'multi.csv')):
    def load(path):
        with path.open(encoding='utf-8-sig') as f:
            return list(csv.DictReader(f))
    control = {r['set']: int(r['bytes']) for r in load(root.parent/'1116'/name)
               if r['mode'] == '214'}
    rows = load(root/name)
    assert len(rows) == 10
    for group in ('01-easy', '02-medium'):
        group_rows = [r for r in rows if r['set'] == group]
        assert sorted(int(r['trial']) for r in group_rows) == list(range(-1,4))
        for r in group_rows:
            assert int(r['workers']) == workers and r['mode'] == '214'
            assert int(r['bytes']) == control[group]
            assert float(r['enc_sum']) >= sum(float(r[k]) for k in ('parse','entropy','init','hash_in'))
            assert float(r['entropy']) >= float(r['literals']) + float(r['seq_bits'])
            assert float(r['dec_sum']) > float(r['hash_out']) > 0
        samples = [r for r in group_rows if int(r['trial']) >= 0]
        def mid(key):
            return median(float(r[key]) for r in samples)
        print(workers, group, 'wall ms', round(mid('enc_ms'),2), round(mid('dec_ms'),2))
        for key in ('parse','entropy','literals','seq_bits','init','hash_in','hash_out'):
            base = 'dec_sum' if key == 'hash_out' else 'enc_sum'
            share = median(100 * float(r[key])/float(r[base]) for r in samples)
            print(key, round(mid(key),2), round(share,2), '%')
