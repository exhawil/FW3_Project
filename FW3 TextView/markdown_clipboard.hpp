#pragma once
#include "document.hpp"
#include <windows.h>

namespace fw3::text {
struct MarkdownEdge {
    size_t column;
    std::wstring extra; // balance a selection ending inside an inline style
};
MarkdownEdge markdown_edge(std::span<const MarkdownSpan> spans, size_t row, std::wstring_view raw,
                           size_t offset, size_t width, bool end, bool caret = false, size_t other = std::wstring_view::npos, bool cell = false);
bool copy_markdown(HWND owner, const std::wstring& source);
bool has_markdown();
std::wstring read_markdown(HWND owner, bool allowPlain);
}
