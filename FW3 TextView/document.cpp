#include "document.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace fw3::text {
namespace {

struct File {
    HANDLE handle = INVALID_HANDLE_VALUE;
    HANDLE mapping{};
    const unsigned char* data{};
    size_t size{};

    ~File() {
        if (data) UnmapViewOfFile(data);
        if (mapping) CloseHandle(mapping);
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }

    void open(const std::filesystem::path& path) {
        handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle == INVALID_HANDLE_VALUE) fail("open");
        LARGE_INTEGER bytes{};
        if (!GetFileSizeEx(handle, &bytes)) fail("size");
        if (bytes.QuadPart > INT_MAX) throw std::runtime_error("File exceeds the 2 GiB viewer limit.");
        size = static_cast<size_t>(bytes.QuadPart);
        if (size == 0) return;
        mapping = CreateFileMappingW(handle, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mapping) fail("map");
        data = static_cast<const unsigned char*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        if (!data) fail("map");
    }

    [[noreturn]] static void fail(const char* operation) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
    }
};

using Bytes = std::span<const unsigned char>;

bool starts_with(Bytes bytes, std::initializer_list<unsigned char> prefix) {
    return bytes.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), bytes.begin());
}

struct Bom {
    unsigned page;
    size_t length;
};

Bom bom(Bytes bytes) {
    if (starts_with(bytes, {0xff, 0xfe, 0, 0})) return {12000, 4};
    if (starts_with(bytes, {0, 0, 0xfe, 0xff})) return {12001, 4};
    if (starts_with(bytes, {0xef, 0xbb, 0xbf})) return {65001, 3};
    if (starts_with(bytes, {0xff, 0xfe})) return {1200, 2};
    if (starts_with(bytes, {0xfe, 0xff})) return {1201, 2};
    return {};
}

unsigned wide_guess(Bytes bytes) {
    // Detect ASCII-heavy UTF-16/32 without a BOM. Other distributions need a code page hint.
    const auto sampled = std::min<size_t>(bytes.size(), 4096);
    if (sampled < 4) return 0;
    size_t zeros[4]{};
    for (size_t i = 0; i < sampled / 4 * 4; ++i) zeros[i % 4] += bytes[i] == 0;
    const auto pairs = sampled / 4;
    const auto high = pairs * 3 / 4;
    const auto low = pairs / 4;
    if (bytes.size() % 4 == 0) {
        if (zeros[0] <= low && zeros[1] > high && zeros[2] > high && zeros[3] > high) return 12000;
        if (zeros[3] <= low && zeros[0] > high && zeros[1] > high && zeros[2] > high) return 12001;
    }
    if (bytes.size() % 2 == 0) {
        if (zeros[0] + zeros[2] <= 2 * low && zeros[1] + zeros[3] > 2 * high) return 1200;
        if (zeros[1] + zeros[3] <= 2 * low && zeros[0] + zeros[2] > 2 * high) return 1201;
    }
    return 0;
}

bool decode_bytes(Bytes bytes, unsigned page, std::wstring& output) {
    if (bytes.empty()) return true;
    const auto* data = reinterpret_cast<const char*>(bytes.data());
    const int length = static_cast<int>(bytes.size());
    const auto flags = page == CP_UTF8 || page == 54936 ? MB_ERR_INVALID_CHARS : 0;
    const int count = MultiByteToWideChar(page, flags, data, length, nullptr, 0);
    if (!count) return false;
    output.resize(count);
    return MultiByteToWideChar(page, flags, data, length, output.data(), count) == count;
}

