#include "trial_codec.hpp"
constexpr unsigned files=3112;
constexpr io::Limits limits{8*eng::limit,8*eng::limit+4096,5*eng::limit,448ull<<20,24};
using Index=std::array<io::Record,files>;
constexpr auto start=sizeof(Index)+sizeof(std::uint64_t);

static void pack(unsigned threads) {
    Index index{};
    io::StagedOutput staged("trial.bin");
    io::File archive(staged.path(),io::File::Mode::create);
    io::collect(archive,start,index,limits,threads,path,[]{return std::make_unique<Encoder>();});
    auto tag=Engine::digest(bytes(index));
    archive.write(0,bytes(index));
    archive.write(sizeof(index),bytes(tag));
    archive.close();
    staged.publish();
}
static void unpack(unsigned threads,bool verifyOnly) {
    Index index{};
    io::File archive("trial.bin",threads>1?io::File::Mode::parallel_read:io::File::Mode::read);
    archive.read(0,bytes(index));
    std::uint64_t tag{};
    archive.read(sizeof(index),bytes(tag));
    require(tag==Engine::digest(bytes(index)));
    auto decoder=[]{return std::make_unique<Decoder>();};
    if(verifyOnly)return io::restore(archive,start,index,limits,threads,nullptr,decoder);
    io::StagedOutput staged("out");
    require(fs::create_directory(staged.path()));
    require(fs::create_directory(staged.path()/"corpus"));
    for(unsigned j=0;j<32;++j)
        require(fs::create_directory(staged.path()/"corpus"/std::to_string(j)));
    io::restore(archive,start,index,limits,threads,[&](auto i){return staged.path()/path(i);},decoder);
    staged.publish();
}
int main(int argc,char** argv) try {
    if(argc==2 && std::string_view(argv[1])=="--help") {
        std::puts("ast_trial pack|unpack|verify 1|20 ast");
        return 0;
    }
    if(argc!=4 || std::string_view(argv[3])!="ast")return 2;
    auto n=std::stoul(argv[2]);
    if(n!=1 && n!=20)return 2;
    if(std::string_view(argv[1])=="pack")pack(unsigned(n));
    else if(std::string_view(argv[1])=="unpack")unpack(unsigned(n),false);
    else if(std::string_view(argv[1])=="verify")unpack(unsigned(n),true);
    else return 2;
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
