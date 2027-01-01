import csv,sys
from pathlib import Path
directory=Path(sys.argv[1])
for p in directory.glob("counts-*.csv"):
    with p.open() as f: rows=list(csv.reader(f))
    if rows[0][0]!='policy':continue
    data=[r[3:] for r in rows[1:]]
    assert len(data)==24 and all(len(row)==8 for row in data)
    out=[]
    if directory.name=='profile':
        fields=['frames compact_input_bytes compact_ns model_ns select_ns follow_ns finalize_ns lookup_ns',
            'sections literal_bytes section_ns scan_ns tree_ns header_ns plan_ns emit_ns',
            'tokens plans plan_tokens prefixes streams encoded_tokens reserved0 reserved1']
        out=[['name','value']]
        for labels,row in zip(fields,data):
            out.extend(zip(labels.split(),row))
        n=3
    else:
        n={'mix':11,'groups':17}[directory.name]
        out=[['method','sections','bytes','ns','tokens','large_sections','large_bytes','large_ns','large_tokens']]
        out.extend([str(i),*row] for i,row in enumerate(data[:n]))
    assert not any(int(x) for r in data[n:] for x in r)
    with p.open('w',newline='') as f:csv.writer(f,lineterminator='\n').writerows(out)
