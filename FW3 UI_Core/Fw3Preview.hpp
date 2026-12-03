#pragma once
#include "Fw3Ui.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace fw3::ui {
struct PreviewImage {
    UINT width = 0, height = 0;
    bool alpha = false;
    std::vector<std::uint32_t> pixels;
};

struct PreviewEntry {
    std::wstring name;
    std::uint64_t bytes;
    bool directory;
};

class PreviewPane final {
public:
    PreviewPane() = default;
    ~PreviewPane();
    PreviewPane(const PreviewPane&) = delete;
    PreviewPane& operator=(const PreviewPane&) = delete;

    [[nodiscard]] bool create(HWND parent, const Context& ui, const wchar_t* settingsKey = nullptr) noexcept;
    [[nodiscard]] HWND window() const noexcept { return window_; }
    void refresh() noexcept;
    void message(const wchar_t* text) noexcept;
    void image(const PreviewImage& image) noexcept;
    void archive(std::vector<PreviewEntry> entries, size_t total) noexcept;

private:
    HWND window_ = nullptr, list_ = nullptr;
    const Context* ui_ = nullptr;
    const wchar_t* settingsKey_ = nullptr;
    int columnWidths_[2]{};
    HBITMAP picture_ = nullptr;
    SIZE dimensions_{};
    bool alpha_ = false;
    const wchar_t* text_ = L"";
    std::vector<PreviewEntry> entries_;
    size_t total_ = 0;

    void reset() noexcept;
    void layout() noexcept;
    void paint(HDC dc) const noexcept;
    static LRESULT CALLBACK subclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR) noexcept;
};
}
