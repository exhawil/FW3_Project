#include "document.hpp"
#include "archive_reader.hpp"
#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>
#include <unordered_map>
#include <algorithm>

namespace fw3::text {
namespace {
using Microsoft::WRL::ComPtr;
using namespace std::literals;
void check(HRESULT hr) {
    if (FAILED(hr)) throw std::runtime_error("Invalid EPUB XML.");
}

std::wstring attribute(IXmlReader& reader, const wchar_t* name) {
    if (reader.MoveToAttributeByName(name, nullptr) != S_OK) return {};
    const wchar_t* value{};
    check(reader.GetValue(&value, nullptr));
    std::wstring result(value);
    check(reader.MoveToElement());
    return result;
}

template<class Visitor>
void parse(const std::string& xml, std::stop_token stop, Visitor visit) {
    ComPtr<IStream> input;
    input.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(xml.data()), static_cast<UINT>(xml.size())));
    ComPtr<IXmlReader> reader;
    check(CreateXmlReader(IID_PPV_ARGS(&reader), nullptr));
    check(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
    check(reader->SetInput(input.Get()));
    XmlNodeType type{};
    HRESULT hr{};
    while ((hr = reader->Read(&type)) == S_OK) {
        if (stop.stop_requested()) throw std::runtime_error("Cancelled.");
        const wchar_t* value{};
        if (type == XmlNodeType_Element || type == XmlNodeType_EndElement)
            check(reader->GetLocalName(&value, nullptr));
        else if (type == XmlNodeType_Text || type == XmlNodeType_CDATA || type == XmlNodeType_Whitespace)
            check(reader->GetValue(&value, nullptr));
        else continue;
        visit(*reader.Get(), type, std::wstring_view(value));
    }
    check(hr);
}

std::string entry(const std::wstring& name) {
    const auto bytes = std::filesystem::path(name).generic_u8string();
    return std::string(bytes.begin(), bytes.end());
}

void chapter(std::string xml, Document& doc, bool preview, std::stop_token stop) {
    // XHTML commonly includes an external DOCTYPE. Never resolve external entities.
    const auto declaration = xml.find("<!DOCTYPE");
    if (declaration != std::string::npos) {
        const auto end = xml.find('>', declaration);
        if (end != std::string::npos) xml.erase(declaration, end - declaration + 1);
    }
    for (size_t pos = 0; (pos = xml.find("&nbsp;", pos)) != std::string::npos; pos += 6)
        xml.replace(pos, 6, "&#160;");
    bool body = false, space = false;
    unsigned skip = 0;
    auto& text = doc.text;
    size_t lineStart = text.size(), runStart = text.size();
    unsigned headingLevel = 0;
    std::vector<unsigned> styles{normal};
    std::vector<Run> runs;
    auto flush = [&] {
        if (preview && text.size() > runStart)
            append(runs, std::wstring_view(text).substr(runStart), styles.back());
        runStart = text.size();
    };
    auto newline = [&] {
        if (text.size() > lineStart) {
            if (preview) {
                flush();
                auto& view = doc.preview;
                if (view.rows.size() >= 500000) throw std::runtime_error("Too many EPUB paragraphs.");
                auto& row = view.rows.emplace_back(view.rows.size() + 1);
                row.heading = headingLevel;
                row.cells.emplace_back(std::move(runs));
                view.widest = std::max(view.widest, text.size() - lineStart);
            }
            text += L'\n';
            lineStart = runStart = text.size();
        }
        headingLevel = 0;
        space = false;
    };
    parse(xml, stop, [&](IXmlReader& reader, XmlNodeType type, std::wstring_view name) {
        if (text.size() > 32 * 1024 * 1024) throw std::runtime_error("EPUB text limit exceeded.");
        const bool start = type == XmlNodeType_Element;
        if (start || type == XmlNodeType_EndElement) {
            if (name == L"body") { body = start; return; }
            if (!body) return;
            if (skip || name == L"script" || name == L"style" || name == L"noscript") {
                if (start && !reader.IsEmptyElement()) ++skip;
                else if (!start && skip) --skip;
                return;
            }
            const bool heading = name.size() == 2 && name[0] == L'h' && name[1] >= '1' && name[1] <= '6';
            if (heading || name == L"p" || name == L"br" || name == L"section" || name == L"div" ||
                name == L"li" || name == L"tr" || name == L"blockquote") newline();
            if (heading && start) headingLevel = name[1] - '0';
            if (start && !reader.IsEmptyElement()) {
                unsigned style = styles.back();
                if (name == L"b" || name == L"strong") style |= bold;
                if (name == L"i" || name == L"em") style |= italic;
                if (name == L"code") style |= mono;
                if (name == L"del" || name == L"s") style |= strike;
                if (style != styles.back()) flush();
                styles.push_back(style);
            } else if (!start && styles.size() > 1) {
                if (styles.back() != styles[styles.size() - 2]) flush();
                styles.pop_back();
            }
            if (name == L"li" && start) text += L"• ";
            if (name == L"td" && !start) space = true;
            if (name == L"img" && start) text += attribute(reader, L"alt");
        } else if (body && !skip) {
            for (auto ch : name) {
                if (iswspace(ch)) space = true;
                else {
                    if (space && !text.empty() && text.back() != L'\n' && text.back() != L' ') text += L' ';
                    space = false;
                    text += ch;
                }
            }
        }
    });
    newline();
}
}

void read_epub(Document& doc, std::span<const unsigned char> bytes, bool preview, std::stop_token stop) {
    ArchiveReader book(bytes);
    std::wstring package;
    parse(book.read("META-INF/container.xml"), stop, [&](IXmlReader& reader, XmlNodeType type, auto tag) {
        if (type == XmlNodeType_Element && tag == L"rootfile" && package.empty())
            package = attribute(reader, L"full-path");
    });
    std::unordered_map<std::wstring, std::wstring> items;
    std::vector<std::wstring> spine;
    parse(book.read(entry(package)), stop, [&](IXmlReader& reader, XmlNodeType type, auto tag) {
        if (type != XmlNodeType_Element) return;
        if (tag == L"item") items[attribute(reader, L"id")] = attribute(reader, L"href");
        if (tag == L"itemref") spine.push_back(attribute(reader, L"idref"));
    });
    for (const auto& id : spine) {
        auto href = items.at(id);
        href = href.substr(0, href.find_first_of(L"#?"));
        check(UrlUnescapeW(href.data(), nullptr, nullptr, URL_UNESCAPE_INPLACE | URL_UNESCAPE_AS_UTF8));
        href.resize(wcslen(href.c_str()));
        const auto path = (std::filesystem::path(package).parent_path() / href).lexically_normal();
        chapter(book.read(entry(path.wstring())), doc, preview, stop);
    }
    if (doc.text.empty()) throw std::runtime_error("EPUB has no readable XHTML text.");
    doc.encoding = L"Unicode";
}
}
