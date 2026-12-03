#pragma once

#include "Fw3Ui.hpp"
#include <commdlg.h>
#include <array>
#include <filesystem>
#include <optional>
#include <vector>

namespace fw3::ui {

Theme system_theme() noexcept;
Theme read_theme(const wchar_t* settingsKey) noexcept;
bool write_theme(const wchar_t* settingsKey, Theme theme) noexcept;

// The returned font belongs to the caller.
HFONT create_document_font(const Context& ui, bool monospaced, bool bold,
                           bool italic, bool strike, unsigned heading,
                           int bodySize = metrics::bodyText) noexcept;

struct DocumentFontStyle {
    const wchar_t* face;
    LONG weight;
};
DocumentFontStyle document_font_style(bool monospaced, bool strong) noexcept;
bool choose_font_family(HWND owner,LOGFONTW& font) noexcept;
enum class UnsavedChanges { cancel, save, discard };
[[nodiscard]] UnsavedChanges choose_unsaved_changes(HWND owner,const wchar_t* title,const wchar_t* prompt,
                                                    const wchar_t* saveLabel) noexcept;
class FindReplaceDialog final {
public:
    HWND show(HWND owner,bool replace);
    [[nodiscard]] HWND window() const noexcept { return window_; }
    [[nodiscard]] static UINT notification() noexcept;
    [[nodiscard]] const FINDREPLACEW* receive(LPARAM message) noexcept;
private:
    FINDREPLACEW request_{};
    std::array<wchar_t,512> find_{}, replace_{};
    HWND window_{};
    bool replacing_{};
};
inline constexpr BYTE document_font_quality = ANTIALIASED_QUALITY;
enum class SyntaxColor { normal, comment, string, number, keyword, identifier, punctuation, error, type };
enum class SyntaxPalette { standard, cpp };
COLORREF document_color(const Context& ui, SyntaxColor color,
                        SyntaxPalette palette = SyntaxPalette::standard) noexcept;
COLORREF annotation_color(unsigned index) noexcept;
std::optional<size_t> choose_line_number(HWND owner, Theme theme, size_t current, size_t last, bool page = false);
std::optional<size_t> choose_number(HWND owner,Theme theme,size_t current,size_t last,
                                   const wchar_t* title,const wchar_t* label,const wchar_t* action);
struct TableSize { unsigned columns, rows; };
std::optional<TableSize> choose_table_size(HWND owner,HWND anchor,Theme theme);

// Returns S_FALSE on cancellation.
HRESULT choose_open_file(HWND owner, const GUID& client, std::filesystem::path& path,
                         const wchar_t* title = nullptr, const wchar_t* filter = nullptr,
                         const wchar_t* pattern = nullptr);
HRESULT choose_open_files(HWND owner,const GUID& client,std::vector<std::filesystem::path>& paths,
                          const wchar_t* title,const wchar_t* filter,const wchar_t* pattern);

} // namespace fw3::ui
