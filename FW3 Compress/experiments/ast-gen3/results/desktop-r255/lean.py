from pathlib import Path
import runpy
lab=Path(__file__).resolve().parent
base=runpy.run_path(str(lab.parent/'desktop-r251'/'select.py'))
modify=base['modify']
out=base['out']
modify('archive.cpp',('        if(count<8)return;','''        if(count<8){
            // A single remaining file cannot overlap another open.
            if(base || !direct || h.raw<(160ull<<20))return;
            size_t large=0;
            for(size_t j=0;j<count;++j){
                auto& e=tree.entries[base+j];
                large+=!e.directory && e.size>=(16ull<<20);
            }
            if(large<2)return;
        }'''))
modify('stream_api.hpp',('#include "file.hpp"','#include "file.hpp"\n#include <atomic>\n#include <array>'),
('    size_t& bytes;', '''    size_t& bytes;
    std::atomic<U>& estimated;'''))
modify('archive.cpp',
('    Cursor input{tree.entries},account{tree.entries};','''    // The async opener may only publish evidence. Never delay a writer decision.
    std::atomic<U> estimated{0};
    auto inspect=[&](size_t i,io::File& f){
        const auto n=tree.entries[i].size;
        if(!direct || h.raw<(160ull<<20) || n<(64ull<<20) || estimated.load(std::memory_order_relaxed)==UINT64_MAX)return;
        std::array<Byte,4096> block;
        for(auto at:{n/3,n/3*2}){
            f.read(at&~U(4095),block);
            std::array<uint16_t,1024> slots{};
            size_t hits=0;
            for(size_t k=0;k+4<=block.size();k+=4){
                uint32_t v;
                std::memcpy(&v,block.data()+k,4);
                auto& prior=slots[(v*0x9e3779b1u)>>22];
                if(prior && !std::memcmp(block.data()+prior-1,block.data()+k,4))++hits;
                prior=uint16_t(k+1);
            }
            if(hits>32)return;
        }
        U prev=estimated.load(std::memory_order_relaxed);
        while(prev!=UINT64_MAX && !estimated.compare_exchange_weak(prev,prev+n,std::memory_order_relaxed)){}
    };
    Cursor input{tree.entries},account{tree.entries};'''),
('                            if(!compact)slot.file=acquire(id);','''                            if(!compact){
                                slot.file=acquire(id);
                                if(index && index<16 && !base)inspect(id,*slot.file);
                            }'''),
('Gather{gather,tail,tailBytes}','Gather{gather,tail,tailBytes,estimated}'))
modify('stream.cpp',
('    bool alignDirect()const{return file.aligned();}','''    std::atomic<U>& estimated;
    bool alignDirect()const{return file.aligned();}'''),
('    void select(size_t packed,size_t raw){file.select(packed>=raw-raw/4);}', '''    void select(size_t packed,size_t raw){
        const auto bytes=estimated.exchange(UINT64_MAX,std::memory_order_relaxed);
        const bool direct=packed>=raw-raw/4 || bytes>=2*raw;
        file.select(direct);
    }'''),
('    PacketWriter out{file,start,charge};','    PacketWriter out{file,start,charge,gather.estimated};'))
