from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'slab.py').read_text())
patch('stream.hpp','struct Batch {','''inline U rankTrial,lanesAvailable;
inline size_t quota(View x,U width,U variant){
    if(!variant || width<2 || x.size()<frame || !words::choose(x))return frame;
    size_t grain=128u<<10;
    size_t minJob=variant==1?(2u<<20):variant==2?(1u<<20):variant==3?(512u<<10):(1u<<20);
    auto target=std::min<size_t>(width*(variant==4?2:1),x.size()/minJob);
    if(variant==5)target=width*3/4;
    if(variant==6)target=width*3/2;
    target=std::min<size_t>(target,slots);
    auto tasks=std::max<size_t>(target,(x.size()+frame-1)/frame);
    return std::min(frame,((x.size()-1)/tasks/grain+1)*grain);
}
struct Batch {''')
patch('stream.hpp','        size_t parent=0,forced=0;','        auto maximum=quota(data,lanesAvailable,rankTrial);\n        size_t parent=0,forced=0;')
patch('stream.hpp','            if(fresh)parent=std::min(data.size(),frame);','            if(fresh)parent=std::min(data.size(),maximum);')
patch('stream.hpp','count+1+(data.size()-parent+frame-1)/frame<slots','count+1+(data.size()-parent+maximum-1)/maximum<slots')
s=(dst/'slab.cpp').read_text().replace('need(arm<=4);api.predict=true;api.word=arm;', 'need(arm<=6);api.predict=true;api.word=arm?3:0;rankTrial=arm;lanesAvailable=width;')
(dst/'balanced.cpp').write_text(s)
