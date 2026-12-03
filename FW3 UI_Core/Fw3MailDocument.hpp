#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fw3::maildoc {
inline constexpr std::size_t limit = 100 * 1024 * 1024;
inline constexpr std::uint32_t newFile = UINT32_MAX;
inline constexpr std::uint32_t newInlineImage = UINT32_MAX - 1;
inline constexpr std::string_view editableBegin = "<!--FW3 editable message begin-->";
inline constexpr std::string_view editableEnd = "<!--FW3 editable message end-->";
struct ReplyExcerpt {
    static constexpr std::size_t capacity = 16384;
    std::uint32_t length;
    wchar_t text[capacity];
};

inline size_t html_body_start(std::string_view html) {
    const auto letter = [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); };
    const auto equal = [](std::string_view value,std::string_view name) {
        if (value.size() != name.size()) return false;
        for (size_t i = 0; i < value.size(); ++i) {
            const auto ch = value[i];
            if ((ch >= 'A' && ch <= 'Z' ? ch+'a'-'A' : ch) != name[i]) return false;
        }
        return true;
    };
    std::string_view raw;
    for (size_t at = 0; (at = html.find('<',at)) != html.npos;) {
        if (raw.empty() && html.substr(at,4) == "<!--") {
            const auto end = html.find("-->",at+4);
            if (end == html.npos) break;
            at = end+3;
            continue;
        }
        const bool closing = at+1 < html.size() && html[at+1] == '/';
        const size_t start = at+(closing ? 2 : 1);
        size_t end = start;
        while (end < html.size() && letter(html[end])) ++end;
        const auto tag = html.substr(start,end-start);
        if (tag.empty() || end == html.size() ||
            std::string_view(" \t\r\n/>").find(html[end]) == html.npos) { ++at; continue; }
        if (!raw.empty() && (!closing || !equal(tag,raw))) { ++at; continue; }
        char quote{};
        for (; end < html.size(); ++end) {
            const char ch = html[end];
            if (quote) { if (ch == quote) quote = 0; }
            else if (ch == '"' || ch == '\'') quote = ch;
            else if (ch == '>') break;
        }
        if (end == html.size()) break;
        at = end+1;
        if (!raw.empty()) raw = {};
        else if (!closing && equal(tag,"body")) return at;
        else if (!closing && equal(tag,"script")) raw = "script";
        else if (!closing && equal(tag,"style")) raw = "style";
    }
    return 0;
}

struct Attachment {
    std::uint32_t index;
    // A display name, absolute path, or an inline image's content ID and absolute path separated by a newline.
    std::string value;
    std::uint32_t bytes = UINT32_MAX;
    // Embedded image source: Content-ID when present, otherwise Content-Location.
    std::string contentId;
};
struct Document {
    std::string from, to, cc, bcc, subject, date, text, html, revision;
    std::vector<Attachment> attachments;
};

inline std::string encode(const Document& document,bool attachmentSizes = false,bool inlineInfo = false) {
    std::string out("FW3MAIL1");
    const auto integer = [&](std::uint32_t value) {
        for (unsigned bit = 0; bit < 32; bit += 8) out += static_cast<char>((value >> bit) & 255);
    };
    const auto field = [&](const std::string& value) {
        if (out.size() + 4 > limit || value.size() > limit - 4 - out.size())
            throw std::runtime_error("Mail document exceeds the size limit");
        integer(static_cast<std::uint32_t>(value.size()));
        out += value;
    };
    for (const auto* value : {&document.from,&document.to,&document.cc,&document.bcc,&document.subject,
                              &document.date,&document.text,&document.html,&document.revision}) field(*value);
    if (document.attachments.size() > 16384) throw std::runtime_error("Too many mail attachments");
    integer(static_cast<std::uint32_t>(document.attachments.size()));
    for (const auto& attachment : document.attachments) {
        integer(attachment.index);
        field(attachment.value);
    }
    if (attachmentSizes)
        for (const auto& attachment : document.attachments) integer(attachment.bytes);
    if (inlineInfo)
        for (const auto& attachment : document.attachments) field(attachment.contentId);
    if (out.size() > limit) throw std::runtime_error("Mail document exceeds the size limit");
    return out;
}

inline Document decode(std::string_view data,bool attachmentSizes = false,bool inlineInfo = false) {
    if (data.size() > limit || !data.starts_with("FW3MAIL1"))
        throw std::runtime_error("Unsupported mail document");
    data.remove_prefix(8);
    const auto integer = [&]() {
        if (data.size() < 4) throw std::runtime_error("Incomplete mail document");
        std::uint32_t value{};
        for (unsigned i = 0; i < 4; ++i)
            value |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[i])) << (8 * i);
        data.remove_prefix(4);
        return value;
    };
    const auto field = [&]() {
        const auto count = integer();
        if (count > data.size()) throw std::runtime_error("Incomplete mail document");
        std::string value(data.substr(0, count));
        data.remove_prefix(count);
        return value;
    };
    Document document;
    for (auto* value : {&document.from,&document.to,&document.cc,&document.bcc,&document.subject,
                        &document.date,&document.text,&document.html,&document.revision}) *value = field();
    const auto count = integer();
    if (count > 16384 || count > data.size() / 8) throw std::runtime_error("Invalid mail attachment list");
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto index = integer();
        document.attachments.push_back({index, field()});
    }
    if (attachmentSizes)
        for (auto& attachment : document.attachments) attachment.bytes = integer();
    if (inlineInfo)
        for (auto& attachment : document.attachments) attachment.contentId = field();
    if (!data.empty()) throw std::runtime_error("Unexpected data after mail document");
    return document;
}
}
