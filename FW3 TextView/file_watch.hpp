#pragma once

#include <windows.h>
#include <filesystem>

namespace fw3::text {

class FileWatch {
public:
    FileWatch() = default;
    FileWatch(const FileWatch&) = delete;
    FileWatch& operator=(const FileWatch&) = delete;
    FileWatch(FileWatch&& other) noexcept;
    FileWatch& operator=(FileWatch&& other) noexcept;
    ~FileWatch();
    void start(const std::filesystem::path& file);
    bool changed() noexcept;

private:
    HANDLE signal_ = INVALID_HANDLE_VALUE;
    std::filesystem::path file_;
    WIN32_FILE_ATTRIBUTE_DATA attributes_{};
    bool existed_{};
};

} // namespace fw3::text
