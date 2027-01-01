#include "stream_api.hpp"
#include "stream/duo_win.hpp"
#include "stream/stream.hpp"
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
    ast3::RouteApi api(library().c_str(),true,workers>1);
    ast3::Pool<ast3::RouteBase> pool(workers,api);
    SourceStream in{raw,gather};
    PacketWriter out{file,start,charge};
    ast3::pack(in,out,pool);
    return out.pos;
}
void decode(ast::io::File& file,U start,U end,U raw,unsigned workers,const Scatter& scatter){
    ast3::RouteApi api(library().c_str(),false,workers>1);
    ast3::Pool<ast3::RouteBase> pool(workers,api);
    PacketStream in{file,start,end};
    Destination out{raw,scatter};
    ast3::unpack(in,out,pool);
}
}
