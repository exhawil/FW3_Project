#include "markdown_clipboard.hpp"
#include "../FW3 DocEdit/docedit.hpp"
#include <algorithm>
#include <cstring>

namespace fw3::text {
namespace {
UINT markdown_format() {
    static const UINT id = RegisterClipboardFormatW(L"text/markdown");
    return id;
}

struct Clipboard {
    bool open;
    explicit Clipboard(HWND owner) : open(OpenClipboard(owner) != FALSE) {}
    ~Clipboard() { if (open) CloseClipboard(); }
};

template<class Char>
bool publish(UINT format, const std::basic_string<Char>& value) {
    const auto bytes = (value.size() + 1) * sizeof(Char);
    auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    if (auto ptr = GlobalLock(memory)) {
        std::memcpy(ptr, value.c_str(), bytes);
        GlobalUnlock(memory);
        if (SetClipboardData(format, memory)) return true;
    }
    GlobalFree(memory);
    return false;
}

template<class Char>
std::basic_string<Char> read_format(UINT format) {
    const auto memory = GetClipboardData(format);
    if (!memory) return {};
    const auto count = GlobalSize(memory) / sizeof(Char);
    if (!count || count > docedit::maxTextBytes + 1) return {};
    auto ptr = static_cast<const Char*>(GlobalLock(memory));
    if (!ptr) return {};
    struct Unlock { HGLOBAL handle; ~Unlock() { GlobalUnlock(handle); } } unlock{memory};
    return {ptr, std::find(ptr, ptr + count, Char{})};
}
}

bool has_markdown() {
    return markdown_format() && IsClipboardFormatAvailable(markdown_format());
}

bool copy_markdown(HWND owner, const std::wstring& source) {
    if (source.empty()) return false;
    const auto utf8 = docedit::to_utf8(source);
    Clipboard clipboard(owner);
    if (!clipboard.open || !EmptyClipboard()) return false;
    const bool md = markdown_format() && publish(markdown_format(), utf8);
    return publish(CF_UNICODETEXT, source) || md;
}

std::wstring read_markdown(HWND owner, bool allowPlain) {
    Clipboard clipboard(owner);
    if (!clipboard.open) return {};
    if (has_markdown()) {
        auto bytes = read_format<char>(markdown_format());
        if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
        if (!bytes.empty()) {
            try { return docedit::from_utf8(bytes); }
            catch (const docedit::Error&) {}
        }
    }
    return allowPlain ? read_format<wchar_t>(CF_UNICODETEXT) : std::wstring{};
}

MarkdownEdge markdown_edge(std::span<const MarkdownSpan> spans, size_t row, std::wstring_view raw,
                           size_t offset, size_t width, bool end, bool caret, size_t other, bool cell) {
    const bool boundary = !cell && !caret && (!offset || offset >= width);
    if (boundary && other == raw.npos) return {offset ? raw.size() : 0, {}};
    const auto first = std::lower_bound(spans.begin(), spans.end(), row,
        [](auto& span, size_t line) { return span.row < line; });
    for (auto it = first; it != spans.end() && it->row == row; ++it) {
        const size_t left = it->shown, right = left + it->length;
        if (offset < left) break;
        if (offset > right || (!caret && (end ? offset == left : offset == right))) continue;
        const size_t start = it->source, stop = start + it->sourceLength;
        if (stop > raw.size()) break;
        const auto column = offset == right ? stop : start + std::min<size_t>(offset - left, it->sourceLength);
        // Replacing only part of one span leaves both source delimiters intact.
        if (caret || (other >= left && other <= right && (end ? other > left : other < right)))
            return {column, {}};
        if (boundary) return {offset ? raw.size() : 0, {}};

        // Take delimiters from the source (including link targets), never from the displayed label.
        size_t a = start, b = stop;
        while (a && b < raw.size()) {
            const auto before = raw.substr(0, a), after = raw.substr(b);
            const auto ch = before.back();
            if (ch == after.front() && (((ch == '*' || ch == '_') && (it->ink & (bold | italic))) ||
                (ch == '~' && (it->ink & strike)) || (ch == L'`' && (it->ink & mono)))) {
                --a; ++b;
            } else if (before.ends_with(L"<u>") && after.starts_with(L"</u>") && (it->ink & underline)) {
                a -= 3; b += 4;
            } else if (ch == '[' && after.starts_with(L"](") && (it->ink & (accent | muted))) {
                size_t depth = 1, i = b + 2;
                for (; i < raw.size() && depth; ++i) {
                    if (raw[i] == '\\' && i + 1 < raw.size()) ++i;
                    else if (raw[i] == '(') ++depth;
                    else if (raw[i] == ')') --depth;
                }
                if (depth) break;
                --a;
                if (a && raw[a-1] == '!') --a;
                b = i;
            } else break;
        }
        if (!end && offset == left) return {a, {}};
        if (end && offset == right) return {b, {}};
        return {column, std::wstring(end ? raw.substr(stop, b-stop) : raw.substr(a, start-a))};
    }
    return {offset >= width ? raw.size() : std::min(offset, raw.size()), {}};
}
}
