from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'final.py').read_text())
patch('stream.hpp','''    size_t width=budget.width*2;
    if(budget.adaptive && fringe::repeated(x))
        width=(budget.width*9+2)/5;
    constexpr size_t unit=128u<<10;
    size_t target=std::min<size_t>({width,x.size()/(1u<<20),slots});
    return std::min(frame,((x.size()-1)/target/unit+1)*unit);''','''    constexpr size_t unit=128u<<10;
    auto cap=[&](size_t width){
        size_t target=std::min<size_t>({width,x.size()/(1u<<20),slots});
        return std::min(frame,((x.size()-1)/target/unit+1)*unit);
    };
    size_t lanes=2*size_t(budget.width);
    auto standard=cap(lanes);
    // Preserve two full waves when the final job is within one
    // quantum of its peers. Coarsen only an already uneven queue.
    if(!budget.adaptive || lanes>slots || x.size()+unit>=lanes*standard || !fringe::repeated(x))
        return standard;
    return cap((budget.width*9+2)/5);''')
(dst/'waves.cpp').write_text((dst/'final.cpp').read_text())
