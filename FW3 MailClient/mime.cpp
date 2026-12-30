#include "mail.hpp"
#include "Fw3MailDate.hpp"
#include "mail_quote_headers.hpp"
#include "Fw3MailDocument.hpp"
#include "Fw3MailRecipients.hpp"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace mail {
namespace {
std::string_view trim(std::string_view value) {
    constexpr std::string_view spaces = " \t\r\n";
    const auto start = value.find_first_not_of(spaces);
    if (start == value.npos) return {};
    return value.substr(start, value.find_last_not_of(spaces) - start + 1);
}
std::string lower(std::string_view value) {
    std::string out(value);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::string clean(std::string_view value) {
    std::string out(trim(value));
    for (auto& c : out) if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
    return out;
}
bool ascii(std::string_view value) {
    return std::ranges::all_of(value, [](unsigned char c) { return c >= 32 && c < 127; });
}
std::string dequote(std::string_view value, char marker = '=', bool word = false) {
    std::string out;
    out.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (word && value[i] == '_') { out += ' '; continue; }
        if (value[i] == marker && i + 1 < value.size()) {
            if (!word && marker == '=' && value[i + 1] == '\n') { ++i; continue; }
            if (!word && marker == '=' && value.substr(i + 1, 2) == "\r\n") { i += 2; continue; }
            if (i + 2 < value.size()) {
                unsigned byte{};
                const auto* begin = value.data() + i + 1;
                const auto result = std::from_chars(begin, begin + 2, byte, 16);
                if (result.ec == std::errc{} && result.ptr == begin + 2) {
                    out += static_cast<char>(byte);
                    i += 2;
                    continue;
                }
            }
        }
        out += value[i];
    }
    return out;
}
std::string charset(std::string_view bytes, std::string_view encoding) {
    if (bytes.empty()) return {};
    auto name = lower(trim(encoding));
    UINT cp = CP_UTF8;
    if (name == "iso-8859-1" || name == "latin1") cp = 28591;
    else if (name == "iso-2022-kr") cp = 50225;
    else if (name == "euc-kr" || name == "ks_c_5601-1987" || name == "ks_c_5601-1989" || name == "x-windows-949" || name == "cp949") cp = 949;
    else if (name == "shift_jis" || name == "shift-jis" || name == "cp932") cp = 932;
    else if (name == "euc-jp") cp = 51932;
    else if (name == "iso-2022-jp") cp = 50220;
    else if (name == "gb18030") cp = 54936;
    else if (name == "gbk" || name == "gb2312") cp = 936;
    else if (name == "big5") cp = 950;
    else if (name == "koi8-r") cp = 20866;
    else if (name == "utf-16" || name == "utf-16le" || name == "utf-16be") {
        bool big = name.ends_with("be");
        if (bytes.starts_with("\xfe\xff") || bytes.starts_with("\xff\xfe")) {
            big = bytes.starts_with("\xfe\xff");
            bytes.remove_prefix(2);
        }
        std::wstring chars;
        for (size_t i = 0; i + 1 < bytes.size(); i += 2)
            chars += static_cast<wchar_t>((static_cast<unsigned char>(bytes[i + !big]) << 8)
                                      | static_cast<unsigned char>(bytes[i + big]));
        return utf8(chars);
    } else if (name.starts_with("windows-") || name.starts_with("iso-8859-") || name.starts_with("cp")) {
        const bool iso = name.starts_with("iso-");
        const auto start = name.data() + (iso ? 9 : name.starts_with("cp") ? 2 : 8);
        unsigned code{};
        if (std::from_chars(start, name.data() + name.size(), code).ec == std::errc{})
            cp = iso ? 28590 + code : code;
    }
    const auto convert = [bytes](UINT code, DWORD flags) {
        const auto length = static_cast<int>(bytes.size());
        const int count = MultiByteToWideChar(code, flags, bytes.data(), length, nullptr, 0);
        std::wstring out(count, L'\0');
        if (count) MultiByteToWideChar(code, flags, bytes.data(), length, out.data(), count);
        return out;
    };
    if (cp == CP_UTF8 && bytes.starts_with("\xef\xbb\xbf")) {
        bytes.remove_prefix(3);
        return charset(bytes, "utf-8");
    }
    auto result = convert(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0);
    if (result.empty()) result = convert(1252, 0);
    return utf8(result);
}
std::string decode_words(std::string_view value) {
    std::string out;
    bool previous = false;
    while (!value.empty()) {
        const auto start = value.find("=?");
        if (start == value.npos) { out += value; break; }
        const auto encoding = value.find('?', start + 2);
        const auto end = encoding == value.npos ? value.npos : value.find("?=", encoding + 3);
        if (end != value.npos && value[encoding + 2] == '?') {
            try {
                const char kind = static_cast<char>(std::tolower(static_cast<unsigned char>(value[encoding + 1])));
                const auto payload = value.substr(encoding + 3, end - encoding - 3);
                if (kind != 'b' && kind != 'q') throw std::runtime_error("Unrecognized encoded word");
                const auto decoded = charset(kind == 'b' ? unbase64(payload) : dequote(payload, '=', true),
                                             value.substr(start + 2, encoding - start - 2));
                if (!previous || !trim(value.substr(0, start)).empty()) out += value.substr(0, start);
                out += decoded;
                value.remove_prefix(end + 2);
                previous = true;
                continue;
            } catch (const std::runtime_error&) {}
        }
        out += value.substr(0, start + 2);
        value.remove_prefix(start + 2);
        previous = false;
    }
    return charset(out, "utf-8");
}
using Headers = std::map<std::string, std::string, std::less<>>;
std::string header(const Headers& headers, std::string_view key) {
    const auto found = headers.find(key);
    return found == headers.end() ? std::string{} : found->second;
}
Headers read_headers(std::string_view& bytes) {
    Headers out;
    std::string name;
    size_t total = 0;
    while (!bytes.empty()) {
        const auto next = bytes.find('\n');
        const auto line = bytes.substr(0, next);
        bytes.remove_prefix(next == bytes.npos ? bytes.size() : next + 1);
        total += line.size() + 1;
        if (total > maxMailHeaderBytes) throw std::runtime_error("Mail header exceeds size limit");
        if (line.empty() || line == "\r") break;
        if (line[0] == ' ' || line[0] == '\t') {
            if (!name.empty()) out[name] += " " + std::string(trim(line));
            continue;
        }
        const auto colon = line.find(':');
        if (colon == line.npos || colon == 0 || line.substr(0, colon).find_first_of(" \r\t") != line.npos) {
            if (out.empty()) bytes = std::string_view(line.data(), line.size() + (next == bytes.npos ? 0 : 1) + bytes.size());
            break;
        }
        name = lower(line.substr(0, colon));
        out.try_emplace(name, trim(line.substr(colon + 1)));
    }
    return out;
}
struct ContentType {
    std::string value;
    Headers params;
    explicit ContentType(std::string_view text) : value(lower(trim(text.substr(0, text.find(';'))))) {
        auto semi = text.find(';');
        while (semi != text.npos) {
            text = trim(text.substr(semi + 1));
            const auto equal = text.find('=');
            if (equal == text.npos) break;
            const auto key = lower(trim(text.substr(0, equal)));
            text = trim(text.substr(equal + 1));
            std::string param;
            if (text.starts_with('"')) {
                size_t i = 1;
                for (; i < text.size() && text[i] != '"'; ++i) {
                    if (text[i] == '\\' && i + 1 < text.size()) ++i;
                    param += text[i];
                }
                text.remove_prefix(std::min(i + 1, text.size()));
            } else {
                const auto end = text.find(';');
                param = trim(text.substr(0, end));
                text.remove_prefix(end == text.npos ? text.size() : end);
            }
            params.try_emplace(key, std::move(param));
            semi = text.find(';');
        }
    }
    std::string parameter(std::string_view key) const {
        const std::string name(key);
        auto encoded = header(params, name + '*');
        if (encoded.empty()) {
            for (unsigned i = 0; i < 100; ++i) {
                const auto segment = name + '*' + std::to_string(i);
                auto part = header(params, segment + '*');
                if (part.empty()) part = header(params, segment);
                if (part.empty()) break;
                encoded += part;
            }
        }
        if (!encoded.empty()) {
            const auto first = encoded.find('\'');
            const auto second = first == encoded.npos ? encoded.npos : encoded.find('\'', first + 1);
            if (second != encoded.npos)
                return charset(dequote(encoded.substr(second + 1), '%'), encoded.substr(0, first));
            return decode_words(encoded);
        }
        return decode_words(header(params, name));
    }
};

struct ImageAttributes { std::string_view source, sourceSet, alternative; unsigned width{}, height{}; };

ImageAttributes image_attributes(std::string_view attributes) {
    ImageAttributes result;
    constexpr auto spaces = " \t\r\n";
    while (!attributes.empty()) {
        const auto first = attributes.find_first_not_of(spaces);
        if (first == attributes.npos) break;
        attributes.remove_prefix(first);
        const auto end = attributes.find_first_of("= \t\r\n");
        if (end == attributes.npos) break;
        const auto name = lower(attributes.substr(0,end));
        attributes.remove_prefix(end + (end == 0));
        const auto next = attributes.find_first_not_of(spaces);
        if (next == attributes.npos) break;
        attributes.remove_prefix(next);
        if (!attributes.starts_with('=')) continue;
        attributes = trim(attributes.substr(1));
        if (attributes.empty()) break;
        const bool quoted = attributes.front() == '"' || attributes.front() == '\'';
        const auto stop = quoted ? attributes.find(attributes.front(),1) : attributes.find_first_of(spaces);
        const auto value = quoted ? attributes.substr(1,stop == attributes.npos ? stop : stop - 1) : attributes.substr(0,stop);
        if (name == "src" && result.source.empty()) {
            result.source = value;
            if (!quoted && stop == attributes.npos && result.source.ends_with('/'))
                result.source.remove_suffix(1);
        }
        if (name == "srcset" && result.sourceSet.empty()) result.sourceSet = value;
        if (name == "width" || name == "height") {
            auto& dimension = name == "width" ? result.width : result.height;
            auto digits = value;
            if (!quoted && stop == attributes.npos && digits.ends_with('/')) digits.remove_suffix(1);
            if (!digits.empty() && digits.size() <= 4) {
                unsigned pixels{};
                const auto parsed = std::from_chars(digits.data(),digits.data()+digits.size(),pixels);
                if (!dimension && parsed.ec == std::errc{} && parsed.ptr == digits.data()+digits.size()) dimension = pixels;
            }
        }
        if (name == "alt") result.alternative = value;
        if (stop == attributes.npos) break;
        attributes.remove_prefix(stop + (quoted ? 1 : 0));
    }
    return result;
}

void visit_image_candidates(std::string_view value,const std::function<void(std::string_view)>& visit) {
    constexpr std::string_view whitespace = " \t\r\n\f";
    while (!value.empty()) {
        const auto start = value.find_first_not_of(" ,\t\r\n\f");
        if (start == value.npos) break;
        value.remove_prefix(start);
        auto url = value.substr(0,value.find_first_of(whitespace));
        value.remove_prefix(url.size());
        if (url.ends_with(',')) {
            url = url.substr(0,url.find_last_not_of(',')+1);
            visit(url);
            continue;
        }
        // Commas inside a URL (including data: URLs) or a parenthesized descriptor are not separators.
        visit(url);
        bool parenthesized = false;
        size_t end = 0;
        for (; end < value.size(); ++end) {
            const auto ch = value[end];
            if (ch == '(') parenthesized = true;
            else if (ch == ')') parenthesized = false;
            else if (ch == ',' && !parenthesized) break;
        }
        value.remove_prefix(std::min(end+1,value.size()));
    }
}

std::string html_text(std::string_view html,
                      const std::function<void(std::string_view,unsigned,unsigned,std::string&)>& image = {},
                      std::vector<HtmlColorSpan>* colors = nullptr,
                      const std::function<void(std::string_view)>& imageCandidate = {},
                      const std::function<void(size_t,size_t,std::string_view)>& headerBlock = {}) {
    std::string out;
    std::string skip;
    bool preformatted = false;
    HtmlColorSpan active{};
    std::vector<HtmlColorSpan> spans;
    struct Block { bool paragraph; size_t begin, text, revision; };
    std::vector<Block> blocks;
    size_t layoutRevision = 0;
    const auto finish_color = [&] {
        const auto end = out.size();
        if (colors && colors->size() < 256 && end <= 65536 && end > active.start &&
            (active.foreground != UINT32_MAX || active.background != UINT32_MAX)) {
            active.end = end;
            colors->push_back(active);
        }
        active.start = out.size();
    };
    const auto paragraph = [&] {
        if (!out.empty() && out.back() != '\n') out += '\n';
    };
    for (size_t i = 0; i < html.size();) {
        if (html[i] == '<') {
            if (html.substr(i).starts_with("<!--")) {
                const auto close = html.find("-->",i + 4);
                if (close == html.npos) break;
                i = close + 3;
                continue;
            }
            auto end = html.find_first_of(">\"'", i + 1);
            while (end != html.npos && html[end] != '>') {
                end = html.find(html[end],end + 1);
                if (end != html.npos) end = html.find_first_of(">\"'",end + 1);
            }
            if (end == html.npos) break;
            const auto fullTag = trim(html.substr(i + 1, end - i - 1));
            const auto tag = fullTag.substr(0, fullTag.find_first_of(" /\\\t\r\n", fullTag.starts_with('/') ? 1 : 0));
            const auto name = lower(tag);
            if (!skip.empty()) {
                if (name == "/" + skip) skip.clear();
                i = end + 1;
                continue;
            }
            if (name == "script" || name == "style" || name == "head" || name == "title") {
                skip = name;
                i = end + 1;
                continue;
            }
            if (colors && skip.empty() && name == "span" && spans.size() < 64) {
                finish_color();
                spans.push_back(active);
                const auto attr = trim(fullTag.substr(tag.size()));
                for (const auto& [prefix,channel] : {
                    std::pair{std::string_view("style=\"color:#"),&active.foreground},
                    std::pair{std::string_view("style=\"background-color:#"),&active.background}}) {
                    if (!attr.starts_with(prefix) || attr.size() != prefix.size()+7 || attr.back() != '"') continue;
                    const auto digits = attr.substr(prefix.size(),6);
                    unsigned rgb{};
                    const auto last = digits.data()+digits.size();
                    const auto parsed = std::from_chars(digits.data(),last,rgb,16);
                    if (parsed.ec == std::errc{} && parsed.ptr == last)
                        *channel = RGB(rgb >> 16,(rgb >> 8)&255,rgb&255);
                }
            } else if (colors && skip.empty() && name == "/span" && !spans.empty()) {
                finish_color();
                active = spans.back();
                active.start = out.size();
                spans.pop_back();
            }
            if (name == "pre") preformatted = true;
            if (name == "/pre") preformatted = false;
            if (headerBlock) {
                if (name == "img" || name == "svg" || name == "picture" || name == "table" ||
                    name == "video" || name == "object" || name == "iframe" || name == "v:shape" ||
                    name == "v:imagedata" || name == "input" || name == "hr" ||
                    ((name == "p" || name == "div") && fullTag.find("background") != fullTag.npos))
                    ++layoutRevision;
                if (name == "p" || name == "div") {
                    if (blocks.size() < 64) blocks.push_back({name == "p",i,out.size(),layoutRevision});
                    else { blocks.clear(); ++layoutRevision; }
                } else if (!blocks.empty() && (name == "/p" || name == "/div")) {
                    const auto block = blocks.back();
                    blocks.pop_back();
                    if (block.paragraph != (name == "/p")) blocks.clear();
                    else if (block.revision == layoutRevision && out.size() - block.text <= 32768)
                        headerBlock(block.begin,end+1,std::string_view(out).substr(block.text));
                }
            }
            if (name == "br") {
                if (!out.empty() && !out.ends_with("\n\n")) out += '\n';
            } else if (name == "p" || name == "/p" || name == "div" || name == "/div" ||
                       name == "tr" || name == "/tr" || name == "li" || name == "/li" || name == "hr" ||
                       name == "blockquote" || name == "/blockquote" || name == "pre" || name == "/pre" ||
                       (name.size() == 3 && name.starts_with("/h") && name.back() >= '1' && name.back() <= '6')) {
                paragraph();
            } else if ((name == "/td" || name == "/th") && !out.empty() &&
                       std::string_view(" \t\r\n").find(out.back()) == std::string_view::npos) {
                out += ' ';
            }
            if (name == "img" || (imageCandidate && name == "source")) {
                const auto attributes = image_attributes(fullTag.substr(tag.size()));
                if (imageCandidate && !attributes.sourceSet.empty()) visit_image_candidates(attributes.sourceSet,imageCandidate);
                if (name == "img" && image && !attributes.source.empty())
                    image(attributes.source,attributes.width,attributes.height,out);
                if (name == "img" && !attributes.alternative.empty() &&
                    (attributes.source.starts_with("https://") || attributes.source.starts_with("http://")) &&
                    attributes.width != 1 && attributes.height != 1) {
                    if (!out.empty() && out.back() != '\n' && out.back() != ' ') out += ' ';
                    out += attributes.alternative;
                    out += ' ';
                }
            }
            i = end + 1;
            continue;
        }
        if (!skip.empty()) { ++i; continue; }
        const auto end = html[i] == '&' ? html.find(';', i + 1) : html.npos;
        if (end != html.npos && end - i <= 12) {
            const auto entity = html.substr(i + 1, end - i - 1);
            if (entity == "amp") out += '&';
            else if (entity == "lt") out += '<';
            else if (entity == "gt") out += '>';
            else if (entity == "quot") out += '"';
            else if (entity == "apos" || entity == "#39") out += '\'';
            else if (entity == "nbsp") out += ' ';
            else if (entity.starts_with('#')) {
                const bool hex = entity.starts_with("#x") || entity.starts_with("#X");
                unsigned code{};
                const auto parsed = std::from_chars(entity.data() + (hex ? 2 : 1), entity.data() + entity.size(), code, hex ? 16 : 10);
                if (parsed.ec == std::errc{} && parsed.ptr == entity.data() + entity.size() && code > 0 && code <= 0x10ffff) {
                    if (code <= 0xffff) out += utf8(std::wstring(1, static_cast<wchar_t>(code)));
                    else {
                        code -= 0x10000;
                        out += utf8(std::wstring{static_cast<wchar_t>(0xd800 + (code >> 10)),
                                                 static_cast<wchar_t>(0xdc00 + (code & 1023))});
                    }
                }
            } else { out += html.substr(i, end - i + 1); }
            i = end + 1;
            continue;
        }
        const char c = html[i++];
        if (preformatted || (c != '\r' && c != '\n' && c != '\t' && c != ' ')) out += c;
        else if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
    }
    finish_color();
    return out;
}

std::string strip_id(std::string_view value) {
    value = trim(value);
    if (value.size() >= 2 && value.front() == '<' && value.back() == '>') {
        value.remove_prefix(1);
        value.remove_suffix(1);
    }
    return std::string(value);
}

uint32_t little(std::string_view bytes, size_t count) {
    uint32_t result{};
    for (size_t i = 0; i < count; ++i)
        result |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[i])) << (i * 8);
    return result;
}

