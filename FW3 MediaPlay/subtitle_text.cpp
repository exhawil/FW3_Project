#include "subtitle_text.hpp"

#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fw3::media {
namespace {
using View = std::string_view;
struct Cue { long long start{}, end{}; std::string text; };
constexpr long long maxTime = 999LL * 3600000;

View trim(View value) {
    const auto start = value.find_first_not_of(" \r\n\t");
    if (start == View::npos) return {};
    return value.substr(start, value.find_last_not_of(" \r\n\t") - start + 1);
}

char lower(char ch) {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

bool equals(View a, View b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](char x, char y) { return lower(x) == lower(y); });
}

std::string utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int size = static_cast<int>(text.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (!count) return {};
    std::string result(static_cast<size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, result.data(), count, nullptr, nullptr);
    return result;
}

void append_code_point(std::string& out, unsigned code) {
    if (!code || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return;
    if (code < 0x80) out += static_cast<char>(code);
    else if (code < 0x800) {
        out += static_cast<char>(0xc0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else {
        if (code >= 0x10000) out += static_cast<char>(0xf0 | (code >> 18));
        out += static_cast<char>((code < 0x10000 ? 0xe0 : 0x80) | ((code >> 12) & (code < 0x10000 ? 0x0f : 0x3f)));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    }
}

void append_literal(std::string& out, char ch) {
    if (ch == '{' || ch == '}') out += '\\';
    if (ch == '\\') {
        out += "\\\xE2\x80\x8B";
        return;
    }
    out += ch;
}

std::string markup_to_ass(View text, bool sami) {
    std::string result;
    bool space = false;
    while (!text.empty()) {
        const char ch = text.front();
        if (ch == '<' && text.find('>') != View::npos) {
            const size_t close = text.find('>');
            const View tag = trim(text.substr(1, close - 1));
            const View name = tag.substr(0, tag.find_first_of(" \t"));
            if (equals(name, "br") || equals(name, "br/")) result += "\\N", space = false;
            else if (equals(name, "i") || equals(name, "/i")) result += name.front() == '/' ? "{\\i0}" : "{\\i1}";
            else if (equals(name, "b") || equals(name, "/b")) result += name.front() == '/' ? "{\\b0}" : "{\\b1}";
            else if (equals(name, "u") || equals(name, "/u")) result += name.front() == '/' ? "{\\u0}" : "{\\u1}";
            text.remove_prefix(close + 1);
            continue;
        }
        if (ch == '&') {
            const size_t end = text.find(';');
            if (end != View::npos && end <= 12) {
                const View entity = text.substr(1, end - 1);
                unsigned code{};
                if (equals(entity, "nbsp")) code = ' ';
                else if (equals(entity, "amp")) code = '&';
                else if (equals(entity, "lt")) code = '<';
                else if (equals(entity, "gt")) code = '>';
                else if (equals(entity, "quot")) code = '"';
                else if (equals(entity, "apos")) code = '\'';
                else if (!entity.empty() && entity.front() == '#') {
                    View digits = entity.substr(1);
                    const bool hex = !digits.empty() && lower(digits.front()) == 'x';
                    if (hex) digits.remove_prefix(1);
                    const auto converted = std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
                    if (converted.ec != std::errc{} || converted.ptr != digits.data() + digits.size()) code = 0;
                }
                if (code) {
                    if (code < 128) append_literal(result, static_cast<char>(code));
                    else append_code_point(result, code);
                    text.remove_prefix(end + 1);
                    space = code == ' ';
                    continue;
                }
            }
        }
        if (ch == '\n' && !sami) result += "\\N", space = false;
        else if (ch == '\n' || ch == '\r' || ch == ' ' || ch == '\t') {
            if (!space && !result.empty()) result += ' ';
            space = true;
        } else {
            append_literal(result, ch);
            space = false;
        }
        text.remove_prefix(1);
    }
    const View body = trim(result);
    return std::string(body);
}

View attribute(View tag, View wanted) {
    while (!tag.empty()) {
        tag = trim(tag);
        const auto nameEnd = tag.find_first_of(" =\t\r\n");
        if (nameEnd == View::npos) break;
        const auto name = tag.substr(0, nameEnd);
        tag = trim(tag.substr(nameEnd));
        if (tag.empty() || tag.front() != '=') continue;
        tag = trim(tag.substr(1));
        if (tag.empty()) break;
        const char quote = tag.front() == '"' || tag.front() == '\'' ? tag.front() : '\0';
        if (quote) tag.remove_prefix(1);
        const auto end = quote ? tag.find(quote) : tag.find_first_of(" \r\n\t");
        if (equals(name, wanted)) return tag.substr(0, end);
        if (end == View::npos) break;
        tag.remove_prefix(end + (quote != 0));
    }
    return {};
}

View preferred_sami_text(View body, View& preferredClass) {
    View first{}, match{};
    View firstClass{};
    size_t position = 0;
    while ((position = body.find('<', position)) != View::npos) {
        const auto end = body.find('>', position + 1);
        if (end == View::npos) break;
        const View tag = trim(body.substr(position + 1, end - position - 1));
        position = end + 1;
        if (!equals(tag.substr(0, tag.find_first_of(" \t\r\n")), "p")) continue;
        const View id = attribute(tag, "class");
        auto next = position;
        for (; (next = body.find('<', next)) != View::npos; ++next) {
            const View lookahead = trim(body.substr(next + 1));
            if (!lookahead.empty() && ((lower(lookahead[0]) == 'p' &&
                    (lookahead.size() == 1 || View(" >\t\r\n").find(lookahead[1]) != View::npos)) ||
                    (lookahead.size() >= 2 && equals(lookahead.substr(0, 2), "/p")))) break;
        }
        const View text = body.substr(position, next == View::npos ? View::npos : next - position);
        if (first.data() == nullptr) {
            first = text;
            firstClass = id;
        }
        if (!preferredClass.empty() && equals(id, preferredClass)) return text;
        if (preferredClass.empty() && (equals(id, "KRCC") || equals(id, "KORCC") || equals(id, "KO-KR"))) {
            preferredClass = id;
            return text;
        }
        if (id.empty()) match = text;
    }
    if (preferredClass.empty()) preferredClass = firstClass;
    if (!preferredClass.empty() && !equals(preferredClass, firstClass)) return match;
    return first.data() == nullptr ? body : first;
}

std::vector<Cue> sami_cues(View text) {
    std::vector<Cue> output;
    size_t position = 0, content = 0;
    long long previous = -1;
    View preferredClass;
    while ((position = text.find('<', position)) != View::npos) {
        const auto end = text.find('>', position + 1);
        if (end == View::npos) break;
        const View tag = trim(text.substr(position + 1, end - position - 1));
        if (equals(tag.substr(0, tag.find_first_of(" \t\r\n")), "sync")) {
            const auto number = attribute(tag, "start");
            long long start{};
            if (!number.empty()) {
                const auto result = std::from_chars(number.data(), number.data() + number.size(), start);
                if (result.ec == std::errc{} && start >= 0 && start <= maxTime) {
                    if (previous >= 0 && start > previous) {
                        auto value = markup_to_ass(preferred_sami_text(text.substr(content, position - content), preferredClass), true);
                        if (!value.empty()) output.push_back({previous, start, std::move(value)});
                    }
                    content = end + 1;
                    previous = start;
                }
            }
        }
        position = end + 1;
    }
    if (previous >= 0) {
        auto value = markup_to_ass(preferred_sami_text(text.substr(content), preferredClass), true);
        if (!value.empty()) output.push_back({previous, previous + 5000, std::move(value)});
    }
    return output;
}

long long timestamp(View input) {
    input = trim(input);
    if (input.empty()) return -1;
    long long fields[4]{};
    int count = 0;
    while (!input.empty()) {
        if (count == 4) return -1;
        auto result = std::from_chars(input.data(), input.data() + input.size(), fields[count]);
        if (result.ec != std::errc{} || fields[count] < 0 || fields[count] > 999) return -1;
        ++count;
        input.remove_prefix(static_cast<size_t>(result.ptr - input.data()));
        if (input.empty() || input.front() == ' ' || input.front() == '\t') break;
        const auto separator = input.front();
        if (separator != ':' && separator != '.' && separator != ',') return -1;
        input.remove_prefix(1);
    }
    if (count < 3 || fields[count - 2] >= 60 || (count == 4 && fields[count - 3] >= 60)) return -1;
    return fields[count - 1] + 1000 * (fields[count - 2] + 60 * fields[count - 3] + (count == 4 ? 3600 * fields[0] : 0));
}

View line(View& input) {
    const size_t end = input.find('\n');
    const View first = input.substr(0, end);
    input.remove_prefix(end == View::npos ? input.size() : end + 1);
    return trim(first);
}

std::vector<Cue> text_cues(View input) {
    std::vector<Cue> output;
    while (!input.empty()) {
        const View header = line(input);
        const auto separator = header.find("-->");
        if (separator == View::npos) continue;
        const auto start = timestamp(header.substr(0, separator));
        const auto end = timestamp(header.substr(separator + 3));
        std::string body;
        while (!input.empty()) {
            const View item = line(input);
            if (item.empty()) break;
            if (!body.empty()) body += '\n';
            body += item;
        }
        if (start >= 0 && end > start && !body.empty())
            output.push_back({start, end, markup_to_ass(body, false)});
    }
    return output;
}

void format_time(char (&value)[32], long long time) {
    sprintf_s(value, "%lld:%02lld:%02lld.%02lld", time / 3600000, time / 60000 % 60, time / 1000 % 60, time / 10 % 100);
}
}

static std::string read_subtitle_text(const std::filesystem::path& path) {
    constexpr std::streamsize limit = 16 * 1024 * 1024;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto size = file.tellg();
    if (size <= 0 || size > limit) return {};
    std::string bytes(static_cast<size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), size)) return {};
    const View text(bytes);
    if (text.starts_with("\xef\xbb\xbf")) return bytes.substr(3);
    const bool le = text.starts_with("\xff\xfe"), be = text.starts_with("\xfe\xff");
    if (le || be) {
        if (bytes.size() % 2) return {};
        std::wstring wide;
        wide.reserve(bytes.size() / 2 - 1);
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const auto low = static_cast<unsigned char>(bytes[le ? i : i + 1]);
            const auto high = static_cast<unsigned char>(bytes[le ? i + 1 : i]);
            wide.push_back(static_cast<wchar_t>((high << 8) | low));
        }
        return utf8(wide);
    }
    const int length = static_cast<int>(bytes.size());
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), length, nullptr, 0)) return bytes;
    for (const UINT code : {949u, static_cast<UINT>(CP_ACP)}) {
        const int count = MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, bytes.data(), length, nullptr, 0);
        if (!count) continue;
        std::wstring wide(static_cast<size_t>(count), L'\0');
        MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, bytes.data(), length, wide.data(), count);
        return utf8(wide);
    }
    return {};
}

