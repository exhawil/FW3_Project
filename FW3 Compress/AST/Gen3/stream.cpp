#include "stream_api.hpp"
#include "stream/duo_win.hpp"
#include "stream/resident.hpp"
#include "stream/route-run.hpp"

namespace fw3::archive {
namespace {
struct SourceStream {
    U remaining;
    const Gather& gather;
    U left()const{return remaining;}
    void read(Buffer data,bool){gather(data);}
};
struct PacketStream {
    ast::io::File& file;
    U pos,end;
    U left()const{return end-pos;}
    void read(Buffer data){
        ast3::need(data.size()<=left());
        file.read(pos,data);
        pos+=data.size();
    }
};
struct PacketWriter {
    ast::io::File& file;
    U pos;
    const Charge& charge;
    void write(View data){
        ast3::need(data.size()<=INT64_MAX-pos);
        file.write(pos,data);
        pos+=data.size();
    }
};
// A complete group can stay private until pack and all packet checks finish.
struct ResidentWriter:ast3::resident::Destination {
    const Charge& charge;
    Buffer reservePackets(size_t n){
        ast3::need(n<=data.size());
        auto slice=data.first(n);
        data=data.subspan(n);
        return slice;
    }
};
struct Destination {
    U expected;
    const Scatter& write;
};
std::filesystem::path library(){
    wchar_t path[32768];
    auto n=GetModuleFileNameW(nullptr,path,32768);
    ast3::need(n && n<32768);
    return std::filesystem::path(path).replace_filename(L"FW3Ast.dll");
}
}
U encode(ast::io::File& file,U start,U raw,unsigned workers,const Gather& gather,const Charge& charge){
    ast3::RouteApi api(raw>=131072?library().c_str():nullptr,true,workers>1);
    api.predict=api.word=api.fringe=api.history=true;
    ast3::Pool<ast3::RouteBase> pool(workers,api);
    SourceStream in{raw,gather};
    PacketWriter out{file,start,charge};
    // Bound memory independently of the input tree. Each cut consumes at
    // least one grain except for the final tail. Every distinct packet fits
    // header+room. Only touched portions of this uninitialized space are read.
    if(raw>=ast3::frame && raw<=ast3::groupBytes && workers>1){
        auto count=std::min<size_t>(ast3::slots,(raw+ast3::grain-1)/ast3::grain);
        auto capacity=36+count*(4+ast3::header+ast3::room);
        std::unique_ptr<ast3::B[]> target(new(std::nothrow) ast3::B[capacity]);
        if(target){
            auto source=std::make_unique_for_overwrite<ast3::B[]>(raw);
            gather({source.get(),size_t(raw)});
            ast3::resident::Borrowed input{View{source.get(),size_t(raw)}};
            ResidentWriter writer{ast3::resident::Destination({target.get(),capacity}),charge};
            ast3::pack(input,writer,pool);
            ast3::need(!input.left());
            out.write({target.get(),capacity-writer.data.size()});
            return out.pos;
        }
    }
    ast3::pack(in,out,pool);
    return out.pos;
}
void decode(ast::io::File& file,U start,U end,U raw,unsigned workers,const Scatter& scatter){
    ast3::RouteApi api(raw>=131072?library().c_str():nullptr,false,workers>1);
    api.predict=api.word=api.fringe=api.history=true;
    ast3::Pool<ast3::RouteBase> pool(workers,api);
    PacketStream in{file,start,end};
    if(raw>=ast3::frame && raw<=ast3::groupBytes && end>=start && end-start<=ast3::groupBytes*2){
        auto bytes=size_t(end-start);
        auto input=std::make_unique_for_overwrite<ast3::B[]>(bytes);
        auto output=std::make_unique_for_overwrite<ast3::B[]>(raw);
        in.read({input.get(),bytes});
        ast3::resident::restore({input.get(),bytes},{output.get(),size_t(raw)},pool);
        scatter({output.get(),size_t(raw)});
        return;
    }
    Destination out{raw,scatter};
    ast3::unpack(in,out,pool);
}
}
