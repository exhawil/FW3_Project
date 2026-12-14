#pragma once
#include <miniz.h>
#include <span>
#include <stdexcept>
#include <string>

namespace fw3::text {
class ArchiveReader {
    mz_zip_archive zip_{};
    size_t remaining_ = 128 * 1024 * 1024;
public:
    explicit ArchiveReader(std::span<const unsigned char> bytes) {
        if (!mz_zip_reader_init_mem(&zip_, bytes.data(), bytes.size(), 0))
            throw std::runtime_error("Invalid ZIP container.");
    }
    ArchiveReader(const ArchiveReader&) = delete;
    ~ArchiveReader() { mz_zip_reader_end(&zip_); }
    unsigned count() const { return zip_.m_total_files; }
    std::string name(unsigned index) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&zip_, index, &stat)) throw std::runtime_error("Invalid archive entry.");
        return stat.m_filename;
    }
    std::string read(const std::string& path) {
        const int index = mz_zip_reader_locate_file(&zip_, path.c_str(), nullptr, MZ_ZIP_FLAG_CASE_SENSITIVE);
        mz_zip_archive_file_stat stat{};
        if (index < 0 || !mz_zip_reader_file_stat(&zip_, index, &stat))
            throw std::runtime_error("Missing archive entry.");
        if (stat.m_uncomp_size > remaining_ || stat.m_uncomp_size > 32 * 1024 * 1024)
            throw std::runtime_error("Document exceeds extraction limit.");
        remaining_ -= stat.m_uncomp_size;
        std::string data(stat.m_uncomp_size, '\0');
        if (!mz_zip_reader_extract_to_mem(&zip_, index, data.data(), data.size(), 0))
            throw std::runtime_error("Encrypted or corrupt archive entry.");
        return data;
    }
};
}
