from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'slab.py').read_text())
patch('stream.hpp','struct Batch {','inline unsigned queueMode;\nstruct Batch {')
patch('stream.hpp','            if(fresh)parent=std::min(data.size(),frame);','''            if(fresh){
                parent=std::min(data.size(),frame);
                if(queueMode>=2 && parent>=(1u<<20)){
                    size_t chunk=size_t(22-queueMode*3)<<18;
                    if(queueMode==2)chunk=3u<<20;
                    if(queueMode==3)chunk=5u<<19;
                    if(queueMode==4)chunk=2u<<20;
                    if(queueMode==5)chunk=3u<<19;
                    if(queueMode==6)chunk=1u<<20;
                    if(chunk<parent && count+1+(data.size()-chunk+frame-1)/frame<=slots &&
                        words::choose(data.first(parent)))parent=chunk;
                }
            }''')
s=(dst/'slab.cpp').read_text().replace('need(arm<=4);api.predict=true;api.word=arm;', 'need(arm<=6);api.predict=true;api.word=arm?3:0;queueMode=arm;')
(dst/'queue.cpp').write_text(s)