void decode_wide(Bytes bytes, unsigned page, std::wstring& output, std::stop_token stop) {
    const size_t stride = page >= 12000 ? 4 : 2;
    const bool bigEndian = page == 1201 || page == 12001;
    if (bytes.size() % stride) throw std::runtime_error("Incomplete Unicode code unit.");
    output.reserve(bytes.size() / stride);
    for (size_t i = 0; i < bytes.size(); i += stride) {
        if ((i & 0xffff) == 0 && stop.stop_requested()) throw std::runtime_error("Cancelled.");
        unsigned value = 0;
        for (size_t j = 0; j < stride; ++j)
            value = (value << 8) | bytes[i + (bigEndian ? j : stride - 1 - j)];
        if (stride == 4 && (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)))
            throw std::runtime_error("Invalid UTF-32 code point.");
        if (value > 0xffff) {
            output.push_back(static_cast<wchar_t>(0xd800 + ((value - 0x10000) >> 10)));
            value = 0xdc00 + ((value - 0x10000) & 0x3ff);
        }
        output.push_back(static_cast<wchar_t>(value));
    }
}

bool is_wide(unsigned page) {
    return page == 1200 || page == 1201 || page == 12000 || page == 12001;
}

bool binary_control(unsigned ch) {
    return ch < 32 && ch != L'\t' && ch != L'\r' && ch != L'\n' &&
           ch != L'\f' && ch != L'\v' && ch != 0x1b;
}

void validate_controls(size_t controls, size_t units) {
    if (controls > 0 && controls > units / 32)
        throw std::runtime_error("File appears to be binary (control characters).");
}

unsigned decode(Bytes bytes, unsigned requested, std::wstring& output, std::stop_token stop) {
    const auto signature = bom(bytes);
    unsigned page = requested == 1 ? GetACP() : requested;
    if (!page) page = signature.page ? signature.page : wide_guess(bytes);
    if (page && page == signature.page) bytes = bytes.subspan(signature.length);
    if (is_wide(page)) {
        decode_wide(bytes, page, output, stop);
        return page;
    }
    if (page) {
        if (!decode_bytes(bytes, page, output)) throw std::runtime_error("Cannot decode the selected encoding.");
        return page;
    }
    if (decode_bytes(bytes, CP_UTF8, output)) return CP_UTF8;
    page = GetACP();
    // A UTF-8 system locale still needs a fallback for common legacy Western files.
    if (page == CP_UTF8) page = 1252;
    if (!decode_bytes(bytes, page, output)) throw std::runtime_error("Cannot decode text.");
    return page;
}

bool contains(std::wstring_view list, std::wstring_view word) {
    while (!list.empty()) {
        const auto end = list.find(L' ');
        if (list.substr(0, end) == word) return true;
        if (end == list.npos) break;
        list.remove_prefix(end + 1);
    }
    return false;
}

// Format signatures are ASCII in both the UTF-8 editor and UTF-16 reader.
template<class Char>
bool starts_ascii(std::basic_string_view<Char> contents, std::string_view prefix) {
    return contents.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), contents.begin());
}

template<class Char>
Format file_format(std::wstring_view ext, std::wstring_view filename, std::basic_string_view<Char> contents) {
    if (contains(L".fw3doc .md .markdown .mdown .mkd .mkdn .mkdown .mdwn .rmd .qmd", ext)) return Format::markdown;
    if (ext == L".csv") return Format::csv;
    if (ext == L".tsv" || ext == L".tab") return Format::tsv;
    if (ext == L".psv") return Format::psv;
    if (ext == L".srt" || ext == L".vtt" || starts_ascii(contents, "WEBVTT\n") ||
        starts_ascii(contents, "WEBVTT\r")) return Format::subtitle;
    if (contains(L".json .jsonl .jsonc .ndjson .geojson .ipynb .webmanifest", ext)) return Format::json;
    if (contains(L".html .htm .xhtml .xml .svg .xsl .xslt .xsd .xaml .plist .rss .atom .wsdl .csproj .vcxproj .props .targets", ext))
        return Format::markup;
    if (contains(L".ini .inf .cfg .conf .toml .yaml .yml .properties .env .editorconfig .reg .desktop .service .gitconfig .gitignore .gitattributes", ext) ||
        filename == L".env" || filename.starts_with(L".env.")) return Format::config;
    if (contains(L".diff .patch", ext)) return Format::diff;
    if (ext == L".log" || filename.ends_with(L".log")) return Format::log;
    if (contains(L".c .cc .cpp .cxx .h .hh .hpp .hxx .cs .java .kt .kts .go .rs .swift .m .mm .js .jsx .mjs .cjs .ts .tsx .vue .svelte .css .scss .less .py .pyw .rb .php .pl .lua .sql .sh .bash .zsh .fish .ps1 .psm1 .psd1 .cmd .bat .vbs .r .jl .dart .zig .scala .groovy .cmake .ninja .asm .s .vb .fs .clj .ex .exs .adoc .tex", ext) ||
        contains(L"makefile gnumakefile dockerfile cmakelists.txt rakefile gemfile", filename) || starts_ascii(contents, "#!"))
        return Format::code;
    while (!contents.empty() && (contents.front() == ' ' || contents.front() == '\t' ||
           contents.front() == '\r' || contents.front() == '\n')) contents.remove_prefix(1);
    if (starts_ascii(contents, "<?xml")) return Format::markup;
    return Format::plain;
}