struct MapiValue {
    unsigned type{};
    std::string_view data;
};

bool mapi_properties(std::string_view data, std::map<unsigned, MapiValue>& properties) {
    const auto take = [&](size_t count, std::string_view& value) {
        if (count > data.size()) return false;
        value = data.substr(0, count);
        data.remove_prefix(count);
        return true;
    };
    const auto number = [&](uint32_t& value) {
        std::string_view bytes;
        if (!take(4, bytes)) return false;
        value = little(bytes, 4);
        return true;
    };
    const auto aligned = [&](size_t count, std::string_view& value) {
        std::string_view bytes;
        if (count > data.size() || !take((count + 3) & ~size_t(3), bytes)) return false;
        value = bytes.substr(0, count);
        return true;
    };
    uint32_t count{};
    if (!number(count) || count > data.size() / 4) return false;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t tag{};
        if (!number(tag)) return false;
        const auto id = tag >> 16;
        std::string_view value;
        if (id >= 0x8000) {
            uint32_t kind{}, size{};
            if (!take(16, value) || !number(kind) || !number(size) ||
                (kind == 1 ? !aligned(size, value) : kind != 0)) return false;
        }
        const bool multiple = (tag & 0x1000) != 0;
        const auto type = tag & 0xefff;
        const bool variable = type == 0x0d || type == 0x1e || type == 0x1f || type == 0x102;
        uint32_t values = 1;
        if ((multiple || variable) && (!number(values) || values > data.size() / 4 + 1)) return false;
        size_t scalar{};
        switch (type) {
        case 0: case 1: break;
        case 2: case 0x0b: scalar = 2; break;
        case 3: case 4: case 0xa: scalar = 4; break;
        case 5: case 6: case 7: case 0x14: case 0x40: scalar = 8; break;
        case 0x48: scalar = 16; break;
        case 0x0d: case 0x1e: case 0x1f: case 0x102: break;
        default: return false;
        }
        for (uint32_t j = 0; j < values; ++j) {
            uint32_t size = static_cast<uint32_t>(scalar);
            if ((variable && !number(size)) || !aligned(size, value)) return false;
            if (!multiple && (id == 0x1000 || id == 0x1009 || id == 0x1013 || id == 0x3fde || id == 0x3701 ||
                id == 0x3704 || id == 0x3707 || id == 0x370e || id == 0x3712 || id == 0x3713))
                properties.insert_or_assign(id, MapiValue{type, value});
        }
    }
    return true;
}

