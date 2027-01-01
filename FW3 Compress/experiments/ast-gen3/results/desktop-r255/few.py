from pathlib import Path
import runpy
lab=Path(__file__).resolve().parent
base=runpy.run_path(str(lab.parent/'desktop-r251'/'select.py'))
modify=base['modify']
out=base['out']
modify('archive.cpp',('        if(count<8)return;','''        if(count<8){
            // A single remaining file cannot overlap another open.
            size_t large=0;
            for(size_t j=0;j<count;++j){
                auto& e=tree.entries[base+j];
                large+=!e.directory && e.size>=(16ull<<20);
            }
            if(large<2)return;
        }'''))
