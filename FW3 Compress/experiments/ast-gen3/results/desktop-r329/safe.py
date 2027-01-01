from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'final.py').read_text())
script=(lab/'safety.py').read_text()
exec(script[script.index('# Reuse'):])
s=(dst/'safety.cpp').read_text()
s=s.replace('            if(n&1)', '''            // One repeated sample for the final selector. Keep high exceptions intact.
            std::memcpy(x.data()+24,x.data()+16,8);
            if(n&1)''')
(dst/'safe.cpp').write_text(s)