std::string_view cstring(std::string_view value) {
    return value.substr(0, value.find('\0'));
}

std::string mapi_text(MapiValue value, unsigned codepage) {
    if (value.type == 0x1f) {
        while (value.data.size() >= 2 && value.data.ends_with(std::string_view("\0\0", 2)))
            value.data.remove_suffix(2);
        return charset(value.data, "utf-16le");
    }
    if (value.type == 0x1e || value.type == 0x102)
        return charset(cstring(value.data), "cp" + std::to_string(codepage));
    return {};
}

std::string decode_html(std::string_view bytes, std::string declared) {
    if (bytes.starts_with("\xff\xfe") || bytes.starts_with("\xfe\xff"))
        return charset(bytes, "utf-16");
    if (bytes.starts_with("\xef\xbb\xbf")) return charset(bytes, "utf-8");
    if (declared.empty()) {
        const auto head = lower(bytes.substr(0, 8192));
        if (const auto at = head.find("charset="); at != head.npos) {
            auto value = trim(std::string_view(head).substr(at + 8));
            if (!value.empty() && (value.front() == '"' || value.front() == '\'')) value.remove_prefix(1);
            declared = value.substr(0, value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-"));
        }
    }
    return charset(bytes, declared);
}

// Preserve the original stream as well as any body and by-value attachments we can decode.
void read_tnef(Message& message, std::string_view bytes, bool attachments) {
    if (bytes.size() < 6 || little(bytes, 4) != 0x223e9f78) return;
    bytes.remove_prefix(6);
    struct AttachmentParts {
        std::string_view name, data, properties;
        bool hasData{};
    } part;
    std::string_view body, messageProperties;
    std::vector<AttachmentParts> parts;
    unsigned codepage = 1252;
    const auto finish = [&] {
        if (attachments && (part.hasData || !part.properties.empty())) parts.push_back(part);
        part = {};
    };
    while (!bytes.empty()) {
        if (bytes.size() < 11) return;
        const auto level = bytes[0];
        const auto tag = little(bytes.substr(1), 4);
        const auto size = static_cast<size_t>(little(bytes.substr(5), 4));
        if (size > bytes.size() - 11 || (level != 1 && level != 2)) return;
        const auto value = bytes.substr(9, size);
        uint16_t sum{};
        for (const unsigned char byte : value) sum = static_cast<uint16_t>(sum + byte);
        if (sum != little(bytes.substr(9 + size), 2)) return;
        if (level == 1 && tag == 0x00069007 && value.size() >= 4) codepage = little(value, 4);
        else if (level == 1 && tag == 0x0002800c) body = value;
        else if (level == 1 && tag == 0x00069003) messageProperties = value;
        else if (level == 2 && tag == 0x00069002) finish();
        else if (level == 2 && tag == 0x00018010) part.name = value;
        else if (level == 2 && tag == 0x00069005) part.properties = value;
        else if (level == 2 && tag == 0x0006800f) {
            part.data = value;
            part.hasData = true;
        }
        bytes.remove_prefix(11 + size);
    }
    finish();

    std::map<unsigned, MapiValue> properties;
    if (mapi_properties(messageProperties, properties)) {
        const auto internet = properties[0x3fde].data;
        const auto htmlCodepage = internet.size() >= 4 ? little(internet, 4) : codepage;
        if (message.html.empty()) {
            const auto html = properties[0x1013];
            const auto decoded = html.data.starts_with("\xff\xfe") || html.data.starts_with("\xfe\xff")
                ? html.data : cstring(html.data);
            message.html = html.type == 0x102
                ? decode_html(decoded, "cp" + std::to_string(htmlCodepage)) : mapi_text(html, htmlCodepage);
        }
        if (message.body.empty()) message.body = mapi_text(properties[0x1000], codepage);
        const auto rtf = properties[0x1009];
        if (attachments && rtf.type == 0x102) {
            try {
                message.attachments.push_back({"body.rtf", "application/rtf", decompress_rtf(rtf.data), {}, {}, false, true});
            } catch (const std::runtime_error&) {
                // The undecoded property remains in the original TNEF container.
            }
        }
    }
    if (message.body.empty() && !body.empty())
        message.body = mapi_text({0x1e, body}, codepage);
    for (const auto& item : parts) {
        auto name = mapi_text({0x1e, item.name}, codepage);
        auto payload = item.data;
        bool hasData = item.hasData;
        std::string media, id, location;
        properties.clear();
        if (mapi_properties(item.properties, properties)) {
            if (auto title = mapi_text(properties[0x3707], codepage); !title.empty()) name = std::move(title);
            else if (auto shortName = mapi_text(properties[0x3704], codepage); !shortName.empty()) name = std::move(shortName);
            media = mapi_text(properties[0x370e], codepage);
            id = strip_id(mapi_text(properties[0x3712], codepage));
            location = mapi_text(properties[0x3713], codepage);
            const auto binary = properties[0x3701];
            if (binary.type == 0x102) {
                payload = binary.data;
                hasData = true;
            }
        }
        if (!hasData) continue;
        name = clean(name);
        if (name.empty()) name = "attachment";
        if (media.empty()) media = "application/octet-stream";
        const bool inlinePart = !id.empty() || !location.empty();
        message.attachments.push_back({std::move(name), std::move(media), std::string(payload),
                                       std::move(id), std::move(location), inlinePart, true, SIZE_MAX, Attachment::Tnef::file});
    }
}

struct Part {
    Headers headers;
    std::string_view content;
};

std::vector<Part> multipart(std::string_view bytes, const std::string& boundary) {
    std::vector<Part> parts;
    if (boundary.empty() || boundary.size() > 200) return parts;
    const auto marker = "--" + boundary;
    size_t start = bytes.npos;
    const auto append = [&](std::string_view content) {
        if (content.ends_with("\r\n")) content.remove_suffix(2);
        else if (content.ends_with('\n')) content.remove_suffix(1);
        auto headers = read_headers(content);
        parts.push_back({std::move(headers), content});
    };
    for (size_t pos = 0; pos < bytes.size();) {
        // Base64 never contains '-'. Skip entire encoded parts with memchr
        // instead of trimming and comparing every 76-character line.
        const auto dash = bytes.find('-',pos);
        if (dash == bytes.npos) break;
        if (dash != pos) {
            const auto previous = bytes.substr(pos,dash-pos).rfind('\n');
            if (previous != bytes.npos) pos += previous+1;
        }
        const auto nl = bytes.find('\n', dash);
        const auto end = nl == bytes.npos ? bytes.size() : nl + 1;
        const auto line = trim(bytes.substr(pos, end - pos));
        const bool closing = line.starts_with(marker) && line.substr(marker.size()) == "--";
        if (line == marker || closing) {
            if (start != bytes.npos) append(bytes.substr(start, pos - start));
            if (closing) return parts;
            start = end;
        }
        pos = end;
    }
    if (start != bytes.npos && start < bytes.size()) {
        auto content = bytes.substr(start);
        auto headers = read_headers(content);
        parts.push_back({std::move(headers), content});
    }
    return parts;
}

void append_body(std::string& body, std::string value) {
    if (value.empty()) return;
    if (!body.empty()) body += "\r\n";
    body += value;
}

enum class AttachmentRead { omit, metadata, contents, replyImages, previewAssets, deferred };

struct EncodedAttachment {
    std::string_view bytes;
    std::string transfer;
    bool deferred{};
};
struct ParsedParts : Message {
    std::vector<EncodedAttachment> encoded;
};

// Decode canonical MIME quartets in one pass. Leave nonstandard wrapping,
// padding and invalid input to the same Crypt32 parser as small fields.
std::optional<std::string> decode_mime_base64(std::string_view input) {
    static constexpr auto values = [] {
        std::array<unsigned char,256> table{};
        table.fill(0xff);
        constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (unsigned char i=0; i<64; ++i) table[alphabet[i]]=i;
        return table;
    }();
    while (input.ends_with('\r') || input.ends_with('\n')) input.remove_suffix(1);
    if (input.empty()) return std::string{};
    std::string result(input.size()/4*3,'\0');
    const auto* p = reinterpret_cast<const unsigned char*>(input.data());
    const auto* end = p+input.size();
    auto* out = reinterpret_cast<unsigned char*>(result.data());
    while (p<end) {
        if (*p=='\r' || *p=='\n') { ++p; continue; }
        if (end-p<4) return {};
        const unsigned a=values[p[0]], b=values[p[1]], c=values[p[2]], d=values[p[3]];
        if ((a|b|c|d)>63) {
            if (end-p!=4 || (a|b)>63 || p[3]!='=' || (c>63 && p[2]!='=')) return {};
            *out++ = static_cast<unsigned char>((a<<2)|(b>>4));
            if (c<=63) *out++ = static_cast<unsigned char>((b<<4)|(c>>2));
            break;
        }
        *out++ = static_cast<unsigned char>((a<<2)|(b>>4));
        *out++ = static_cast<unsigned char>((b<<4)|(c>>2));
        *out++ = static_cast<unsigned char>((c<<6)|d);
        p += 4;
    }
    result.resize(out-reinterpret_cast<unsigned char*>(result.data()));
    return result;
}

std::string decode_transfer(std::string_view bytes,std::string_view transfer) {
    if (transfer == "quoted-printable") return dequote(bytes);
    if (transfer == "base64") {
        if (bytes.size() >= 4096)
            if (auto decoded = decode_mime_base64(bytes)) return std::move(*decoded);
        try { return unbase64(bytes); }
        catch (const std::runtime_error&) {}
    }
    return std::string(bytes);
}

std::string_view attachment_payload(const ParsedParts& parts,size_t index,std::string& decoded) {
    const auto& encoded = parts.encoded[index];
    if (!encoded.deferred) return parts.attachments[index].data;
    if (encoded.transfer != "base64" && encoded.transfer != "quoted-printable") return encoded.bytes;
    decoded = decode_transfer(encoded.bytes,encoded.transfer);
    return decoded;
}

void read_part(ParsedParts& out, const Headers& h, std::string_view bytes, unsigned depth, AttachmentRead read,
               bool relatedResource = false) {
    if (depth > 24) return;
    const bool attachments = read != AttachmentRead::omit;
    const ContentType type(header(h, "content-type")), disposition(header(h, "content-disposition"));
    const auto media = type.value.empty() ? std::string("text/plain") : type.value;
    if (media.starts_with("multipart/") && !relatedResource && disposition.value != "attachment") {
        const auto parts = multipart(bytes, type.parameter("boundary"));
        if (media == "multipart/alternative") {
            ParsedParts selected;
            bool rich = false;
            for (const auto& part : parts) {
                ParsedParts candidate;
                read_part(candidate, part.headers, part.content, depth + 1, read);
                if (!candidate.body.empty()) selected.body = std::move(candidate.body);
                if (!candidate.html.empty()) {
                    selected.html = std::move(candidate.html);
                    rich = true;
                    selected.attachments = std::move(candidate.attachments);
                    selected.encoded = std::move(candidate.encoded);
                } else if (!rich && !candidate.attachments.empty()) {
                    selected.attachments = std::move(candidate.attachments);
                    selected.encoded = std::move(candidate.encoded);
                }
            }
            append_body(out.body, std::move(selected.body));
            append_body(out.html, std::move(selected.html));
            out.attachments.insert(out.attachments.end(), std::make_move_iterator(selected.attachments.begin()),
                                   std::make_move_iterator(selected.attachments.end()));
            out.encoded.insert(out.encoded.end(),std::make_move_iterator(selected.encoded.begin()),
                               std::make_move_iterator(selected.encoded.end()));
        } else if (media == "multipart/related" && !parts.empty()) {
            const auto id = strip_id(type.parameter("start"));
            auto root = id.empty() ? parts.begin() : std::ranges::find_if(parts, [&](const Part& part) {
                return strip_id(header(part.headers, "content-id")) == id;
            });
            if (root == parts.end()) root = parts.begin();
            read_part(out, root->headers, root->content, depth + 1, read);
            if (attachments)
                for (auto part = parts.begin(); part != parts.end(); ++part)
                    if (part != root) read_part(out, part->headers, part->content, depth + 1, read, true);
        } else {
            for (const auto& part : parts) read_part(out, part.headers, part.content, depth + 1, read);
        }
        return;
    }
    auto name = disposition.parameter("filename");
    if (name.empty()) name = type.parameter("name");
    const bool tnef = media == "application/ms-tnef" || media == "application/vnd.ms-tnef" || lower(name) == "winmail.dat";
    const bool attached = relatedResource || !name.empty() || disposition.value == "attachment" ||
        (media != "text/plain" && media != "text/html");
    if (attached && !attachments && !tnef) return;
    const bool imageCandidate = media.starts_with("image/") &&
        (!header(h,"content-id").empty() || !header(h,"content-location").empty());
    if (attached && !tnef && read == AttachmentRead::replyImages && !imageCandidate) {
        out.attachments.push_back({.derived=true});
        return;
    }
    const auto transfer = lower(header(h, "content-transfer-encoding"));
    const bool metadata = attached && !tnef && (read == AttachmentRead::metadata ||
        (read == AttachmentRead::previewAssets && !imageCandidate));
    const bool deferred = attached && !tnef && read == AttachmentRead::deferred;
    size_t indexedBytes = SIZE_MAX;
    std::string decoded;
    if (metadata) {
        indexedBytes = bytes.size();
        if (transfer == "quoted-printable") indexedBytes = dequote(bytes).size();
        else if (transfer == "base64" && !bytes.empty()) {
            DWORD size{};
            if (CryptStringToBinaryA(bytes.data(),static_cast<DWORD>(bytes.size()),CRYPT_STRING_BASE64,
                nullptr,&size,nullptr,nullptr)) indexedBytes = size;
        }
    } else if (!deferred) decoded = decode_transfer(bytes,transfer);
    bool tnefContainsFiles = false;
    if (tnef) {
        // Preserve the original container so richer properties remain available.
        const auto firstPart = out.attachments.size();
        read_tnef(out, decoded, attachments);
        tnefContainsFiles = std::ranges::any_of(std::span(out.attachments).subspan(firstPart),[](const auto& part) {
            return part.tnef == Attachment::Tnef::file;
        });
        if (name.empty()) name = "winmail.dat";
    }
    if (attached) {
        if (!attachments) return;
        if (name.empty()) name = media == "message/rfc822" ? "message.eml" : "attachment";
        out.attachments.push_back({clean(name), media, std::move(decoded), strip_id(header(h, "content-id")),
                                   clean(header(h, "content-location")),
                                   disposition.value == "inline" || (relatedResource && disposition.value != "attachment"),
                                   false,indexedBytes,tnefContainsFiles ? Attachment::Tnef::containerWithFiles : Attachment::Tnef::none});
        if (read == AttachmentRead::deferred) {
            out.encoded.resize(out.attachments.size());
            if (deferred) out.encoded.back() = {bytes,transfer,true};
        }
    } else {
        const auto encoding = type.parameter("charset");
        if (media == "text/html") append_body(out.html, decode_html(decoded, encoding));
        else append_body(out.body, charset(decoded, encoding));
    }
}

std::string encoded_word(std::string_view value) {
    if (ascii(value)) return std::string(value);
    std::string out;
    while (!value.empty()) {
        auto count = std::min<size_t>(42, value.size());
        while (count < value.size() && (static_cast<unsigned char>(value[count]) & 0xc0) == 0x80) --count;
        if (!out.empty()) out += "\r\n ";
        out += "=?UTF-8?B?" + base64(value.substr(0, count)) + "?=";
        value.remove_prefix(count);
    }
    return out;
}
std::string encode_address(std::string_view value) {
    const auto normalized = clean(value);
    std::string out;
    const auto append = [&](std::string_view item) {
        if (!out.empty()) out += ", ";
        if (const auto angle = item.rfind('<'); angle != item.npos && item.ends_with('>')) {
            auto display = trim(item.substr(0, angle));
            if (!ascii(display) && display.size() >= 2 && display.starts_with('"') && display.ends_with('"'))
                display = display.substr(1, display.size() - 2);
            out += encoded_word(display) + ' ' + std::string(item.substr(angle));
        } else out += encoded_word(item);
    };
    if (!fw3::mail::visit_recipients(std::string_view(normalized),
        [&](std::string_view mailbox,std::string_view) { append(mailbox); })) return out;

    // Drafts can be saved while the recipient fields are still being edited.
    if (ascii(normalized)) return normalized;
    out.clear();
    size_t start = 0;
    bool quoted = false;
    for (size_t i = 0; i <= normalized.size(); ++i) {
        if (i < normalized.size() && normalized[i] == '"' && (!i || normalized[i - 1] != '\\')) quoted = !quoted;
        if (i < normalized.size() && (normalized[i] != ',' || quoted)) continue;
        append(trim(std::string_view(normalized).substr(start,i-start)));
        start = i + 1;
    }
    return out;
}
std::string decode_address(std::string_view value) {
    if (value.find("=?") == value.npos) return std::string(value);
    std::string out;
    if (fw3::mail::visit_recipients(value,[&](std::string_view mailbox,std::string_view) {
        if (!out.empty()) out += ", ";
        const auto angle = mailbox.rfind('<');
        if (angle == mailbox.npos) {
            out += decode_words(mailbox);
            return;
        }
        const auto encoded = trim(mailbox.substr(0,angle));
        const auto name = decode_words(encoded);
        if (name != encoded && !encoded.starts_with('"') && name.find_first_of(",;<>:\"\\") != name.npos) {
            out += '"';
            for (const auto c : name) {
                if (c == '"' || c == '\\') out += '\\';
                out += c;
            }
            out += '"';
        } else out += name;
        if (!name.empty()) out += ' ';
        out += mailbox.substr(angle);
    })) return decode_words(value);
    return out;
}
void add_encoded(std::string& out, std::string_view data) {
    const auto encoded = base64(data);
    for (size_t i = 0; i < encoded.size(); i += 76) {
        out.append(encoded, i, 76);
        out += "\r\n";
    }
}
std::string rfc2231(std::string_view value) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string out = "UTF-8''";
    for (const unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')
            out += static_cast<char>(c);
        else { out += '%'; out += digits[c >> 4]; out += digits[c & 15]; }
    }
    return out;
}
std::string canonical_newlines(std::string_view body) {
    std::string out;
    out.reserve(body.size());
    for (size_t i = 0; i < body.size(); ++i) {
        if (body[i] == '\r' || body[i] == '\n' || body[i] == '\v') {
            if (body[i] == '\r' && i + 1 < body.size() && body[i + 1] == '\n') ++i;
            out += "\r\n";
        } else out += body[i];
    }
    return out;
}
}

