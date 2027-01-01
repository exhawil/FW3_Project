from pathlib import Path
aligned=True
exec(Path(__file__).with_name('build.py').read_text())
modify('archive.hpp',('void pack(Catalog,void* handle,','void pack(Catalog,const std::function<void*(bool)>& create,'))
modify('archive.cpp',('void pack(Catalog rows,void* handle,','void pack(Catalog rows,const std::function<void*(bool)>& create,'),('    io::File out(handle);\n    if(direct)out.startDirect(sizeof(h));','    io::File out(create,direct?sizeof(h):0);'))
modify('ast_commands.h',('''    TemporaryOutput tmp(dest,&file,bypass?FILE_FLAG_NO_BUFFERING:0);
    fw3::archive::pack(move(rows),file.h,threads,''','''    optional<TemporaryOutput> tmp;
    fw3::archive::pack(move(rows),[&](bool direct)->void*{
        if(tmp || cancelled())fail("Cancelled");
        tmp.emplace(dest,&file,direct?FILE_FLAG_NO_BUFFERING:0);
        return file.h;
    },threads,'''),('dest=tmp.commitNumbered(dest);','dest=tmp.value().commitNumbered(dest);'))
modify('file.hpp',('#include <memory>','#include <memory>\n#include <functional>'),('    explicit File(void* outputHandle);\n    void startDirect(size_t n);','''    using Factory=std::function<void*(bool)>;
    File(const Factory& create,size_t header);
    const Factory* factory=nullptr;
    size_t prefix=0;
    void select(bool direct);'''),('return bool(sink);','return factory || bool(sink);'))
modify('file.cpp',('''File::File(void* outputHandle) {
    if(!DuplicateHandle(GetCurrentProcess(),outputHandle,GetCurrentProcess(),&handle,0,FALSE,DUPLICATE_SAME_ACCESS))
        fail("duplicate output");
}''','''File::File(const Factory& create,size_t header):factory(&create),prefix(header){
    if(!header)select(false);
}'''),('void File::startDirect(size_t n){sink=std::make_unique<Sink>(handle,n);}', '''void File::select(bool direct){
    Sink::check(factory && !handle);
    auto file=(*factory)(direct);
    factory=nullptr;
    if(!DuplicateHandle(GetCurrentProcess(),file,GetCurrentProcess(),&handle,0,FALSE,DUPLICATE_SAME_ACCESS))
        fail("duplicate output");
    if(direct)sink=std::make_unique<Sink>(handle,prefix);
}'''))
modify('stream.cpp',('    bool alignDirect()const{return file.aligned();}', '''    bool alignDirect()const{return file.aligned();}
    void select(size_t packed,size_t raw){file.select(packed>=raw-raw/4);}'''))
modify('stream/stream.hpp',
('    emit(dst,fileMagic);emit(dst,left);','''    auto begin=[&](uint64_t bytes){emit(dst,fileMagic);emit(dst,bytes);};
    bool choose=false;
    if constexpr(requires{dst.alignDirect();})choose=dst.alignDirect();
    if(!choose)begin(left);'''),
('if(dst.alignDirect())phase=dst.pos&4095;','if(choose)phase=(dst.pos+16)&4095;'),
('auto send=[&dst,aligned=phase!=SIZE_MAX](Out x){','auto send=[&dst](Out x){'),
('if constexpr(requires{dst.sendPacket(x);})if(aligned){','if constexpr(requires{dst.sendPacket(x);})if(dst.alignDirect()){'),
('        if(phase!=SIZE_MAX){\n            std::array<size_t,slots> shifts;', '''        if constexpr(requires{dst.alignDirect();})if(choose){
            size_t packed=0;
            for(auto& work:batch.jobs)packed+=work.length;
            dst.select(packed,n);
            begin(left+n);
            choose=false;
            if(!dst.alignDirect())phase=SIZE_MAX;
        }
        if(phase!=SIZE_MAX){
            std::array<size_t,slots> shifts;'''),
('auto checked=[aligned=phase!=SIZE_MAX](const Job& j){','auto checked=[&phase](const Job& j){'),
('need(!aligned || j.headroom>=page);','need(phase==SIZE_MAX || j.headroom>=page);'))
