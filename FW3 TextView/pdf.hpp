#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace fw3::text {

struct PdfDocument;
struct PdfSize { double width{}, height{}; };
enum class PdfFit { page, width, height, manual };
struct PdfOptions {
    PdfFit fit = PdfFit::page;
    PdfSize viewport;
    double dpi = 96, zoom = 1;
    bool facing{};
    bool operator==(const PdfOptions& other) const noexcept {
        if (fit != other.fit || facing != other.facing) return false;
        if (fit == PdfFit::manual) return dpi == other.dpi && zoom == other.zoom;
        if (fit == PdfFit::width) return viewport.width == other.viewport.width;
        if (fit == PdfFit::height) return viewport.height == other.viewport.height;
        return viewport.width == other.viewport.width && viewport.height == other.viewport.height;
    }
};
struct PdfSheet { int x{}, width{}, height{}; };
struct PdfBookmark {
    std::wstring title;
    uint32_t page{};
    unsigned depth{};
};
// PDF text boxes use top-left coordinates normalized to a square. This keeps
// the selection independent of the page raster size and view scale.
inline constexpr int pdf_text_extent = 65536;
struct PdfTextBox {
    int left{}, top{}, right{}, bottom{};
    bool visible() const noexcept { return left < right && top < bottom; }
};
struct PdfCharacter {
    uint32_t unicode{};
    PdfTextBox box;
    PdfTextBox hitBox;
};
struct PdfLink { uint32_t page; PdfTextBox box; };
struct PdfMatch { uint32_t page; std::vector<PdfTextBox> boxes; };
struct PdfMark { uint32_t page, color; PdfTextBox box; };
struct PdfBitmap {
    PdfSize page;
    uint32_t width{}, height{};
    std::vector<uint8_t> pixels;
    std::array<PdfSheet, 2> sheets{};
    std::array<std::vector<PdfLink>, 2> links;
};
class TextQuery;

bool is_pdf(const std::filesystem::path& path);
class PdfPasswordError : public std::runtime_error {
public:
    explicit PdfPasswordError(bool supplied);
};

std::shared_ptr<const PdfDocument> open_pdf(const std::filesystem::path& path, const char* password = nullptr);
uint32_t pdf_pages(const PdfDocument& pdf) noexcept;
bool pdf_copy_allowed(const PdfDocument& pdf) noexcept;
bool has_pdf_outline(const PdfDocument& pdf) noexcept;
std::vector<PdfBookmark> read_pdf_outline(const PdfDocument& pdf);
std::vector<PdfCharacter> read_pdf_text(const PdfDocument& pdf, uint32_t page, bool forCopy = true);
void append_pdf_character(std::wstring& text, uint32_t code);
void append_pdf_text_box(std::vector<PdfTextBox>& boxes, PdfTextBox box);
std::vector<PdfMatch> find_pdf_matches(const PdfDocument& pdf, uint32_t page, const TextQuery& query);
std::vector<PdfSize> read_pdf_layout(const PdfDocument& pdf, std::stop_token stop);
PdfSize pdf_spread_size(PdfSize left, PdfSize right) noexcept;
double pdf_scale(PdfSize page, const PdfOptions& options) noexcept;
PdfBitmap render_pdf(const PdfDocument& pdf, uint32_t page, const PdfOptions& options, bool preview = false);

} // namespace fw3::text
