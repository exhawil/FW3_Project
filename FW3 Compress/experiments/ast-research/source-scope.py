"""Count nonblank lines in a fixed source sample. Not a provenance metric."""
from pathlib import Path
import csv
base=Path(__file__).resolve().parents[2]
def cpp(folder,names):
    return [base/'experiments'/folder/(name+'.cpp') for name in names.split()]
app=cpp('ast','ast anchor_avx2')+cpp('ast-scheduling','file tree placement')+[base/'AST/Gen2/src/ast/archive.cpp']
core=cpp('ast-engine','engine match avx2 sequence_bridge decode_dispatch gap_index prefix_pair compact_prefix vector_codes code_histogram encode_dispatch bits huffman_tree literal_bits')
dep=base/'build/_deps'
external=[dep/'engine_lz4-src/lib/lz4.c']
for name in ['common','compress','decompress']:
    folder=dep/'engine_zstd-src/lib'/name
    assert folder.is_dir()
    external.extend(sorted(folder.glob('*.c')))
for label,files in [('FW3 outer',app),('FW3 engine',core),('reference C',external)]:
    print(label,len(files),sum(bool(x.strip()) for p in files for x in p.read_bytes().splitlines()))
# Independent check of the retained production input ledger.
with (Path(__file__).parent/'results/1383.csv').open(encoding='utf-8-sig') as f:
    rows=list(csv.DictReader(f))
for s in sorted(set(r['set'] for r in rows))+['all']:
    part=[r for r in rows if s=='all' or r['set']==s]
    def take(g,k):
        return sum(int(r['bytes']) for r in part if int(r['group'])==g and int(r['route'])==k)
    n=sum(take(3,i) for i in range(5))
    assert n==(2440000000 if s=='all' else 610000000)
    independent=take(3,4)+take(0,0)
    print(s,independent,n,100*independent/n,100*independent/(n-take(3,0)) if n>take(3,0) else None,
          100*(independent+take(0,1))/n)
