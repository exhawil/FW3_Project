from pathlib import Path
import sys
p=Path(sys.argv[1])
s=p.read_text()
s=s.replace('    Api decoder(argv[1]);','')
s=s.replace('    Pool<DuoBase> dp(workers,decoder);','''    Api d0(file0.c_str()),d1(file1.c_str());
    Pool<DuoBase> dp0(workers,d0),dp1(workers,d1);''')
s=s.replace('        auto& pool=arm?p1:p0;', '''        auto& pool=arm?p1:p0;
        auto& dp=arm?dp1:dp0;''')
assert 'dp0(' in s and 'auto& dp=' in s
p.write_bytes(s.encode())
