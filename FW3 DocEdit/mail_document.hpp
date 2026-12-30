#pragma once
#include "docedit.hpp"

#include <optional>
#include <filesystem>

namespace fw3::ui { class Context; enum class Theme; }
namespace docedit {
void configure_mail_signature(HWND owner,fw3::ui::Theme theme);
DWORD color_argb(COLORREF color);
std::optional<COLORREF> choose_document_color(HWND owner, HWND anchor, const fw3::ui::Context& theme,
    std::optional<COLORREF> selection, COLORREF fallback, const wchar_t* title, const wchar_t* automatic);
struct QuotePreview {
    virtual bool rendered() const = 0;
    virtual void load(HWND parent, HWND fallback, const std::filesystem::path& store,
                      std::wstring_view id, const std::string& html) = 0;
    virtual void layout(const RECT& bounds,bool shown) = 0;
    virtual bool handle(UINT message,WPARAM wp,const fw3::ui::Context& theme) = 0;
    virtual void close() = 0;
protected:
    ~QuotePreview() = default;
};
int run_mail_document(HINSTANCE instance, std::span<wchar_t*> arguments, int show, QuotePreview* preview = nullptr);
void new_mail_document();
}
