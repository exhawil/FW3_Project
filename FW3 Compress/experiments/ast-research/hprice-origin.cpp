#define NOMINMAX
#include "../../AST/Gen2/src/ast/core.hpp"
// Reference encode in a separate image linked with the untouched static libraries.
extern "C" __declspec(dllexport) size_t origin(Byte* dst,size_t cap,const Byte** files,size_t* sizes){
    Tree t;
    for(size_t i=0;i<1000;++i)
        t.entries.push_back({std::to_string(i),sizes[i],io::Modified(std::chrono::seconds(1)),false});
    io::MemoryOutput sink{std::span<Byte>(dst,cap)};
    return t.encode(sink,1,[&](size_t i){return io::View(files[i],sizes[i]);},nullptr);
}