std::string html_image_text(std::string_view html,
    const std::function<void(std::string_view,unsigned,unsigned,std::string&)>& insert,
    std::vector<HtmlColorSpan>* colors,
    const std::function<void(std::string_view)>& imageCandidate) {
    return html_text(html,insert,colors,imageCandidate);
}

std::string organized_html_mail(std::string_view html) {
    struct Replacement { size_t begin, end; std::string html; };
    std::vector<Replacement> replacements;
    const auto escape = [](std::wstring_view value) {
        std::string escaped;
        for (const auto ch : utf8(value)) {
            switch (ch) {
            case '&': escaped += "&amp;"; break;
            case '<': escaped += "&lt;"; break;
            case '>': escaped += "&gt;"; break;
            default: escaped += ch;
            }
        }
        return escaped;
    };
    html_text(html,{},{},{},[&](size_t begin,size_t end,std::string_view text) {
        // Replace only a complete header block. Leave neighboring body markup and its styles intact.
        if (!replacements.empty() && begin < replacements.back().end) return;
        const auto decoded = wide(trim(text));
        const auto lines = quote::split_lines(decoded);
        if (lines.size() < 3) return;
        quote::Header fields;
        const auto headerEnd = quote::read_header(lines,0,fields);
        if (headerEnd != lines.size()) return;
        std::string organized = "<table class=\"fw3-quote-headers\" aria-label=\"인용 메일 정보\" style=\"width:100%;"
            "border-collapse:collapse;outline:1px solid #8492a9;outline-offset:-1px;"
            "margin:0.5em 0;table-layout:auto;font:inherit;font-size:.9em;color:inherit\"><tbody>";
        constexpr std::array labels{"보낸 사람","보낸 시간","수신인","참조인","제목"};
        for (size_t i = 0; i < fields.size(); ++i) {
            const auto& value = fields[i];
            if (value.empty()) continue;
            organized += "<tr><th scope=\"row\" style=\"white-space:nowrap;width:1%;text-align:left;"
                "vertical-align:top;border:1px solid #d2dbea;background:#e8effa;color:#172740;padding:.25em .5em\">";
            organized += labels[i];
            organized += "</th><td style=\"border:1px solid #d2dbea;padding:.25em .5em;overflow-wrap:anywhere\">";
            if ((i == static_cast<size_t>(quote::Field::to) || i == static_cast<size_t>(quote::Field::cc)) &&
                value.size() > 120) {
                auto cut = value.find_last_of(L",; ",110);
                if (cut == value.npos || cut < 40) cut = 110;
                if (value[cut] >= 0xdc00 && value[cut] <= 0xdfff) --cut;
                organized += "<details class=\"fw3-quote-recipients\"><summary><span class=\"fw3-quote-short\">" +
                    escape(std::wstring_view(value).substr(0,cut)) + "… </span>"
                    "<span class=\"fw3-quote-expand\">펼치기</span><span class=\"fw3-quote-collapse\">접기</span></summary>" +
                    escape(value) + "</details>";
            } else organized += escape(value);
            organized += "</td></tr>";
        }
        organized += "</tbody></table>";
        replacements.push_back({begin,end,std::move(organized)});
    });
    if (replacements.empty()) return {};
    std::string result;
    size_t copied = 0;
    for (const auto& replacement : replacements) {
        result.append(html.substr(copied,replacement.begin-copied));
        result += replacement.html;
        copied = replacement.end;
    }
    result.append(html.substr(copied));
    return result;
}

