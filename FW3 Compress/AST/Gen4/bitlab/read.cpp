#include "archive.hpp"
#include "samples.hpp"
namespace g4 {
Bytes readPacket(const fs::path &p) {
    const auto size=fs::file_size(p);
    require(size<=streamLimit+archiveHeader+overhead*framesFor(streamLimit));
    return load(p,0,u32(size));
}
void checkOne(const fs::path &path,const fs::path &source,bool prefix) {
    const auto b=readPacket(path);
    const auto data=restore(b,20);
    require(prefix || fs::file_size(source)==data.size());
    require(load(source,0,u32(data.size()))==data);
    std::printf("%zu -> %zu exact, stored CRC=%08x\n",b.size(),data.size(),crc32c(b));
}
}
#include "publish.hpp"
#ifdef _WIN32
int wmain(int argc,g4::Arg **argv) try {
#else
int main(int argc,g4::Arg **argv) try {
#endif
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    if(argc<2 || std::filesystem::path(argv[1])=="--help") {
        std::puts("g4read check <stream> <original>\ng4read unpack <stream> <new file>");
        return 0;
    }
    const auto cmd=fs::path(argv[1]).string();
    if(cmd=="verify-samples") {
        for(u32 i=0;i<4;++i) checkOne("group"+std::to_string(i)+".g4b",file(i,0),true);
    } else if(cmd=="check" && argc==4) checkOne(argv[2],argv[3],false);
    else if(cmd=="unpack" && argc==4) {
        require(!fs::exists(argv[3]));
        const auto bytes=readPacket(argv[2]);
        const auto original=restore(bytes,20);
        publish(argv[3],original);
    } else throw std::runtime_error("unknown command");
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