std::string_view subtitle_ass_header() noexcept {
    return
        "[Script Info]\nScriptType: v4.00+\nPlayResX: 1280\nPlayResY: 720\nWrapStyle: 0\nScaledBorderAndShadow: yes\n"
        "[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
        "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, "
        "MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Segoe UI,37,&H00FFFFFF,&H000000FF,&H00000000,&H70000000,0,0,0,0,100,100,0,0,1,2,1,2,24,24,34,1\n"
        "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";
}

std::string subtitle_ass_text(std::string_view text) {
    return markup_to_ass(text, false);
}

static std::string make_styled_subtitles(std::string_view text, bool sami) {
    const auto cues = sami ? sami_cues(text) : text_cues(text);
    if (cues.empty()) return {};
    std::string output(subtitle_ass_header());
    const auto hash = [](const Cue* cue) noexcept {
        auto value = std::hash<std::string_view>{}(cue->text);
        for (const auto time : {cue->start, cue->end})
            value ^= std::hash<long long>{}(time) + 0x9e3779b9u + (value << 6) + (value >> 2);
        return value;
    };
    const auto same = [](const Cue* first, const Cue* second) noexcept {
        return first->start == second->start && first->end == second->end && first->text == second->text;
    };
    std::unordered_set<const Cue*, decltype(hash), decltype(same)> emitted;
    for (const auto& cue : cues) {
        if (!emitted.insert(&cue).second) continue;
        char start[32], end[32];
        format_time(start, cue.start);
        format_time(end, (cue.end + 9) / 10 * 10);
        output += "Dialogue: 0,";
        output += start;
        output += ',';
        output += end;
        output += ",Default,,0,0,0,,";
        output += cue.text;
        output += '\n';
    }
    return output;
}
namespace {
}

AssSubtitle read_ass_subtitle(const std::filesystem::path& path) {
    const auto type = subtitle_type(path.native());
    if (type == SubtitleType::unknown) return {};
    auto text = read_subtitle_text(path);
    if (type != SubtitleType::ass && !text.empty()) text = make_styled_subtitles(text, type == SubtitleType::sami);
    return {std::move(text), type != SubtitleType::ass};
}

}