size_t image_part_index(const Message& message, std::string_view source) {
    std::string key(trim(source));
    for (size_t pos = 0; (pos = key.find("&amp;",pos)) != key.npos; ++pos) key.replace(pos,5,"&");
    const bool cid = key.size() >= 4 && _strnicmp(key.c_str(),"cid:",4) == 0;
    if (cid) {
        std::string decoded;
        for (size_t i = 4; i < key.size(); ++i) {
            if (key[i] == '%' && i + 2 < key.size()) {
                unsigned ch{};
                const auto end = key.data() + i + 3;
                const auto parsed = std::from_chars(key.data() + i + 1,end,ch,16);
                if (parsed.ec == std::errc{} && parsed.ptr == end && ch != 0) {
                    decoded += static_cast<char>(ch);
                    i += 2;
                    continue;
                }
            }
            decoded += key[i];
        }
        key = strip_id(decoded);
    }
    if (key.empty()) return message.attachments.size();
    const auto part = std::ranges::find_if(message.attachments,[&](const Attachment& item) {
        if (!item.type.starts_with("image/")) return false;
        return cid ? _stricmp(item.contentId.c_str(),key.c_str()) == 0 : item.contentLocation == key;
    });
    return static_cast<size_t>(part - message.attachments.begin());
}

std::vector<bool> inline_image_parts(const Message& message) {
    std::vector<bool> embedded(message.attachments.size());
    bool checkReferences = false;
    for (size_t i = 0; i < embedded.size(); ++i) {
        const auto& part = message.attachments[i];
        const bool addressable = !part.contentId.empty() || !part.contentLocation.empty();
        if (!part.type.starts_with("image/") || !addressable) continue;
        embedded[i] = part.inlinePart;
        checkReferences |= !part.inlinePart;
    }
    if (checkReferences && !message.html.empty()) {
        const auto mark = [&](std::string_view source) {
            const auto index = image_part_index(message,source);
            if (index < embedded.size()) embedded[index] = true;
        };
        html_image_text(message.html,[&](std::string_view source,unsigned,unsigned,std::string&) {
            mark(source);
        },nullptr,mark);
    }
    return embedded;
}

