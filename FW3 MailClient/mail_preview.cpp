#include "mail_preview.hpp"
#include "Fw3MailContacts.hpp"
#include "mail_images.hpp"
#include "mail.hpp"
#include "mail_quote_headers.hpp"
#include "Fw3MailDate.hpp"
#include "Fw3AddressBook.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <vector>

namespace mail {
namespace {
using namespace quote;
constexpr std::array labels{L"보낸 사람",L"보낸 시간",L"수신인",L"참조인",L"제목"};

bool separator(std::wstring_view line) {
    return line.size() >= 5 && line.find_first_not_of(L"─_-— \t") == line.npos;
}

bool forwarded_marker(std::wstring_view line) {
    return (line.starts_with(L"-----") &&
            (line.find(L"Original Message") != line.npos || line.find(L"Forwarded message") != line.npos ||
             line.find(L"원본 메시지") != line.npos || line.find(L"전달된 메시지") != line.npos)) ||
            (line.starts_with(L"On ") && line.ends_with(L" wrote:")) || line == L"Begin forwarded message:";
}

void simplify_addresses(std::wstring& value) {
    for (size_t start = 0; (start = value.find(L'<',start)) != value.npos;) {
        const auto nested = value.find_first_of(L"<>",start + 1);
        if (nested == value.npos) break;
        if (value[nested] == L'>' || !equals(std::wstring_view(value).substr(nested,8),L"<mailto:")) {
            start = nested;
            continue;
        }
        const auto close = value.find(L'>',nested + 8);
        if (close == value.npos) break;
        const auto outer = value.find_first_not_of(L" \t\u00a0",close + 1);
        const std::wstring_view address(value);
        if (outer != value.npos && value[outer] == L'>' &&
            equals(trim(address.substr(start + 1,nested - start - 1)),address.substr(nested + 8,close - nested - 8))) {
            const auto end = value.find_last_not_of(L" \t\u00a0",nested - 1) + 1;
            value.erase(end,outer - end);
            start = end + 1;
        } else start = close + 1;
    }
}

void append_text(std::string& rtf, std::wstring_view text) {
    for (const auto ch : text) {
        if (ch == L'\t') rtf += "\\tab ";
        else if (ch >= 32 && ch < 127) {
            if (ch == L'\\' || ch == L'{' || ch == L'}') rtf += '\\';
            rtf += static_cast<char>(ch);
        } else {
            rtf += "\\u";
            char digits[8]{};
            const int code = ch <= 32767 ? static_cast<int>(ch) : static_cast<int>(ch) - 65536;
            rtf.append(digits,std::to_chars(digits,digits + sizeof(digits),code).ptr);
            rtf += '?';
        }
    }
}

void append_color(std::string& rtf, COLORREF color) {
    rtf += "\\red" + std::to_string(GetRValue(color)) +
           "\\green" + std::to_string(GetGValue(color)) +
           "\\blue" + std::to_string(GetBValue(color)) + ';';
}

void cell(std::string& rtf,int edge,bool first,bool shaded) {
    constexpr auto border = "\\brdrs\\brdrw14\\brdrcf4";
    rtf += "\\clvertalt";
    if (first) { rtf += "\\clbrdrl"; rtf += border; }
    rtf += "\\clbrdrr"; rtf += border;
    rtf += "\\clbrdrt"; rtf += border;
    rtf += "\\clbrdrb"; rtf += border;
    if (shaded) rtf += "\\clcbpat3";
    rtf += "\\cellx" + std::to_string(edge);
}

size_t fit(HDC dc,std::wstring_view text,int width) {
    if (text.empty()) return 0;
    if (width <= 0) return 0;
    SIZE size{};
    int count{};
    if (!GetTextExtentExPointW(dc,text.data(),static_cast<int>(text.size()),width,&count,nullptr,&size))
        return text.size();
    if (count && IS_HIGH_SURROGATE(text[static_cast<size_t>(count) - 1])) --count;
    return static_cast<size_t>(count);
}

void append_header(std::string& rtf,const Header& values,const std::array<bool,5>& expanded,
                   size_t index,HDC dc,int width,UINT dpi) {
    const auto total = std::max(1,MulDiv(width,1440,dpi));
    const int labelWidth = std::min(1130,total / 2);
    const int actionWidth = std::min(785,total / 4);
    for (size_t i = 0; i < values.size(); ++i) {
        const auto& value = values[i];
        if (value.empty()) continue;
        const bool addresses = i == static_cast<size_t>(Field::to) || i == static_cast<size_t>(Field::cc);
        const auto contacts = addresses || i == static_cast<size_t>(Field::from) ?
            fw3::contacts::parse(value,true) : std::vector<fw3::contacts::Contact>{};
        std::wstring display;
        for (const auto& contact : contacts) {
            if (!display.empty()) display += L", ";
            display += fw3::contacts::label(contact);
        }
        if (contacts.empty()) display = value;
        constexpr int horizontalPadding = 90;
        const int contentWidth = MulDiv(total - labelWidth - 2 * horizontalPadding,dpi,1440);
        const bool button = addresses && fit(dc,display,contentWidth) < display.size();
        const int endValue = total - (button ? actionWidth : 0);
        rtf += "\\trowd\\trleft0\\trgaph0\\trrh355";
        cell(rtf,labelWidth,true,true);
        cell(rtf,endValue,false,false);
        if (button) cell(rtf,total,false,true);
        rtf += "\\pard\\intbl\\ql\\li90\\ri90\\sb30\\sa30\\cf2\\b ";
        append_text(rtf,labels[i]);
        rtf += "\\b0\\cell\\pard\\intbl\\ql\\li90\\ri90\\sb30\\sa30\\cf1 ";
        const bool clipped = button && !expanded[i];
        const auto count = clipped ? fit(dc,display,MulDiv(endValue - labelWidth - 2 * horizontalPadding - 210,dpi,1440))
                                   : display.size();
        if (contacts.empty()) append_text(rtf,trim(std::wstring_view(display).substr(0,count)));
        else {
            size_t position = 0;
            for (const auto& contact : contacts) {
                if (position >= count) break;
                if (position) {
                    if (position + 2 >= count) break;
                    rtf += ", ";
                    position += 2;
                }
                const auto label = fw3::contacts::label(contact);
                const auto visible = std::wstring_view(label).substr(0,count - position);
                if (contact.email.empty()) append_text(rtf,visible);
                else {
                    rtf += "{\\cf5 ";
                    fw3::ui::append_contact_rtf(rtf,contact,visible);
                    rtf += '}';
                }
                position += label.size();
            }
        }
        if (clipped) append_text(rtf,L"…");
        rtf += "\\cell";
        if (button) {
            rtf += "\\pard\\intbl\\qc\\sb30\\sa30{\\field{\\*\\fldinst HYPERLINK \"fw3-quote:";
            rtf += std::to_string(index * labels.size() + i);
            rtf += "\"}{\\fldrslt{\\cf5\\ul ";
            append_text(rtf,expanded[i] ? L"접기" : L"펼치기");
            rtf += "}}}\\cell";
        }
        rtf += "\\row\n";
    }
    rtf += "\\pard\\ql\\cf1 ";
}
}

void PreviewDocument::load(std::string_view text,std::span<const PreviewImagePlacement> positions,
                           std::span<const HtmlColorSpan> colors) {
    blocks_.clear();
    headers_.clear();
    hasDivider_ = false;
    images_.clear();
    colors_.clear();
    std::wstring input;
    size_t first = 0;
    const auto append = [&](std::string_view part) {
        auto decoded = wide(part);
        std::replace(decoded.begin(),decoded.end(),L'\ufffc',L'\ufffd');
        std::replace(decoded.begin(),decoded.end(),bodyImageMarker,L'\ufffd');
        input += decoded;
    };
    for (const auto& placement : positions) {
        const auto position = placement.offset;
        if (position < first || position > text.size()) continue;
        append(text.substr(first,position - first));
        first = position;
        input += L'\ufffc';
        images_.push_back(placement);
    }
    append(text.substr(first));
    if (!colors.empty()) {
        size_t bytes{}, characters{}, image{};
        const auto offset = [&](size_t at) {
            characters += wide(text.substr(bytes,at-bytes)).size();
            bytes = at;
            while (image < images_.size() && images_[image].offset < at) ++image;
            return characters+image;
        };
        for (const auto& span : colors) {
            if (span.start < bytes || span.start >= span.end || span.end > text.size()) continue;
            colors_.push_back({offset(span.start),offset(span.end),span.foreground,span.background});
        }
    }
    constexpr size_t limit = 65536;
    if (input.size() > limit) {
        input.resize(limit - static_cast<size_t>(IS_HIGH_SURROGATE(input[limit - 1]) != 0));
        input += L"\n…";
    }
    std::replace(input.begin(),input.end(),L'\0',L'\ufffd');
    const auto lines = quote::split_lines(input);

    bool leading = true, boundary = false;
    size_t precedingRule = std::string::npos;
    for (size_t i = 0; i < lines.size();) {
        const auto& line = lines[i];
        Header fields;
        const auto end = read_header(lines,i,fields);
        if (end != i) {
            if (precedingRule != std::string::npos) blocks_.resize(precedingRule);
            auto localized = fw3::maildate::korean(utf8(fields[static_cast<size_t>(Field::sent)]));
            if (!localized.empty()) fields[static_cast<size_t>(Field::sent)] = std::move(localized);
            for (const auto field : {Field::from,Field::to,Field::cc})
                simplify_addresses(fields[static_cast<size_t>(field)]);
            if (blocks_.empty() || !std::holds_alternative<std::monostate>(blocks_.back()))
                blocks_.emplace_back(std::monostate{});
            blocks_.emplace_back(headers_.size());
            headers_.push_back({std::move(fields)});
            i = end;
            leading = false;
            boundary = true;
            precedingRule = std::string::npos;
            continue;
        }
        const bool marker = forwarded_marker(line.content);
        if (marker && !leading && !boundary) {
            blocks_.emplace_back(std::monostate{});
            hasDivider_ = true;
        }
        if (!line.content.empty()) {
            leading = false;
            const bool rule = separator(line.content);
            boundary = marker || rule;
            precedingRule = rule ? blocks_.size() : std::string::npos;
        }
        const auto offset = line.raw.empty() ? 0 : static_cast<size_t>(line.raw.data()-input.data());
        blocks_.emplace_back(TextBlock{std::wstring(line.raw),offset});
        ++i;
    }
}

bool PreviewDocument::apply_assets(std::string_view initial,const PreviewImages& images) {
    if (images.body.empty()) return false;
    const bool sameBody = initial == images.body;
    // MIME extraction can expose a different quoted reply from the one already on screen.
    if (has_quote_headers() && !sameBody) return false;
    if (sameBody && images.locations.empty() && images.colors.empty()) return false;

    PreviewDocument prepared;
    prepared.load(images.body,images.locations,images.colors);
    if (has_quote_headers()) {
        if (prepared.headers_.size() != headers_.size()) return false;
        for (size_t i = 0; i < headers_.size(); ++i) {
            if (prepared.headers_[i].fields != headers_[i].fields) return false;
            prepared.headers_[i].expanded = headers_[i].expanded;
        }
    }
    *this = std::move(prepared);
    return true;
}

bool PreviewDocument::toggle(size_t action) {
    const auto quote = action / labels.size(), field = action % labels.size();
    if (quote >= headers_.size() || (field != static_cast<size_t>(Field::to) && field != static_cast<size_t>(Field::cc)) ||
        headers_[quote].fields[field].empty()) return false;
    auto& value = headers_[quote].expanded[field];
    value = !value;
    return true;
}

std::string PreviewDocument::rtf(HDC dc,int width,const fw3::ui::Context& paper,const PreviewImages& images) const {
    const auto& colors = paper.colors();
    auto rtf = std::string("{\\rtf1\\ansi\\deff0\\uc1{\\fonttbl{\\f0\\fnil Segoe UI;}") +
        fw3::ui::contactRtfFont + "}{\\colortbl;";
    for (const auto color : {colors.text,colors.muted,colors.hover,colors.border,colors.accent}) append_color(rtf,color);
    std::map<std::uint32_t,unsigned> colorIndices;
    for (const auto& span : colors_)
        for (const auto color : {span.foreground,span.background})
            if (color != UINT32_MAX && colorIndices.try_emplace(color,6+static_cast<unsigned>(colorIndices.size())).second)
                append_color(rtf,color);
    rtf += "}\\f0\\fs" + std::to_string(MulDiv(paper.body_text_size(),3,2)) + "\\cf1 ";
    const auto font = SelectObject(dc,paper.font());
    struct Restore { HDC dc; HGDIOBJ font; ~Restore() { if (font) SelectObject(dc,font); } } restore{dc,font};
    size_t nextImage = 0;
    size_t nextColor = 0;
    constexpr wchar_t marker[]{bodyImageMarker};
    const auto append_body_text = [&](std::wstring_view rest) {
            while (!rest.empty()) {
                const auto image = rest.find(L'\ufffc');
                append_text(rtf,rest.substr(0,image));
                if (image == rest.npos) break;
                if (nextImage < images_.size() && images_[nextImage].index < images.items.size()) {
                    rtf += "\\~";
                    append_text(rtf,std::wstring_view(marker,std::size(marker)));
                }
                ++nextImage;
                rest.remove_prefix(image + 1);
            }
    };
    for (size_t i = 0; i < blocks_.size(); ++i) {
        const auto& block = blocks_[i];
        if (const auto* text = std::get_if<TextBlock>(&block)) {
            size_t start = text->offset;
            const auto end = start+text->text.size();
            while (start < end) {
                while (nextColor < colors_.size() && colors_[nextColor].end <= start) ++nextColor;
                const auto* span = nextColor < colors_.size() ? &colors_[nextColor] : nullptr;
                const bool styled = span && span->start <= start;
                const auto stop = span ? std::min(end,styled ? span->end : span->start) : end;
                if (styled) {
                    rtf += '{';
                    if (span->foreground != UINT32_MAX) rtf += "\\cf" + std::to_string(colorIndices.at(span->foreground)) + ' ';
                    if (span->background != UINT32_MAX) rtf += "\\highlight" + std::to_string(colorIndices.at(span->background)) + ' ';
                }
                append_body_text(std::wstring_view(text->text).substr(start-text->offset,stop-start));
                if (styled) rtf += '}';
                start = stop;
            }
            if (i + 1 < blocks_.size()) rtf += "\\par\n";
        } else if (const auto* index = std::get_if<size_t>(&block)) {
            const auto& quote = headers_[*index];
            append_header(rtf,quote.fields,quote.expanded,*index,dc,width,paper.dpi());
        } else {
            rtf += "\\trowd\\trleft0\\trgaph0\\trrh90\\clbrdrb\\brdrs\\brdrw18\\brdrcf4\\cellx";
            rtf += std::to_string(MulDiv(width,1440,paper.dpi()));
            rtf += "\\pard\\intbl{\\fs2\\~}\\cell\\row\\pard\\cf1{\\fs6\\~\\par}\\pard\\cf1 ";
        }
    }
    if (!images.notice.empty()) {
        rtf += "\\pard\\par\\cf2 ";
        append_text(rtf,images.notice);
    }
    rtf += '}';
    return rtf;
}
}
