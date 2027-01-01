#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <memory>
#include <optional>

namespace fw3::ast::io {
using Modified=std::filesystem::file_time_type;
// The caller creates the sibling exclusively and closes all writers before
// publishing it. Never remove a path solely because its name looks temporary.
class StagedOutput {
    std::filesystem::path finalPath,temporary;
public:
    explicit StagedOutput(const std::filesystem::path& destination);
    StagedOutput(const StagedOutput&)=delete;
    StagedOutput& operator=(const StagedOutput&)=delete;
    const std::filesystem::path& path() const noexcept {return temporary;}
    void publish();
};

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
    void submit(const std::filesystem::path&,std::span<const std::uint8_t>,
                std::optional<Modified> modified={});
    void finish();
};

// Owned by one collection. All workers finish before any parent is released.
class InputDirectories {
#ifdef _WIN32
    struct State;
    std::unique_ptr<State> state;
    void* open(const std::filesystem::path&);
    friend class File;
#endif
public:
    static constexpr std::size_t capacity=64;
    explicit InputDirectories(std::span<const std::filesystem::path> preferred={});
    ~InputDirectories();
    InputDirectories(const InputDirectories&)=delete;
    InputDirectories& operator=(const InputDirectories&)=delete;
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
#ifdef _WIN32
    explicit File(void* outputHandle);
#endif
    File(const std::filesystem::path&,Mode,InputDirectories* = nullptr);
    ~File();
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    std::uint64_t size() const;
    void read(std::uint64_t offset,std::span<std::uint8_t> bytes) const;
    void write(std::uint64_t offset,std::span<const std::uint8_t> bytes) const;
    void setModified(Modified) const;
    void close();
};
}
