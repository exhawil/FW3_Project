#define FW3_AST_DIAGNOSTICS
#include "../../AST/Gen2/src/ast/core.hpp"
namespace {
struct Trial:Tree {
    void pack(const fs::path& input,unsigned workers) {
        auto t=Clock::now();
        entries=io::enumerateTree(input,workers);
        phase("enumerate",t);
        io::StagedOutput dest("bundle.ast");
        io::File archive(dest.path(),io::File::Mode::create);
        auto tail=encode(archive,workers,[&](auto i){return input/entries[i].relative;},[](U){});
        archive.close();
        require(fs::file_size(dest.path())==tail);
        dest.publish();
        U saved=0;
        for(auto& r:index)if(r.stored==5 && r.original>16)saved+=r.original;
        U shared=0;
        for(auto [first,stride,count]:io::stripes(large,limits.raw))
            for(auto j=first+stride;j<first+count*stride;j+=stride)
                if(index[j].offset==index[j-stride].offset)shared+=index[j].original;
        std::cout<<"repeat_input_bytes "<<saved<<" shared_piece_bytes "<<shared<<std::endl;
        phase("pack",t);
    }
    void unpack(unsigned workers) {
        auto t=Clock::now();
        io::File archive("bundle.ast",io::File::Mode::parallel_read);
        read(archive);
        phase("read_meta",t);
        io::StagedOutput dest("ast-out");
        auto root=fs::absolute(dest.path());
        io::EmptyStageGuard stage(root);
        io::DirectoryPlan directories(entries);
        phase("directory_plan",t);
        io::restore(archive,payload,index,limits,workers,
            [&](auto i){return directories.output(root,files[i]);},[]{return std::make_unique<TreeDecoder>();},
            [&](auto i){return entries[files[i]].modified;},large,
            [&](auto i){return directories.parentId(files[i]);},ends);
        phase("files",t);
        directories.finish(root,workers);
        dest.publish();
        stage.published();
        phase("unpack",t);
    }
};
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) try {
#else
int main(int argc,char** argv) try {
#endif
    if(argc==2 && fs::path(argv[1])=="--help") {
        std::puts("Private scratch only. ast_tree pack 1|20 <input> or ast_tree unpack 1|20. Archive bundle.ast, output ast-out.");
        return 0;
    }
    if(argc!=3 && argc!=4)return 2;
    fs::path mode(argv[1]),count(argv[2]);
    if(count!="1" && count!="20")return 2;
    unsigned workers=count=="1"?1:20;
    Trial tree;
    if(mode=="pack" && argc==4) {
        const auto input=fs::canonical(argv[3]);
        const auto cwd=fs::canonical(fs::current_path());
        auto relative=cwd.lexically_relative(input);
        require(input!=cwd && (relative.empty() || *relative.begin()==".."));
        tree.pack(input,workers);
    }
    else if(mode=="unpack" && argc==3)tree.unpack(workers);
    else return 2;
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}

