#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::text {

enum class Format { plain, markdown, csv, tsv, json, markup, config, code, diff, log, psv, subtitle, epub };

enum Ink : unsigned {
    normal = 0, bold = 1, italic = 2, strike = 4, mono = 8,
    accent = 16, muted = 32, positive = 64, error = 128, underline = 256
};

struct Run {
    std::wstring text;
    unsigned ink{};
};

enum class Alignment { left, center, right };

struct Row {
    explicit Row(size_t line = 0) : line(line) {}
    size_t line;
    unsigned heading{};
    unsigned indent{};
    bool rule{};
    bool tableHeader{};
    bool tabular{};
    bool codeBlock{}, quoted{};
    size_t foldEnd{}; // One past the final row in this JSON container.
    std::vector<std::vector<Run>> cells;
    std::vector<Alignment> alignments;
};

// UTF-16 offsets within a row, before the editor adds its visual indent.
struct MarkdownSpan {
    uint32_t row, shown, length, source, sourceLength;
    unsigned ink;
};

struct View {
    std::vector<MarkdownSpan> markdownSpans;
    bool table{};
    std::vector<Row> rows;
    std::vector<size_t> columnWidths;
    size_t widest{};
};

struct Document {
    std::wstring text;
    std::vector<size_t> starts{0};
    std::wstring encoding;
    std::wstring extension;
    Format format{};
    size_t widest{};
    View preview;
    std::wstring previewError;

    std::wstring_view line(size_t index) const noexcept;
    size_t line_at(size_t offset) const noexcept;
};

// 0 = automatic, 1 = Windows ANSI. Other values are Windows code page IDs.
Document load(const std::filesystem::path& path, unsigned codePage, bool preview,
              std::stop_token stop = {});
Format source_format(const std::filesystem::path& path, std::string_view utf8);
// Return the detected code page, or zero for a structured EPUB document.
unsigned stream_source(const std::filesystem::path& path, unsigned codePage,
                   const std::function<void(std::wstring_view)>& write,
                   const std::function<void(std::string_view)>& writeUtf8 = {});
std::wstring_view name(Format format) noexcept;
std::wstring encoding_name(unsigned codePage);
bool has_preview(Format format) noexcept;
size_t parse_line_number(std::wstring_view value) noexcept;
View markdown(const Document& doc, std::stop_token stop);
Document preview_draft(const std::filesystem::path& name, std::wstring text);
Document markdown_draft(std::wstring text, std::wstring extension = {});
View json(const Document& doc, std::stop_token stop);
View subtitles(const Document& doc, std::stop_token stop);
void append(std::vector<Run>& runs, std::wstring_view text, unsigned ink = normal);
void measure_cells(View& view, const Row& row);
struct Range {
    size_t first;
    size_t length;
    unsigned ink;
};

std::vector<Range> syntax(Format format, std::wstring_view extension, std::wstring_view line);

} // namespace fw3::text
