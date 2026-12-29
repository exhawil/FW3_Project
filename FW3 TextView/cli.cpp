#include "document.hpp"
#include "text_cli.hpp"
#include "Fw3AppLaunch.hpp"
#include "find.hpp"
#include "pdf.hpp"
#include "recent.hpp"
#include "syntax_profile.hpp"

#include <windows.h>
#include <shellapi.h>
#include <fcntl.h>
#include <io.h>
#include <algorithm>
#include <cwchar>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
namespace tv = fw3::text;

class Output {
public:
    explicit Output(DWORD device) : handle_(GetStdHandle(device)) {
        DWORD mode{};
        console_ = GetConsoleMode(handle_, &mode) != FALSE;
    }

    bool console() const noexcept { return console_; }

    void write_bytes(std::string_view data) const {
        while (!data.empty()) {
            DWORD written{};
            const auto count = static_cast<DWORD>(std::min<size_t>(data.size(), 65536));
            if (!WriteFile(handle_, data.data(), count, &written, nullptr) || !written)
                throw std::runtime_error("Could not write output.");
            data.remove_prefix(written);
        }
    }

    void write(std::wstring_view data) const {
        while (!data.empty()) {
            auto count = std::min<size_t>(data.size(), 8192);
            if (count < data.size() && data[count - 1] >= 0xd800 && data[count - 1] <= 0xdbff) --count;
            DWORD written{};
            if (console_) {
                if (!WriteConsoleW(handle_, data.data(), static_cast<DWORD>(count), &written, nullptr) || !written)
                    throw std::runtime_error("Could not write to the console.");
                data.remove_prefix(written);
                continue;
            }
            char buffer[8192 * 3];
            const auto bytes = WideCharToMultiByte(CP_UTF8, 0, data.data(), static_cast<int>(count),
                                                  buffer, sizeof(buffer), nullptr, nullptr);
            if (!bytes) throw std::runtime_error("Could not encode output.");
            write_bytes({buffer,static_cast<size_t>(bytes)});
            data.remove_prefix(count);
        }
    }

private:
    HANDLE handle_;
    bool console_{};
};

constexpr std::wstring_view help =
    L"FW3 TextView\n"
    L"Usage: fw3text <command> [--encoding ENCODING] [--numbers] [--] <file>\n"
    L"  open    Open a text, PDF or EPUB viewer window (omit file for an empty window).\n"
    L"  cat     Write the original text as UTF-8.\n"
    L"  render  Write Markdown, formatted JSON, tables, or subtitle cues.\n"
    L"  info    Print JSON with the detected format, encoding and source line count.\n"
    L"  find    Search original text and write 1-based line and UTF-16 column as TSV.\n"
    L"  formats List file patterns and their syntax lexers as TSV.\n"
    L"  history List successfully opened files, most recent first.\n"
    L"  archive Copy a file to the app data archive and print its new path.\n"
    L"  --syntax     Add the detected syntax lexer to info output.\n"
    L"  --line N     Open a file at original line N (1-based).\n"
    L"  --page N     Open a PDF at page N (1-based).\n"
    L"  --password-stdin  Read one UTF-8 password line from redirected stdin (PDF info).\n"
    L"  --numbers    Prefix output with the original line number and a tab.\n"
    L"  --query TEXT Literal text to find. Required by find.\n"
    L"  --match-case Distinguish uppercase and lowercase in find.\n"
    L"  --archived   List archived copies instead of recently opened files in history.\n"
    L"  --encoding   auto, ansi, utf8, utf16le, utf16be, utf32le, utf32be or a Windows code page.\n";

unsigned parse_encoding(std::wstring_view value) {
    if (value == L"auto") return 0;
    if (value == L"ansi") return 1;
    if (value == L"utf8") return CP_UTF8;
    if (value == L"utf16le") return 1200;
    if (value == L"utf16be") return 1201;
    if (value == L"utf32le") return 12000;
    if (value == L"utf32be") return 12001;
    unsigned result = 0;
    for (const auto c : value) {
        if (c < L'0' || c > L'9' || result > 6553) throw std::invalid_argument("Unknown encoding.");
        result = result * 10 + (c - L'0');
    }
    if (!result || result > 65535 ||
        (!IsValidCodePage(result) && result != 1200 && result != 1201 && result != 12000 && result != 12001))
        throw std::invalid_argument("Unknown encoding.");
    return result;
}

