from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'forward.py').read_text())
patch('stream.hpp','inline size_t quota(View x,U width){','''inline unsigned trial;
inline size_t quota(View x,U width){''')
patch('stream.hpp','size_t target=std::min<size_t>({2*width,x.size()/(1u<<20),slots});','''size_t scale=trial>1?22-trial:20;
    size_t target=std::min<size_t>({(scale*width+5)/10,x.size()/(1u<<20),slots});''')
s=(dst/'forward.cpp').read_text().replace('need(arm<=5);api.predict=api.word=true;api.trial=reader.trial=arm;', 'need(arm<=7);api.predict=api.word=true;trial=arm;api.trial=reader.trial=arm?3:0;')
(dst/'wave.cpp').write_text(s)
