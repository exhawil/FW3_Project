#include "docedit.hpp"
#include "Fw3AppLaunch.hpp"

#include <array>
#include <vector>
#include <windows.h>

namespace {
namespace de = docedit;
namespace fs = std::filesystem;

constexpr std::string_view help =
    "FW3 Document Edit\n"
    "Usage: fw3docedit <command> [--] FILE\n"
    "  open [FILE]  Open the editor window. PDF and EPUB open read-only.\n"
    "  cat FILE     Stream original text in UTF-8 via FW3 TextView.\n"
    "  render FILE  Stream the formatted text preview via FW3 TextView.\n"
    "  info FILE    Print format and encoding metadata via FW3 TextView.\n"
    "  find --query TEXT [--match-case] [--] FILE  Print line and UTF-16 column as TSV.\n"
    "  formats      List FW3 TextView syntax patterns as TSV.\n"
    "  write FILE   Save replacement text from UTF-8 stdin and print the path.\n"
    "               Existing files keep their encoding. New files use UTF-8.\n";

std::string read_input() {
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode{};
    if (GetConsoleMode(input, &mode))
        throw de::Error(L"write 명령에는 UTF-8 표준 입력을 연결하세요.");
    std::string result;
    std::array<char, 65536> buffer{};
    for (;;) {
        DWORD read{};
        if (!ReadFile(input, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) {
            if (GetLastError() == ERROR_BROKEN_PIPE) break;
            throw de::Error(L"표준 입력을 읽을 수 없습니다.");
        }
        if (!read) break;
        if (read > de::maxTextBytes - result.size())
            throw de::Error(L"파일이 편집 가능한 크기를 초과합니다.");
        result.append(buffer.data(), read);
    }
    // A UTF-8 BOM on stdin identifies the stream encoding.
    if (result.starts_with("\xef\xbb\xbf")) result.erase(0, 3);
    return result;
}

int forward(const fs::path& cli, std::span<const std::wstring> args) {
    DWORD status{};
    if (!fw3::app::forward_cli(cli,args,status)) throw de::Error(L"TextView를 실행할 수 없습니다.");
    return static_cast<int>(status);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 1 || std::wstring_view(argv[1]) == L"--help" || std::wstring_view(argv[1]) == L"-h") {
            de::write_output(STD_OUTPUT_HANDLE, help);
            return 0;
        }
        const std::wstring_view command(argv[1]);
        if (command == L"find") {
            const auto cli = de::find_textview();
            if (cli.empty()) throw de::Error(de::installTextView);
            return forward(cli, std::vector<std::wstring>(argv+1,argv+argc));
        }
        int index = 2;
        if (argc > index && std::wstring_view(argv[index]) == L"--") ++index;
        const bool hasFile = argc == index + 1 && *argv[index];
        if ((command == L"formats" && argc != 2) ||
            (command == L"open" && argc != 2 && !hasFile) ||
            ((command == L"cat" || command == L"render" || command == L"info" || command == L"write") && !hasFile) ||
            (command != L"formats" && command != L"open" && command != L"cat" && command != L"render" &&
             command != L"info" && command != L"write")) {
            de::write_output(STD_ERROR_HANDLE, "fw3docedit: Invalid arguments. Run fw3docedit --help.\n");
            return 2;
        }

        const auto cli = de::find_textview();
        if (cli.empty()) throw de::Error(de::installTextView);
        if (command == L"formats") {
            const std::wstring args[]{L"formats"};
            return forward(cli, args);
        }
        auto file = hasFile ? fs::absolute(argv[index]) : fs::path{};
        if (command == L"open") {
            if (!file.empty() && !de::is_read_only_format(file)) de::require_text_path(file);
            auto module = fw3::app::executable();
            if (module.empty()) throw de::Error(L"편집기 실행 파일을 찾을 수 없습니다.");
            de::launch_editor(module.replace_filename(L"FW3DocumentEdit.exe"), file);
        } else if (command == L"write") {
            de::require_text_path(file);
            const bool exists = fs::exists(file);
            auto original = exists ? de::load(cli, file) : de::Document{};
            if (!original.exact)
                throw de::Error(L"원본 바이트를 그대로 저장할 수 없는 인코딩입니다. 새 파일 이름을 사용하세요.");
            if (exists) file = original.path;
            auto text = read_input();
            if (!exists || original.text != text)
                (void)de::save(file, text, original.encoding, exists, exists ? &original.stamp : nullptr);
            de::write_output(STD_OUTPUT_HANDLE, de::to_utf8(file.native() + L"\n"));
        } else {
            const std::wstring args[]{std::wstring(command), L"--", file.native()};
            return forward(cli, args);
        }
        return 0;
    } catch (const de::Error& error) {
        try {
            de::write_output(STD_ERROR_HANDLE, de::to_utf8(L"fw3docedit: " + error.message + L"\n"));
        } catch (...) {}
    } catch (const std::exception&) {
        try {
            de::write_output(STD_ERROR_HANDLE, "fw3docedit: Could not complete the operation.\n");
        } catch (...) {}
    }
    return 1;
}
