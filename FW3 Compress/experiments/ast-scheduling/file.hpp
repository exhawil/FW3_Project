#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <memory>

namespace fw3::ast::io {
// The caller keeps the whole decoded group alive until finish() returns.
// On unwinding, the destructor drains outstanding OS requests as well.
class OutputBatch {
    struct State;
    std::unique_ptr<State> state;
public:
    explicit OutputBatch(bool concurrent);
    ~OutputBatch();
    OutputBatch(const OutputBatch&)=delete;
    OutputBatch& operator=(const OutputBatch&)=delete;
    void submit(const std::filesystem::path&,std::span<const std::uint8_t>);
    void finish();
};

class File {
#ifdef _WIN32
    void* handle=nullptr;
    bool concurrent=false;
#else
    int handle=-1;
#endif
public:
    enum class Mode { read, parallel_read, create };
    File(const std::filesystem::path&,Mode);
    ~File();
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    std::uint64_t size() const;
    void read(std::uint64_t offset,std::span<std::uint8_t> bytes) const;
    void write(std::uint64_t offset,std::span<const std::uint8_t> bytes) const;
    void close();
};
}