void index(Document& doc, std::stop_token stop, bool explicitEncoding) {
    size_t width = 0;
    size_t controls = 0;
    for (size_t i = 0; i < doc.text.size(); ++i) {
        if ((i & 0xffff) == 0 && stop.stop_requested()) throw std::runtime_error("Cancelled.");
        const auto ch = doc.text[i];
        if (ch == L'\r' || ch == L'\n') {
            doc.widest = std::max(doc.widest, width);
            width = 0;
            if (ch == L'\r' && i + 1 < doc.text.size() && doc.text[i + 1] == L'\n') ++i;
            doc.starts.push_back(i + 1);
        } else if (ch == L'\t') {
            width += 4 - width % 4;
        } else {
            if (ch == 0 && !explicitEncoding) throw std::runtime_error("File appears to be binary (NUL character).");
            if (binary_control(ch)) ++controls;
            width += ch >= 0x2e80 ? 2 : 1;
        }
    }
    if (!explicitEncoding) validate_controls(controls, doc.text.size());
    doc.widest = std::max(doc.widest, width);
}

View separated(const Document& doc, wchar_t delimiter, std::stop_token stop) {
    View view;
    view.table = true;
    Row row(1);
    std::wstring cell;
    bool quoted = false;
    bool closed = false;
    size_t line = 1;
    const auto finish_cell = [&] {
        row.cells.emplace_back();
        row.cells.back().push_back({std::move(cell), normal});
        cell.clear();
        closed = false;
    };
    const auto finish_row = [&] {
        finish_cell();
        measure_cells(view, row);
        view.rows.push_back(std::move(row));
        row = Row(line);
    };
    for (size_t i = 0; i < doc.text.size(); ++i) {
        if ((i & 0xffff) == 0 && stop.stop_requested()) throw std::runtime_error("Cancelled.");
        const auto c = doc.text[i];
        if (c == L'\r' || c == L'\n') {
            if (c == L'\r' && i + 1 < doc.text.size() && doc.text[i + 1] == L'\n') ++i;
            ++line;
            if (quoted) cell += L'\n';
            else finish_row();
        } else if (c == L'"' && quoted) {
            if (i + 1 < doc.text.size() && doc.text[i + 1] == L'"') {
                cell += L'"';
                ++i;
            } else {
                quoted = false;
                closed = true;
            }
        } else if (quoted) {
            cell += c;
        } else if (c == delimiter) {
            finish_cell();
        } else if (c == L'"' && cell.empty() && !closed &&
                   (delimiter != L'\t' || doc.text.find(L'"', i + 1) != std::wstring::npos)) {
            quoted = true;
        } else if (closed) {
            if (c != L' ') throw std::runtime_error("Unexpected text after a quoted field.");
        } else {
            cell += c;
        }
    }
    if (quoted) throw std::runtime_error("Unclosed quoted field.");
    if (!doc.text.empty() && (doc.text.back() != L'\n' && doc.text.back() != L'\r')) finish_row();
    return view;
}

} // namespace

