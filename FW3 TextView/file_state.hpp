#pragma once

#include <compare>
#include <cstdint>
#include <filesystem>
#include <vector>
#include "pdf.hpp"

namespace fw3::text {

struct TextPoint {
    uint32_t row{}, cell{}, offset{};
    auto operator<=>(const TextPoint&) const = default;
};

struct TextRange {
    TextPoint first, last;
};

struct Mark {
    TextRange range;
    uint32_t color{};
    uint32_t preview{};
};

struct FileState {
    uint32_t line{};
    uint32_t color{};
    std::vector<Mark> marks;
};

FileState read_file_state(const std::filesystem::path& path);
void save_read_position(const std::filesystem::path& path, uint32_t line);
FileState save_highlights(const std::filesystem::path& path, uint32_t color,
                          const TextRange* selection, bool preview, bool erase);
std::vector<PdfMark> pdf_highlights(const FileState& state);
FileState save_pdf_highlights(const std::filesystem::path& path, uint32_t color,
                              std::span<const PdfMark> selection, bool erase);

} // namespace fw3::text
