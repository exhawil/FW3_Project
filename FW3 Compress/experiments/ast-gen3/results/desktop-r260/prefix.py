from pathlib import Path
import runpy
lab=Path(__file__).resolve().parent
base=runpy.run_path(str(lab.parent/'desktop-r255'/'match.py'))
modify=base['modify']
out=base['out']
modify('file.hpp',('    bool concurrent=false;', '''    bool concurrent=false;
    std::unique_ptr<std::uint8_t[]> lead;'''),
('    bool aligned()const{return factory || bool(sink);}', '''    bool aligned()const{return factory || bool(sink);}
    static constexpr size_t leadBytes=64u<<10;
    std::span<const std::uint8_t> prime();'''))
modify('file.cpp',('void File::read(std::uint64_t pos,std::span<std::uint8_t> buf) const {', '''#ifdef _WIN32
std::span<const std::uint8_t> File::prime(){
    // Called only by the exclusive opener before slot publication.
    auto first=std::unique_ptr<std::uint8_t[]>(new(std::nothrow) std::uint8_t[leadBytes]);
    if(!first)return {};
    read(0,{first.get(),leadBytes});
    lead=std::move(first);
    return {lead.get(),leadBytes};
}
#endif
void File::read(std::uint64_t pos,std::span<std::uint8_t> buf) const {
#ifdef _WIN32
    if(lead && pos<leadBytes && !buf.empty()){
        const auto n=std::min<size_t>(leadBytes-size_t(pos),buf.size());
        std::memcpy(buf.data(),lead.get()+pos,n);
        buf=buf.subspan(n);pos+=n;
        if(buf.empty())return;
    }
#endif'''),('#include "file.hpp"','#include "file.hpp"\n#include <cstring>'))
modify('archive.cpp',('''        std::array<Byte,4096> block;
        for(auto at:{n/3,n/3*2}){
            f.read(at&~U(4095),block);''','''        auto first=f.prime();
        if(first.empty())return;
        for(auto at:{16384u,49152u}){
            auto block=first.subspan(at,4096);'''))