Document markdown_draft(std::wstring text, std::wstring extension) {
    Document doc;
    doc.extension = std::move(extension);
    std::transform(doc.extension.begin(), doc.extension.end(), doc.extension.begin(), std::towlower);
    doc.text = std::move(text);
    index(doc, {}, true);
    doc.format = Format::markdown;
    doc.preview = markdown(doc, {});
    return doc;
}

std::wstring_view Document::line(size_t i) const noexcept {
    auto end = i + 1 < starts.size() ? starts[i + 1] : text.size();
    const auto start = starts[i];
    while (end > start && (text[end - 1] == L'\n' || text[end - 1] == L'\r')) --end;
    return {text.data() + start, end - start};
}

size_t Document::line_at(size_t offset) const noexcept {
    return static_cast<size_t>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin());
}

std::wstring_view name(Format format) noexcept {
    constexpr std::wstring_view names[]{L"Text", L"Markdown", L"CSV", L"TSV", L"JSON",
        L"HTML / XML", L"Configuration", L"Code", L"Diff", L"Log", L"PSV", L"Subtitles", L"EPUB"};
    return names[static_cast<size_t>(format)];
}

std::wstring encoding_name(unsigned page) {
    switch (page) {
    case 1200: return L"UTF-16 LE";
    case 1201: return L"UTF-16 BE";
    case 12000: return L"UTF-32 LE";
    case 12001: return L"UTF-32 BE";
    case CP_UTF8: return L"UTF-8";
    default: return L"CP" + std::to_wstring(page);
    }
}

bool has_preview(Format format) noexcept {
    return format == Format::epub || format == Format::markdown || format == Format::csv || format == Format::tsv ||
           format == Format::json || format == Format::psv || format == Format::subtitle;
}

size_t parse_line_number(std::wstring_view value) noexcept {
    size_t number = 0;
    for (const auto ch : value) {
        if (ch < L'0' || ch > L'9' || number > (UINT32_MAX - (ch - L'0')) / 10) return 0;
        number = number * 10 + (ch - L'0');
    }
    return number;
}

template<class Char>
static Format source_format(const std::filesystem::path& path, std::wstring& extension, std::basic_string_view<Char> text) {
    extension = path.extension().wstring();
    auto filename = path.filename().wstring();
    const auto lower = [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); };
    std::transform(extension.begin(), extension.end(), extension.begin(), lower);
    std::transform(filename.begin(), filename.end(), filename.begin(), lower);
    return extension == L".epub" ? Format::epub : file_format(extension, filename, text);
}

static void validate_text(std::wstring_view text) {
    size_t controls = 0;
    for (const auto ch : text) {
        if (!ch) throw std::runtime_error("File appears to be binary (NUL character).");
        if (binary_control(ch)) ++controls;
    }
    validate_controls(controls, text.size());
}

Format source_format(const std::filesystem::path& path, std::string_view utf8) {
    std::wstring extension;
    return source_format(path, extension, utf8);
}

static void prepare(Document& doc, const std::filesystem::path& path, bool preview, bool explicitEncoding,
                    std::stop_token stop) {
    index(doc, stop, explicitEncoding);
    doc.format = source_format(path, doc.extension, std::wstring_view(doc.text));
    if (doc.format == Format::epub) return;
    if (preview && has_preview(doc.format)) {
        try {
            if (doc.format == Format::markdown) doc.preview = markdown(doc, stop);
            else if (doc.format == Format::json) doc.preview = json(doc, stop);
            else if (doc.format == Format::subtitle) doc.preview = subtitles(doc, stop);
            else {
                const auto delimiter = doc.format == Format::csv ? L',' : doc.format == Format::psv ? L'|' : L'\t';
                doc.preview = separated(doc, delimiter, stop);
            }
        } catch (const std::runtime_error& error) {
            const std::string_view message = error.what();
            doc.previewError.assign(message.begin(), message.end());
        }
    }
}

