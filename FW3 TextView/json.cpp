#include "document.hpp"

#include <algorithm>
#include <stdexcept>

namespace fw3::text {
namespace {

bool digit(wchar_t ch) { return ch >= L'0' && ch <= L'9'; }

bool hex(wchar_t ch) { return digit(ch) || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F'); }

class Json {
public:
    Json(const Document& doc, std::stop_token stop)
        : doc_(doc), text_(doc.text), stop_(stop), comments_(doc.extension == L".jsonc") {}

    View parse() {
        const bool records = doc_.extension == L".jsonl" || doc_.extension == L".ndjson";
        skip();
        if (!records && pos_ == text_.size()) invalid();
        while (pos_ < text_.size()) {
            value();
            const auto endLine = doc_.line_at(pos_);
            finish();
            skip();
            if (pos_ != text_.size() && (!records || doc_.line_at(pos_) <= endLine)) invalid();
        }
        return std::move(view_);
    }

private:
    [[noreturn]] void invalid() const {
        throw std::runtime_error("Invalid JSON near source line " + std::to_string(doc_.line_at(pos_)) + '.');
    }

    wchar_t peek() const { return pos_ < text_.size() ? text_[pos_] : L'\0'; }

    void check_stop() const {
        if (stop_.stop_requested()) throw std::runtime_error("Cancelled.");
    }

    void finish() {
        if (row_.cells.empty()) return;
        for (const auto opening : closing_) view_.rows[opening].foldEnd = view_.rows.size() + 1;
        closing_.clear();
        size_t width = row_.indent * 2;
        for (const auto& run : row_.cells.front())
            for (const auto ch : run.text) width += ch >= 0x2e80 ? 2 : 1;
        view_.widest = std::max(view_.widest, width);
        view_.rows.push_back(std::move(row_));
        row_ = Row();
    }

    void emit(size_t first, size_t last, unsigned ink = normal) {
        if (row_.cells.empty()) {
            row_.line = doc_.line_at(first);
            row_.indent = depth_;
            row_.cells.emplace_back();
        }
        append(row_.cells.front(), text_.substr(first, last - first), ink | mono);
    }

    void punctuation(wchar_t expected) {
        if (peek() != expected) invalid();
        const auto first = pos_++;
        emit(first, pos_);
    }

    void skip() {
        check_stop();
        while (pos_ < text_.size()) {
            const auto ch = text_[pos_];
            if (ch == L' ' || ch == L'\r' || ch == L'\n' || ch == L'\t') {
                ++pos_;
                continue;
            }
            if (comments_ && ch == L'/' && pos_ + 1 < text_.size()) {
                const auto first = pos_;
                if (text_[pos_ + 1] == L'/') {
                    const auto end = text_.find_first_of(L"\r\n", pos_ + 2);
                    pos_ = end == text_.npos ? text_.size() : end;
                } else if (text_[pos_ + 1] == L'*') {
                    const auto end = text_.find(L"*/", pos_ + 2);
                    if (end == text_.npos) invalid();
                    pos_ = end + 2;
                } else break;
                size_t start = first;
                while (start < pos_) {
                    auto end = text_.find_first_of(L"\r\n", start);
                    if (end == text_.npos || end >= pos_) {
                        emit(start, pos_, muted);
                        break;
                    }
                    emit(start, end, muted);
                    finish();
                    if (text_[end] == L'\r' && end + 1 < pos_ && text_[end + 1] == L'\n') ++end;
                    start = end + 1;
                }
                finish();
                continue;
            }
            break;
        }
    }

    void string(unsigned ink) {
        if (peek() != L'"') invalid();
        const auto start = pos_++;
        while (pos_ < text_.size()) {
            const auto ch = text_[pos_++];
            if (ch == L'"') {
                emit(start, pos_, ink);
                return;
            }
            if (ch < 32) invalid();
            if (ch == L'\\') {
                const auto escaped = peek();
                if (!escaped) invalid();
                ++pos_;
                if (escaped == L'u') {
                    for (int i = 0; i < 4; ++i) {
                        if (!hex(peek())) invalid();
                        ++pos_;
                    }
                } else if (std::wstring_view(L"\"\\/bfnrt").find(escaped) == text_.npos) invalid();
            }
        }
        invalid();
    }

    void literal(std::wstring_view word) {
        if (!text_.substr(pos_).starts_with(word)) invalid();
        const auto first = pos_;
        pos_ += word.size();
        emit(first, pos_, accent);
    }

    void digits() {
        if (!digit(peek())) invalid();
        do ++pos_; while (digit(peek()));
    }

    void number() {
        const auto first = pos_;
        if (peek() == L'-') ++pos_;
        if (peek() == L'0') ++pos_;
        else digits();
        if (peek() == L'.') {
            ++pos_;
            digits();
        }
        if (peek() == L'e' || peek() == L'E') {
            ++pos_;
            if (peek() == L'+' || peek() == L'-') ++pos_;
            digits();
        }
        emit(first, pos_, accent);
    }

    void container(bool object) {
        if (depth_ == 256) throw std::runtime_error("JSON nesting exceeds 256 levels.");
        const auto close = object ? L'}' : L']';
        punctuation(object ? L'{' : L'[');
        const auto opening = view_.rows.size();
        skip();
        if (peek() == close) {
            punctuation(close);
            if (view_.rows.size() > opening) closing_.push_back(opening);
            return;
        }
        finish();
        ++depth_;
        for (;;) {
            if (object) {
                string(accent);
                skip();
                punctuation(L':');
                append(row_.cells.front(), L" ", mono);
                skip();
            }
            value();
            skip();
            if (peek() == close) break;
            punctuation(L',');
            finish();
            skip();
            if (comments_ && peek() == close) break;
        }
        finish();
        --depth_;
        punctuation(close);
        closing_.push_back(opening);
    }

    void value() {
        check_stop();
        switch (peek()) {
        case L'{': container(true); break;
        case L'[': container(false); break;
        case L'"': string(positive); break;
        case L't': literal(L"true"); break;
        case L'f': literal(L"false"); break;
        case L'n': literal(L"null"); break;
        default: number(); break;
        }
    }

    const Document& doc_;
    std::wstring_view text_;
    std::stop_token stop_;
    bool comments_;
    size_t pos_{};
    unsigned depth_{};
    View view_;
    std::vector<size_t> closing_;
    Row row_;
};

} // namespace

View json(const Document& doc, std::stop_token stop) {
    return Json(doc, stop).parse();
}

} // namespace fw3::text
