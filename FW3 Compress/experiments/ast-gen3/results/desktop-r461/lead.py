from pathlib import Path
exec(Path(__file__).with_name('side.py').read_text())
patch('window.hpp','U variant=pool.variant;', 'U variant=ranked && src.left()>2*groupBytes?pool.variant:0;')
patch('window.hpp','if(variant==6)std::reverse(spare->next.begin(),spare->next.end());','''if(variant==3 || variant==4)std::reverse(spare->next.begin(),spare->next.end());
                if(variant>=5)std::stable_sort(spare->next.begin(),spare->next.end(),[](const auto& a,const auto& b){return rankJob(*a.j)<rankJob(*b.j);});''')
patch('window.hpp','size_t limit=variant==1?4:variant==2?8:variant==3?12:variant==4?16:10;', 'size_t limit=variant%2?8:12;')
patch('window.hpp','idx<(variant>=5?2:1)*limit','idx<limit')
at='    if(dir==L"longwords"){'
main=main.replace(at,'''    if(dir==L"shift" || dir==L"zigzag"){
        b=input(L"../AST948Bench1231/Baseline/02-medium");
        if(dir==L"shift")std::rotate(b.begin(),b.begin()+(211u<<20)+7123,b.end());
        else{
            constexpr size_t unit=1u<<19;
            for(size_t i=0;i+2*unit<=b.size();i+=2*unit)std::swap_ranges(b.begin()+i,b.begin()+i+unit,b.begin()+i+unit);
        }
        return b;
    }
'''+at)
(dst/'lead.cpp').write_text(main)