std::vector<bool> referenced_image_parts(const Message& message) {
    std::vector<bool> referenced(message.attachments.size());
    if (!referenced.empty() && !message.html.empty()) {
        const auto mark = [&](std::string_view source) {
            const auto index = image_part_index(message,source);
            if (index < referenced.size()) referenced[index] = true;
        };
        html_image_text(message.html,[&](std::string_view source,unsigned,unsigned,std::string&) {
            mark(source);
        },nullptr,mark);
    }
    return referenced;
}

static Message parse_message(std::string_view bytes,AttachmentRead attachments) {
    const auto h = read_headers(bytes);
    ParsedParts out;
    out.subject = decode_words(header(h, "subject"));
    out.from = decode_address(header(h, "from"));
    out.to = decode_address(header(h, "to"));
    out.cc = decode_address(header(h, "cc"));
    out.bcc = decode_address(header(h, "bcc"));
    out.date = header(h, "date");
    out.messageId = header(h, "message-id");
    out.replyTo = decode_address(header(h, "reply-to"));
    out.inReplyTo = header(h, "in-reply-to");
    out.references = header(h, "references");
    read_part(out, h, bytes, 0, attachments);
    if (out.body.empty() && !out.html.empty()) {
        out.body = html_text(out.html);
        out.bodyFromHtml = true;
    }
    for (auto* value : {&out.subject,&out.from,&out.to,&out.cc,&out.bcc,&out.replyTo,&out.body,&out.html})
        *value = repair_korean(*value);
    for (auto& part : out.attachments) part.name = repair_korean(part.name);
    return std::move(static_cast<Message&>(out));
}

Message parse(std::string_view bytes,bool attachments) {
    return parse_message(bytes,attachments ? AttachmentRead::contents : AttachmentRead::omit);
}

MailAddresses parse_mail_addresses(std::string_view bytes) {
    const auto fields = read_headers(bytes);
    const auto address = [&](std::string_view name) {
        return repair_korean(decode_address(header(fields,name)));
    };
    return {address("from"),address("to"),address("cc"),address("bcc")};
}

Attachment parse_attachment(std::string_view bytes,size_t index) {
    const auto headers = read_headers(bytes);
    ParsedParts parts;
    read_part(parts,headers,bytes,0,AttachmentRead::deferred);
    if (index >= parts.attachments.size()) throw std::invalid_argument("Attachment index does not exist");
    auto item = std::move(parts.attachments[index]);
    const auto& encoded = parts.encoded[index];
    if (encoded.deferred) item.data = decode_transfer(encoded.bytes,encoded.transfer);
    item.name = repair_korean(item.name);
    return item;
}

void save_attachment_parts(std::string_view bytes,std::string_view indexLines,const fs::path& directory,
                           std::stop_token stop) {
    if (indexLines.empty()) return;
    ParsedParts parts;
    read_part(parts,read_headers(bytes),bytes,0,AttachmentRead::deferred);
    std::vector<std::pair<size_t,fs::path>> files;
    std::vector<bool> selected(parts.attachments.size());
    while (!indexLines.empty()) {
        const auto end = indexLines.find('\n');
        auto line = indexLines.substr(0,end);
        if (line.ends_with('\r')) line.remove_suffix(1);
        Id parsed{};
        const auto result = std::from_chars(line.data(),line.data()+line.size(),parsed);
        if (result.ec != std::errc{} || result.ptr != line.data()+line.size() || parsed < 0)
            throw std::invalid_argument("Invalid numeric argument");
        const auto index = static_cast<size_t>(parsed);
        if (index >= parts.attachments.size() || selected[index])
            throw std::invalid_argument("Invalid or duplicate attachment index");
        auto path = directory / (std::to_wstring(index) + L".part");
        if (fs::exists(path)) throw std::invalid_argument("Attachment output file already exists");
        selected[index] = true;
        files.emplace_back(index,std::move(path));
        if (end == indexLines.npos) break;
        indexLines.remove_prefix(end+1);
    }
    size_t written{};
    try {
        for (const auto& [index,path] : files) {
            if (stop.stop_requested()) throw std::runtime_error("첨부 저장을 취소했습니다.");
            std::string decoded;
            write_file(path,attachment_payload(parts,index,decoded),false,stop);
            ++written;
        }
    } catch (...) {
        for (size_t i = 0; i < written; ++i) {
            std::error_code error;
            fs::remove(files[i].second,error);
        }
        throw;
    }
}

