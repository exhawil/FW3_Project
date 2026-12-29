#include "editing.hpp"
#include "docedit.hpp"

#include <algorithm>
#include <unordered_set>

namespace docedit {
namespace {
struct Line { std::string_view body, end; };

Line take_line(std::string_view& input) {
    const size_t n = input.find_first_of("\r\n");
    if (n == input.npos) {
        const auto body = input;
        input = {};
        return {body, {}};
    }
    const size_t size = input.substr(n).starts_with("\r\n") ? 2 : 1;
    Line line{input.substr(0, n), input.substr(n, size)};
    input.remove_prefix(n + size);
    return line;
}

bool space(unsigned c) {
    return c == 32 || (c >= 9 && c <= 13) || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 ||
           c == 0x202f || c == 0x205f || c == 0x3000;
}
}

// Input comes from the validated UTF-8 document or a Scintilla text buffer.
Counts counts(std::string_view text) {
    Counts result;
    result.bytes = text.size();
    result.lines = text.empty() ? 0 : 1;
    bool word = false;
    for (size_t i = 0; i < text.size();) {
        unsigned c = static_cast<unsigned char>(text[i++]);
        if (c >= 0x80) {
            int extra = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
            c &= 0x7f >> (extra + 1);
            while (extra-- && i < text.size()) c = (c << 6) | (text[i++] & 63);
        }
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i < text.size() && text[i] == '\n') { ++result.crlf; ++i; }
            else if (c == '\r') ++result.cr;
            else ++result.lf;
            ++result.lines;
            word = false;
            continue;
        }
        ++result.characters;
        const bool inWord = !space(c);
        result.nonSpace += inWord;
        result.words += inWord && !word;
        word = inWord;
    }
    return result;
}

std::string transform_lines(std::string_view text, Change change, std::string_view newline) {
    std::string out;
    out.reserve(text.size());
    const auto append = [&](std::string_view piece) {
        if (piece.size() > maxTextBytes - out.size()) throw Error(L"변환 결과가 편집 가능한 크기를 넘습니다.");
        out += piece;
    };
    if (change == Change::code) {
        size_t longest = 2, run = 0;
        for (char c : text) longest = std::max(longest, run = c == char(96) ? run + 1 : 0);
        const std::string fence(longest + 1, char(96));
        const bool terminated = text.ends_with('\n') || text.ends_with('\r');
        append(fence);
        append(newline);
        append(text);
        if (!terminated) append(newline);
        append(fence);
        if (terminated) append(newline);
        return out;
    }
    const bool sorting = change == Change::sort || change == Change::descending;
    std::vector<std::string_view> rows;
    std::unordered_set<std::string_view> seen;
    auto input = text;
    size_t number = 0;
    bool blank = false;
    do {
        auto [body,end] = take_line(input);
        if (sorting || change == Change::unique) {
            if (rows.size() + seen.size() >= 2000000) throw Error(L"정렬과 중복 제거는 200만 줄 이내로 나눠 선택하세요.");
            if (sorting) { rows.push_back(body); continue; }
            if (!seen.insert(body).second) {
                if (input.empty() && end.empty() && !out.empty()) {
                    if (out.ends_with("\r\n")) out.resize(out.size() - 2);
                    else out.pop_back();
                }
                continue;
            }
        }
        if (change == Change::trim) body = body.substr(0, body.find_last_not_of(" \t") + 1);
        if (change == Change::blanks) {
            const bool empty = body.find_first_not_of(" \t") == body.npos;
            if (blank && empty) continue;
            blank = empty;
        }
        if (!end.empty() && (change == Change::lf || change == Change::crlf))
            end = change == Change::lf ? "\n" : "\r\n";
        if (change >= Change::heading1) {
            auto n = body.find_first_not_of(" \t");
            if (n == body.npos) n = body.size();
            append(body.substr(0,n));
            body.remove_prefix(n);
            if (change <= Change::heading3) {
                const size_t hashes = body.find_first_not_of('#');
                if (hashes >= 1 && hashes <= 6 && (body[hashes] == ' ' || body[hashes] == '\t'))
                    body.remove_prefix(hashes + 1);
                append(change == Change::heading1 ? "# " : change == Change::heading2 ? "## " : "### ");
            } else if (change == Change::ordered) append(std::to_string(++number) + ". ");
            else append(change == Change::bullet ? "- " : "> ");
        }
        append(body);
        append(end);
    } while (!input.empty());
    if (sorting) {
        if (change == Change::sort) std::sort(rows.begin(), rows.end());
        else std::sort(rows.rbegin(), rows.rend());
        for (auto row : rows) {
            append(row);
            append(take_line(text).end);
        }
    }
    return out;
}

std::vector<Heading> headings(std::string_view text) {
    std::vector<Heading> result;
    char fence{};
    size_t fenceSize{}, line{};
    while (!text.empty()) {
        auto body = take_line(text).body;
        ++line;
        const auto first = body.find_first_not_of(' ');
        if (first > 3) continue;
        body.remove_prefix(first);
        const char ch = body.front();
        if (ch == '~' || ch == char(96)) {
            const size_t size = std::min(body.find_first_not_of(ch), body.size());
            if (!fence && size >= 3) { fence = ch; fenceSize = size; }
            else if (ch == fence && size >= fenceSize && body.find_first_not_of(" \t", size) == body.npos) fence = 0;
            continue;
        }
        if (fence || ch != '#') continue;
        const auto level = body.find_first_not_of('#');
        if (level > 6 || (body[level] != ' ' && body[level] != '\t')) continue;
        auto title = body.find_first_not_of(" \t", level);
        if (title == body.npos) continue;
        if (result.size() == 100000) throw Error(L"제목이 10만 개를 초과합니다.");
        result.push_back({line, static_cast<unsigned>(level), body.substr(title)});
    }
    return result;
}
}
