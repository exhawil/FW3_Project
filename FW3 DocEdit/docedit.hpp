#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

namespace docedit {

namespace fs = std::filesystem;
using Sink = std::function<void(std::string_view)>;

inline constexpr auto appName = L"FW3 Document Edit";
inline constexpr auto settings = L"FW3 Document Edit";
inline constexpr auto installTextView = L"FW3 Document Edit 설치를 복구해 주세요.";
inline constexpr size_t maxTextBytes = 256 * 1024 * 1024;

class Error : public std::runtime_error {
public:
    explicit Error(std::wstring message);
    std::wstring message;
};

std::wstring from_utf8(std::string_view text);
std::string to_utf8(std::wstring_view text);
void write_output(DWORD stream, std::string_view utf8);
void launch_editor(const fs::path& executable, const fs::path& file);
int run_command(const fs::path& cli, std::span<const std::wstring> args, const Sink& output,
                std::string& diagnostics, std::string_view input = {});
fs::path find_textview();
int run_textview(const fs::path& cli, std::span<const std::wstring> args, const Sink& output,
                 std::string& diagnostics);
std::string textview_output(const fs::path& cli, std::span<const std::wstring> args, size_t limit);
void open_in_textview(const fs::path& cli, const fs::path& file);

struct Encoding {
    UINT codePage = CP_UTF8;
    bool bom = false;
};

struct FileStamp {
    DWORD volume{}, indexHigh{}, indexLow{}, sizeHigh{}, sizeLow{}, timeHigh{}, timeLow{};
    bool operator==(const FileStamp&) const = default;
};

struct Document {
    fs::path path;
    std::string text;
    std::wstring details;
    Encoding encoding;
    FileStamp stamp;
    bool exact = true;
};

bool is_read_only_format(const fs::path& path);
void require_text_path(const fs::path& path);
Document load(const fs::path& cli, const fs::path& path);
FileStamp save(const fs::path& path, std::string_view text, Encoding encoding,
               bool replace, const FileStamp* expected = nullptr);

} // namespace docedit