size_t save_attachments(std::string_view bytes,const fs::path& directory,std::stop_token stop) {
    if (!fs::is_directory(directory)) throw std::invalid_argument("Attachment output directory does not exist");
    ParsedParts parts;
    read_part(parts,read_headers(bytes),bytes,0,AttachmentRead::deferred);
    const auto embedded = inline_image_parts(parts);
    std::map<fs::path,size_t> nextCopies;
    size_t saved{};
    for (size_t index = 0; index < parts.attachments.size() && !stop.stop_requested(); ++index) {
        if (embedded[index]) continue;
        auto& item = parts.attachments[index];
        const auto name = fs::path(safe_filename(wide(repair_korean(item.name)),L"attachment"));
        try {
            std::string decoded;
            const auto data = attachment_payload(parts,index,decoded);
            if (stop.stop_requested()) break;
            auto& copy = nextCopies.try_emplace(name,1).first->second;
            for (;; ++copy) {
                const auto path = directory / (copy == 1 ? name : fs::path(
                    name.stem().native() + L" (" + std::to_wstring(copy) + L")" + name.extension().native()));
                if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    try {
                        write_file(path,data,false,stop);
                        ++copy;
                        break;
                    } catch (const std::system_error& error) {
                        if (error.code().value() != ERROR_ALREADY_EXISTS && error.code().value() != ERROR_FILE_EXISTS) throw;
                    }
                }
                if (stop.stop_requested()) return saved;
            }
            ++saved;
            item.data = std::string{};
        } catch (const std::exception& error) {
            if (stop.stop_requested()) return saved;
            throw std::runtime_error(utf8(name.native()) + " / " + std::to_string(saved) + " saved. " + error.what());
        }
    }
    return saved;
}

Message parse_preview_assets(std::string_view bytes) {
    return parse_message(bytes,AttachmentRead::previewAssets);
}

Message parse_for_reply(std::string_view bytes) {
    return parse_message(bytes,AttachmentRead::replyImages);
}

Message parse_attachment_metadata(std::string_view bytes) {
    auto message = parse_message(bytes,AttachmentRead::metadata);
    for (auto& attachment : message.attachments) if (attachment.indexedBytes == SIZE_MAX) {
        attachment.indexedBytes = attachment.data.size();
        attachment.data = std::string{};
    }
    return message;
}

std::string compose(const Message& m,bool includeBcc,BccHeaderRange* bccHeader) {
    std::string out;
    const auto add = [&](std::string_view field, const std::string& value) {
        if (!value.empty()) out += std::string(field) + ": " + value + "\r\n";
    };
    add("From", encode_address(m.from)); add("To", encode_address(m.to)); add("Cc", encode_address(m.cc));
    const auto bccStart = out.size();
    if (includeBcc) add("Bcc", encode_address(m.bcc));
    if (bccHeader) *bccHeader = {bccStart,out.size()-bccStart};
    add("Subject", encoded_word(clean(m.subject)));
    add("Date", m.date.empty() ? now_date() : clean(m.date));
    add("Message-ID", m.messageId.empty() ? "<" + random_hex(16) + "@fw3mail.local>" : clean(m.messageId));
    add("Reply-To", encode_address(m.replyTo));
    add("In-Reply-To", clean(m.inReplyTo)); add("References", clean(m.references));
    out += "MIME-Version: 1.0\r\n";
    const auto body = [&](std::string_view text, std::string_view html) {
        const auto text_part = [&](const char* media, std::string_view data) {
            out += std::string("Content-Type: ") + media + "; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
            add_encoded(out, canonical_newlines(data));
        };
        if (html.empty()) text_part("text/plain", text);
        else if (text.empty()) text_part("text/html", html);
        else {
            const auto boundary = "fw3-alt-" + random_hex(12);
            out += "Content-Type: multipart/alternative; boundary=\"" + boundary + "\"\r\n\r\n--" + boundary + "\r\n";
            text_part("text/plain", text);
            out += "\r\n--" + boundary + "\r\n";
            text_part("text/html", html);
            out += "\r\n--" + boundary + "--\r\n";
        }
    };
    const auto attachment = [&](const Attachment& item) {
        if (item.data.size() > maxMessageBytes) throw std::runtime_error("Attachment exceeds size limit");
        const ContentType type(item.type);
        const auto media = type.value.find('/') != type.value.npos && type.value.find_first_of("\r\n \t") == type.value.npos
            ? type.value : "application/octet-stream";
        out += "Content-Type: " + media + "\r\nContent-Disposition: " +
               (item.inlinePart ? "inline" : "attachment") + ";\r\n filename*=" + rfc2231(clean(item.name)) + "\r\n";
        if (!item.contentId.empty()) out += "Content-ID: <" + clean(strip_id(item.contentId)) + ">\r\n";
        if (!item.contentLocation.empty()) out += "Content-Location: " + clean(item.contentLocation) + "\r\n";
        out += "Content-Transfer-Encoding: base64\r\n\r\n";
        add_encoded(out, item.data);
        if (out.size() > maxMessageBytes) throw std::runtime_error("Message exceeds size limit");
    };
    const auto inline_image = [&](const Attachment& item) { return !m.html.empty() && item.inlinePart; };
    const auto content = [&] {
        if (!std::ranges::any_of(m.attachments, [&](const auto& item) { return !item.derived && inline_image(item); })) {
            body(m.body, m.html);
            return;
        }
        const auto boundary = "fw3-related-" + random_hex(12);
        out += "Content-Type: multipart/related; type=\"" +
               std::string(m.body.empty() ? "text/html" : "multipart/alternative") +
               "\"; boundary=\"" + boundary + "\"\r\n\r\n--" + boundary + "\r\n";
        body(m.body, m.html);
        for (const auto& item : m.attachments) {
            if (item.derived || !inline_image(item)) continue;
            out += "\r\n--" + boundary + "\r\n";
            attachment(item);
        }
        out += "\r\n--" + boundary + "--\r\n";
    };
    if (std::ranges::all_of(m.attachments, [&](const auto& item) { return item.derived || inline_image(item); })) content();
    else {
        const auto boundary = "fw3-mix-" + random_hex(12);
        out += "Content-Type: multipart/mixed; boundary=\"" + boundary + "\"\r\n\r\n--" + boundary + "\r\n";
        content();
        for (const auto& item : m.attachments) {
            if (item.derived || inline_image(item)) continue;
            out += "\r\n--" + boundary + "\r\n";
            attachment(item);
        }
        out += "\r\n--" + boundary + "--\r\n";
    }
    if (out.size() > maxMessageBytes) throw std::runtime_error("Message exceeds size limit");
    return out;
}