void launch(const std::filesystem::path& path, unsigned encoding, bool encodingSpecified, size_t line, size_t page) {
    auto viewer = fw3::app::executable();
    if (viewer.empty()) throw std::runtime_error("Cannot find the viewer executable.");
    viewer.replace_filename(L"FW3DocumentEdit.exe");
    std::wstring parameters = L"--view ";
    if (encodingSpecified) parameters += L"--encoding " + std::to_wstring(encoding);
    if (line) parameters += L" --line " + std::to_wstring(line);
    if (page) parameters += L" --page " + std::to_wstring(page);
    if (!path.empty()) {
        if (path.native().find(L'"') != std::wstring::npos) throw std::invalid_argument("Invalid file path.");
        parameters += L" -- " + fw3::app::quote(std::filesystem::absolute(path).native());
    }
    SHELLEXECUTEINFOW execute{};
    execute.cbSize = sizeof(execute);
    execute.fMask = SEE_MASK_FLAG_NO_UI;
    execute.lpFile = viewer.c_str();
    execute.lpParameters = parameters.empty() ? nullptr : parameters.c_str();
    execute.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&execute)) throw std::runtime_error("Cannot start FW3 TextView.");
}

void number(std::wstring& chunk, size_t line) {
    if (line) chunk += std::to_wstring(line);
    chunk += L'\t';
}

void find_source(const Output& out, const std::filesystem::path& path, unsigned encoding,
                 const tv::TextQuery& query) {
    // Queries cannot contain line breaks. Keep only the suffix that could start
    // a match in the next block, even for files with no newlines.
    std::wstring window, result;
    size_t row = 1, column = 1;
    bool previousCR = false;
    tv::stream_source(path, encoding, [&](std::wstring_view input) {
        while (!input.empty()) {
            const auto part = input.substr(0, 32768);
            input.remove_prefix(part.size());
            window.append(part);
            size_t pos = 0;
            const auto advance = [&](size_t end) {
                while (pos < end) {
                    const auto ch = window[pos++];
                    if (ch == L'\r' || ch == L'\n') {
                        if (ch != L'\n' || !previousCR) ++row;
                        column = 1;
                    } else ++column;
                    previousCR = ch == L'\r';
                }
            };
            while (window.size() - pos >= query.size()) {
                const auto hit = query.next(window, pos);
                if (hit == window.npos) {
                    advance(window.size() - query.size() + 1);
                    break;
                }
                advance(hit);
                number(result, row);
                result += std::to_wstring(column);
                result += L'\n';
                if (result.size() >= 8192) {
                    out.write(result);
                    result.clear();
                }
                pos += query.size();
                column += query.size();
                previousCR = false;
            }
            window.erase(0, pos);
        }
    });
    out.write(result);
}

void source(const Output& out, const tv::Document& doc, bool numbered) {
    if (!numbered) {
        out.write(doc.text);
        return;
    }
    std::wstring chunk;
    for (size_t i = 0; i < doc.starts.size(); ++i) {
        number(chunk, i + 1);
        const auto end = i + 1 == doc.starts.size() ? doc.text.size() : doc.starts[i + 1];
        chunk.append(doc.text, doc.starts[i], end - doc.starts[i]);
        if (chunk.size() >= 8192) {
            out.write(chunk);
            chunk.clear();
        }
    }
    out.write(chunk);
}

void render(const Output& out, const tv::Document& doc, bool numbered) {
    if (!tv::has_preview(doc.format)) {
        source(out, doc, numbered);
        return;
    }
    std::wstring chunk;
    for (const auto& row : doc.preview.rows) {
        if (numbered) number(chunk, row.line);
        if (row.rule) chunk += L"────────";
        chunk.append(row.indent * 2, L' ');
        if (row.quoted && !row.tabular) chunk += L"│ ";
        bool first = true;
        for (const auto& cell : row.cells) {
            if (!first) chunk += L'\t';
            first = false;
            for (const auto& run : cell) {
                if (doc.preview.table && run.text.find_first_of(L"\"\t\r\n") != std::wstring::npos) {
                    chunk += L'"';
                    for (const auto ch : run.text) {
                        if (ch == L'"') chunk += L'"';
                        chunk += ch;
                    }
                    chunk += L'"';
                } else {
                    chunk += run.text;
                }
            }
        }
        chunk += L'\n';
        if (chunk.size() >= 8192) {
            out.write(chunk);
            chunk.clear();
        }
    }
    out.write(chunk);
}

} // namespace