void read_epub(Document&, Bytes, bool, std::stop_token);

Document load(const std::filesystem::path& path, unsigned codePage, bool preview, std::stop_token stop) {
    Document doc;
    {
        File file;
        file.open(path);
        if (!_wcsicmp(path.extension().c_str(), L".epub")) read_epub(doc, {file.data, file.size}, preview, stop);
        else doc.encoding = encoding_name(decode({file.data, file.size}, codePage, doc.text, stop));
    }
    prepare(doc, path, preview, codePage != 0, stop);
    return doc;
}

Document preview_draft(const std::filesystem::path& name, std::wstring text) {
    Document doc;
    doc.text = std::move(text);
    prepare(doc, name, true, true, {});
    return doc;
}

unsigned stream_source(const std::filesystem::path& path, unsigned codePage,
                   const std::function<void(std::wstring_view)>& write,
                   const std::function<void(std::string_view)>& writeUtf8) {
    if (!_wcsicmp(path.extension().c_str(), L".epub")) {
        write(load(path, 0, false).text);
        return 0;
    }
    File file;
    file.open(path);
    if (!file.size) return codePage == 1 ? GetACP() : codePage ? codePage : CP_UTF8;
    const Bytes bytes{file.data, file.size};
    const auto signature = bom(bytes);
    unsigned page = codePage == 1 ? GetACP() : codePage;
    if (!page) page = signature.page ? signature.page : wide_guess(bytes);
    if (page == 0 || page == CP_UTF8) {
        const auto text = bytes.subspan(signature.page == CP_UTF8 ? signature.length : 0);
        if (text.empty()) return CP_UTF8;
        const auto* input = reinterpret_cast<const char*>(text.data());
        const auto length = static_cast<int>(text.size());
        const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input, length, nullptr, 0);
        if (units) {
            if (!codePage) {
                size_t controls = 0;
                for (const auto ch : text) {
                    if (!ch) throw std::runtime_error("File appears to be binary (NUL character).");
                    if (binary_control(ch)) ++controls;
                }
                validate_controls(controls, units);
            }
            // Only forward the original bytes once the entire input passed validation.
            if (writeUtf8) {
                writeUtf8({input, text.size()});
                return CP_UTF8;
            }
            std::array<wchar_t, 16384> buffer;
            for (size_t offset = 0; offset < text.size();) {
                auto end = std::min(offset + buffer.size(), text.size());
                while (end < text.size() && (text[end] & 0xc0) == 0x80) --end;
                const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input + offset,
                                                       static_cast<int>(end - offset), buffer.data(),
                                                       static_cast<int>(buffer.size()));
                if (!count) throw std::runtime_error("Cannot decode text.");
                write({buffer.data(), static_cast<size_t>(count)});
                offset = end;
            }
            return CP_UTF8;
        }
        if (page == CP_UTF8) throw std::runtime_error("Cannot decode the selected encoding.");
    }
    std::wstring decoded;
    page = decode(bytes, codePage, decoded, {});
    if (!codePage) validate_text(decoded);
    write(decoded);
    return page;
}

void append(std::vector<Run>& runs, std::wstring_view text, unsigned ink) {
    if (text.empty()) return;
    if (!runs.empty() && runs.back().ink == ink) runs.back().text.append(text);
    else runs.push_back({std::wstring(text), ink});
}

void measure_cells(View& view, const Row& row) {
    if (view.columnWidths.size() < row.cells.size()) view.columnWidths.resize(row.cells.size());
    for (size_t i = 0; i < row.cells.size(); ++i) {
        size_t width = 0;
        for (const auto& run : row.cells[i])
            for (const auto ch : run.text) width += ch == L'\t' ? 4 : (ch >= 0x2e80 ? 2 : 1);
        view.columnWidths[i] = std::max(view.columnWidths[i], width);
    }
}

} // namespace fw3::text