namespace {
template<class Visit>
void visit_mailboxes(std::string_view headerValue,Visit visit) {
    bool quoted = false, angle = false, escaped = false;
    size_t start = 0;
    const auto add = [&](size_t end) {
        const auto mailbox = trim(headerValue.substr(start,end-start));
        if (mailbox.empty()) return;
        auto address = mailbox;
        if (const auto pos = address.rfind('<'); pos != address.npos && address.ends_with('>'))
            address = trim(address.substr(pos+1,address.size()-pos-2));
        const auto at = address.find('@');
        if (!ascii(address) || at == address.npos || !at || at == address.size()-1 ||
            address.find('@',at+1) != address.npos || address.find_first_of(" \r\n\t<>()[]:;,\\\"") != address.npos) {
            return;
        }
        visit(mailbox,address);
    };
    for (size_t i = 0; i <= headerValue.size(); ++i) {
        if (i != headerValue.size()) {
            const auto c = headerValue[i];
            if (escaped) { escaped = false; continue; }
            if (quoted && c == '\\') { escaped = true; continue; }
            if (c == '"') { quoted = !quoted; continue; }
            if (quoted) continue;
            if (c == '<') angle = true;
            if (c == '>' && angle) {
                angle = false;
                add(i+1);
                start = i+1;
            }
            if (angle) continue;
            if (c == ':') {
                start = i+1; // RFC address group.
                continue;
            }
            if (c != ',' && c != ';') continue;
        }
        add(i);
        start = i + 1;
    }
}

std::string_view connected_account(std::string_view address,std::span<const std::string> accounts) {
    if (address.empty()) return {};
    for (const auto& candidate : accounts)
        if (candidate.size() == address.size() && _strnicmp(candidate.data(),address.data(),address.size()) == 0)
            return candidate;
    return {};
}

std::string_view sent_author(std::string_view from,std::span<const std::string> accounts) {
    std::string_view author;
    size_t addresses{};
    visit_mailboxes(from,[&](std::string_view,std::string_view address) {
        ++addresses;
        author = connected_account(address,accounts);
    });
    return addresses == 1 ? author : std::string_view{};
}

std::string_view reply_sender(const Message& original,std::string_view defaultSender,bool forward,
    std::span<const std::string> ownAddresses,std::string_view receivingAccount) {
    if (const auto account = connected_account(receivingAccount,ownAddresses); !account.empty()) return account;
    if (forward) return defaultSender;
    std::string_view addressed;
    bool ambiguous = false;
    for (const auto header : {std::string_view(original.to),std::string_view(original.cc),std::string_view(original.bcc)})
        visit_mailboxes(header,[&](std::string_view,std::string_view address) {
            const auto account = connected_account(address,ownAddresses);
            if (account.empty()) return;
            if (addressed.empty()) addressed = account;
            else if (addressed != account) ambiguous = true;
        });
    return addressed.empty() || ambiguous ? defaultSender : addressed;
}
}

std::vector<std::string> recipients(std::string_view headerValue) {
    std::vector<std::string> result;
    std::set<std::string> seen;
    if (fw3::mail::visit_recipients(headerValue,[&](std::string_view,std::string_view address) {
        if (seen.insert(lower(address)).second) result.emplace_back(address);
    })) throw std::runtime_error("Invalid email address");
    return result;
}

namespace {
std::string html_plain_text(std::string_view value) {
    std::string result;
    for (size_t i = 0; i < value.size(); ++i) {
        switch (value[i]) {
        case '&': result += "&amp;"; break;
        case '<': result += "&lt;"; break;
        case '>': result += "&gt;"; break;
        case '\r':
            if (i+1 < value.size() && value[i+1] == '\n') ++i;
            [[fallthrough]];
        case '\v':
        case '\n': result += "<br>"; break;
        default: result += value[i]; break;
        }
    }
    return result;
}

void insert_html_prefix(std::string& html,std::string_view prefix) {
    html.insert(fw3::maildoc::html_body_start(html),prefix);
}

void remove_editable_markers(std::string& html) {
    for (const auto marker : {fw3::maildoc::editableBegin,fw3::maildoc::editableEnd})
        for (auto at = html.find(marker); at != html.npos; at = html.find(marker,at))
            html.erase(at,marker.size());
}

std::string original_message_headers(const Message& original,bool html = false) {
    std::string result;
    const auto append = [&](std::string_view label,std::string_view value) {
        if (!value.empty()) {
            if (!result.empty()) result += html ? "<br>" : "\r\n";
            if (html) result.append("<b>").append(label).append("</b>").append(html_plain_text(value));
            else result.append(label).append(value);
        }
    };
    append("From: ",original.from);
    const auto sentStamp = fw3::maildate::korean(original.date);
    append("Sent: ",sentStamp.empty() ? original.date : utf8(sentStamp));
    append("To: ",original.to);
    append("Cc: ",original.cc);
    append("Subject: ",original.subject);
    return result;
}
}

void prepend_html_text(std::string& html,std::string_view text) {
    if (!html.empty() && !text.empty()) insert_html_prefix(html,html_plain_text(text)+"<br><br>");
}

std::string quoted_message_html(const Message& original,std::string html) {
    if (html.empty() && !original.body.empty())
        html = "<html><body><div style=\"white-space:pre-wrap\">" + html_plain_text(original.body) + "</div></body></html>";
    if (html.empty()) return {};
    // Older FW3 editor runs can contain raw RichEdit soft breaks.
    if (html.find(fw3::maildoc::editableBegin) != html.npos || html.find("<!--FW3 Document Edit-->") != html.npos) {
        if (html.find('\v') != html.npos) {
            std::string fixed;
            fixed.reserve(html.size());
            for (const auto ch : html) {
                if (ch == '\v') fixed += "<br>";
                else fixed += ch;
            }
            html = std::move(fixed);
        }
    }
    remove_editable_markers(html);
    const auto headers = original_message_headers(original,true);
    if (!headers.empty())
        insert_html_prefix(html,"<div style=\"border-top:1px solid #d9d9d9;padding-top:4pt;"
            "margin-bottom:12pt;font:10pt '맑은 고딕',sans-serif;color:#000;text-align:left;"
            "overflow-wrap:anywhere\">" + headers + "</div>");
    return html;
}

Message reply(const Message& original,std::string_view defaultSender,bool all,bool forward,
              std::span<const std::string> ownAddresses,std::string_view receivingAccount,bool inSentFolder) {
    Message out;
    const auto author = inSentFolder && !forward ? sent_author(original.from,ownAddresses) : std::string_view{};
    const bool sentByUser = !author.empty();
    out.from = sentByUser ? author : reply_sender(original,defaultSender,forward,ownAddresses,receivingAccount);
    const std::string prefix = forward ? "Fwd: " : "Re: ";
    out.subject = lower(original.subject).starts_with(lower(prefix.substr(0, prefix.size() - 1)))
        ? original.subject : prefix + original.subject;
    const auto originalHeaders = original_message_headers(original);
    out.html = quoted_message_html(original,original.html);
    if (forward) {
        out.attachments = original.attachments;
        const auto referenced = referenced_image_parts(original);
        for (size_t i=0; i<out.attachments.size(); ++i) {
            auto& part = out.attachments[i];
            const bool extractedFile = part.tnef == Attachment::Tnef::file;
            if (extractedFile || referenced[i]) part.derived = false;
            if (referenced[i]) part.inlinePart = true;
            else if (extractedFile || out.html.empty()) part.inlinePart = false;
            // Keeping both copies would forward even files removed from the draft.
            if (part.tnef == Attachment::Tnef::containerWithFiles) part.derived = true;
        }
    }
    else {
        if (!sentByUser) out.to = original.replyTo.empty() ? original.from : original.replyTo;
        out.inReplyTo = original.messageId;
        out.references = original.references;
        if (!original.messageId.empty()) out.references += (out.references.empty() ? "" : " ") + original.messageId;
        if (!original.html.empty()) {
            const auto referenced = referenced_image_parts(original);
            // Keep MIME part indices stable for Document Edit's extraction and draft save.
            out.attachments.resize(original.attachments.size());
            for (size_t i = 0; i < referenced.size(); ++i) {
                auto& part = out.attachments[i];
                if (referenced[i] && !original.attachments[i].data.empty()) {
                    part = original.attachments[i];
                    part.inlinePart = true;
                    part.derived = false;
                } else part.derived = true;
            }
        }
        if (all || sentByUser) {
            std::set<std::string> seen{lower(out.from),lower(receivingAccount)};
            for (const auto& address : ownAddresses) seen.insert(lower(address));
            const auto add = [&](std::string_view header,std::string& destination,bool firstOnly = false) {
                bool found = false;
                visit_mailboxes(header,[&](std::string_view mailbox,std::string_view address) {
                    found = true;
                    if (firstOnly && !destination.empty()) return;
                    if (!seen.insert(lower(address)).second) return;
                    if (!destination.empty()) destination += ", ";
                    destination += mailbox;
                });
                return found;
            };
            if (!sentByUser) {
                const auto primary = std::exchange(out.to,{});
                if (!add(primary,out.to) && !original.replyTo.empty()) add(original.from,out.to);
            }
            add(original.to,out.to,!all);
            if (all) add(original.cc,out.cc);
        }
    }
    out.body = "\r\n\r\n";
    if (!originalHeaders.empty()) out.body += originalHeaders + "\r\n\r\n";
    if (forward) out.body += original.body;
    else {
        auto text = std::string_view(original.body);
        while (!text.empty()) {
            const auto nl = text.find('\n');
            out.body += "> " + std::string(text.substr(0, nl)) + '\n';
            if (nl == text.npos) break;
            text.remove_prefix(nl + 1);
        }
    }
    return out;
}
}