int fw3::text::run_cli(int argc, wchar_t** argv) {
    const Output out(STD_OUTPUT_HANDLE);
    const Output err(STD_ERROR_HANDLE);
    try {
        if (argc == 1 || std::wstring_view(argv[1]) == L"--help" || std::wstring_view(argv[1]) == L"-h") {
            out.write(help);
            return 0;
        }
        const std::wstring_view command(argv[1]);
        if (command == L"history" || command == L"archive") {
            if (argc == 3 && std::wstring_view(argv[2]) == L"--help") { out.write(help); return 0; }
            if (command == L"history" && argc == 2) {
                for (const auto& file : tv::read_recent_files()) out.write(file.native() + L"\n");
            } else if (command == L"history" && argc == 3 && std::wstring_view(argv[2]) == L"--archived") {
                for (const auto& entry : tv::read_archive_entries()) out.write(entry.copy.native() + L"\n");
            } else if (command == L"archive" && (argc == 3 || (argc == 4 && std::wstring_view(argv[2]) == L"--"))) {
                const std::wstring_view file(argv[argc - 1]);
                if (file.empty() || (argc == 3 && file.starts_with(L'-')))
                    throw std::invalid_argument("Usage: fw3text archive [--] FILE");
                out.write(tv::archive_file(std::filesystem::absolute(file)).native() + L"\n");
            } else throw std::invalid_argument("Invalid arguments. Run fw3text --help.");
            return 0;
        }
        if (command == L"formats" && argc == 2) {
            out.write(L"language\tlexer\tpatterns\n");
            out.write(L"EPUB\t\t*.epub\nPDF\t\t*.pdf\n");
            for (const auto& profile : tv::syntax_profiles()) {
                const std::string_view lexer(profile.lexer);
                out.write(std::wstring(profile.title) + L"\t" + std::wstring(lexer.begin(), lexer.end()) +
                          L"\t" + profile.masks + L"\n");
            }
            return 0;
        }
        if (command != L"open" && command != L"cat" && command != L"render" && command != L"info" && command != L"find")
            throw std::invalid_argument("Unknown command. Run fw3text --help.");
        std::filesystem::path path;
        unsigned encoding = 0;
        bool encodingSpecified = false;
        size_t line = 0;
        size_t page = 0;
        bool numbered = false;
        bool syntax = false;
        bool passwordStdin = false;
        bool matchCase = false;
        std::optional<std::wstring> query;
        bool options = true;
        for (int i = 2; i < argc; ++i) {
            const std::wstring_view arg(argv[i]);
            if (options && arg == L"--") options = false;
            else if (options && arg == L"--encoding" && i + 1 < argc) {
                encoding = parse_encoding(argv[++i]);
                encodingSpecified = true;
            }
            else if (options && arg == L"--line" && i + 1 < argc) {
                line = tv::parse_line_number(argv[++i]);
                if (!line) throw std::invalid_argument("--line requires a positive line number.");
            } else if (options && arg == L"--page" && i + 1 < argc) {
                page = tv::parse_line_number(argv[++i]);
                if (!page) throw std::invalid_argument("--page requires a positive page number.");
            }
            else if (options && arg == L"--numbers") numbered = true;
            else if (options && arg == L"--syntax") syntax = true;
            else if (options && arg == L"--password-stdin") passwordStdin = true;
            else if (options && arg == L"--query" && i + 1 < argc) query = argv[++i];
            else if (options && arg == L"--match-case") matchCase = true;
            else if (options && arg == L"--help") { out.write(help); return 0; }
            else if ((!options || !arg.starts_with(L'-')) && path.empty()) path = arg;
            else throw std::invalid_argument("Invalid arguments. Run fw3text --help.");
        }
        if (numbered && command != L"cat" && command != L"render")
            throw std::invalid_argument("--numbers applies to cat and render.");
        if (syntax && command != L"info") throw std::invalid_argument("--syntax applies to info.");
        if ((query || matchCase) && command != L"find")
            throw std::invalid_argument("--query and --match-case apply to find.");
        std::optional<tv::TextQuery> findQuery;
        if (command == L"find") {
            if (!query) throw std::invalid_argument("find requires --query TEXT.");
            findQuery.emplace(std::move(*query), matchCase);
        }
        const bool pdf = tv::is_pdf(path);
        if (passwordStdin && (command != L"info" || !pdf))
            throw std::invalid_argument("--password-stdin requires info and a PDF file path.");
        if (line && (command != L"open" || path.empty() || pdf))
            throw std::invalid_argument("--line requires open and a text file path.");
        if (page && (command != L"open" || !pdf))
            throw std::invalid_argument("--page requires open and a PDF file path.");
        if (pdf && encodingSpecified) throw std::invalid_argument("--encoding applies to text files.");
        if (command == L"open") launch(path, encoding, encodingSpecified, line, page);
        else {
            if (path.empty()) throw std::invalid_argument("A file path is required.");
            if (pdf) {
                if (command != L"info" || syntax)
                    throw std::invalid_argument("PDF supports the open and info commands.");
                struct PasswordInput {
                    char bytes[4096]{};
                    ~PasswordInput() { SecureZeroMemory(bytes, sizeof(bytes)); }
                } password;
                if (passwordStdin) {
                    const auto type = GetFileType(GetStdHandle(STD_INPUT_HANDLE));
                    if (type != FILE_TYPE_PIPE && type != FILE_TYPE_DISK)
                        throw std::invalid_argument("--password-stdin requires redirected input.");
                    if (_setmode(_fileno(stdin), _O_BINARY) == -1 ||
                        !std::cin.getline(password.bytes, sizeof(password.bytes)))
                        throw std::runtime_error("Could not read the PDF password from stdin.");
                    const auto length = std::cin.gcount() - (std::cin.eof() ? 0 : 1);
                    if (std::find(password.bytes, password.bytes + length, '\0') != password.bytes + length)
                        throw std::invalid_argument("The PDF password contains a NUL byte.");
                    if (length && password.bytes[length - 1] == '\r') password.bytes[length - 1] = '\0';
                }
                const auto document = tv::open_pdf(path, passwordStdin ? password.bytes : nullptr);
                out.write(L"{\"format\":\"PDF\",\"pages\":" + std::to_wstring(tv::pdf_pages(*document)) + L"}\n");
                return 0;
            }
            if (command == L"cat" && !numbered) {
                std::function<void(std::string_view)> bytes;
                if (!out.console()) bytes = [&](auto data) { out.write_bytes(data); };
                tv::stream_source(path, encoding, [&](auto chunk) { out.write(chunk); }, bytes);
                return 0;
            }
            if (findQuery) {
                find_source(out, path, encoding, *findQuery);
                return 0;
            }
            const auto doc = tv::load(path, encoding, command == L"render");
            if (command == L"cat") source(out, doc, true);
            else if (command == L"render") {
                if (!doc.previewError.empty()) {
                    err.write(L"fw3text: " + doc.previewError + L"\n");
                    return 1;
                }
                render(out, doc, numbered);
            }
            else {
                auto result = L"{\"format\":\"" + std::wstring(tv::name(doc.format)) +
                              L"\",\"encoding\":\"" + doc.encoding + L"\",\"lines\":" +
                              std::to_wstring(doc.starts.size());
                if (syntax) {
                    const auto* profile = tv::detect_syntax(path.filename().wstring(), doc.text);
                    if (profile) {
                        const std::string_view lexer(profile->lexer);
                        result += L",\"syntax\":\"" + std::wstring(lexer.begin(), lexer.end()) + L'"';
                    } else result += L",\"syntax\":null";
                }
                out.write(result + L"}\n");
            }
        }
        return 0;
    } catch (const std::exception& error) {
        try {
            const std::string_view value = error.what();
            err.write(L"fw3text: " + std::wstring(value.begin(), value.end()) + L"\n");
        } catch (...) {
            return 1;
        }
        return dynamic_cast<const std::invalid_argument*>(&error) ? 2 : 1;
    }
}
