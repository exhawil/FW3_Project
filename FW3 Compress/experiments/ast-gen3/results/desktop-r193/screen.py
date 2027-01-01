from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r184/candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('#include <future>','#include <future>\n#include <cstdlib>')
edit('    struct Slot {','''    auto arm=std::getenv("AST_TRIAL");
    const int trial=arm?std::atoi(arm):192;
    U consumed=0;
    struct Slot {
        bool keep=false;
        Byte* dst=nullptr;
        bool saved=false;''')
edit('        std::unique_ptr<Slot[]> slots;','''        std::unique_ptr<Byte[]> cache;
        std::unique_ptr<Slot[]> slots;''')
edit('tree.entries.size()-base,1024','tree.entries.size()-base,trial==193?64:1024')
edit('        w.slots=std::move(slots);','''        w.slots=std::move(slots);
        if(trial>=194){
            U pos=consumed;
            if(input.offset)pos+=tree.entries[input.id].size-input.offset;
            constexpr U capacity=16u<<20,chunk=80u<<20;
            U allocated=0;
            unsigned kept=0;
            if(trial==195 && !w.cache)w.cache.reset(new(std::nothrow) Byte[capacity]);
            for(size_t j=0;j<count;++j){
                const auto& item=tree.entries[base+j];
                if(item.directory)continue;
                auto& slot=w.slots[j];
                U n=item.size;
                if(kept<32 && (j<8 || n>131072)){slot.keep=true;++kept;}
                else if(w.cache && n && n<=131072 && n<=capacity-allocated && (pos%chunk)+n<=chunk){
                    slot.dst=w.cache.get()+allocated;
                    allocated+=n;
                }
                pos+=n;
            }
        }''')
edit('                        try{slot.file=acquire(id);}', '''                        try{
                            auto file=acquire(id);
                            if(trial<194 || slot.keep)slot.file=std::move(file);
                            else{
                                if(slot.dst){
                                    auto n=tree.entries[id].size;
                                    require(file->size()==n);
                                    file->read(0,{slot.dst,size_t(n)});
                                    slot.saved=true;
                                }
                                file->close();
                            }
                        }''')
edit('                require(bool(slot.file));\n                return std::move(slot.file);','''                if(slot.file || slot.saved)return std::move(slot.file);''')
edit('        prepare();','        prepare();consumed+=data.size();')
edit('            require(file && file->size()==tree.entries[s.id].size);','''            if(!file && !s.offset && s.id>=w.base && s.id-w.base<w.count){
                auto& slot=w.slots[s.id-w.base];
                require(slot.saved && slot.dst && s.last && s.length==tree.entries[s.id].size);
                std::memcpy(data.data()+s.start,slot.dst,size_t(s.length));return;
            }
            require(file && file->size()==tree.entries[s.id].size);''')
p.write_text(s)
