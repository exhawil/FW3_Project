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
#ifdef FW3_INTERACTION_TEST
static constexpr auto settings = L"FW3 Document Edit Bench";
#else
static constexpr auto settings = L"FW3 Document Edit";
#endif
inline constexpr size_t maxTextBytes = 256 * 1024 * 1024;

class Error : public std::runtime_error {
public:
    explicit Error(std::wstring message);
    std::wstring message;
};

void validate_utf8_text(std::string_view text);
std::wstring from_utf8(std::string_view text);
std::string to_utf8(std::wstring_view text);
void write_output(DWORD stream, std::string_view utf8);
void launch_editor(const fs::path& executable, const fs::path& file);
int run_command(const fs::path& cli, std::span<const std::wstring> args, const Sink& output,
                std::string& diagnostics, std::string_view input = {});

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
Document load(const fs::path& path, unsigned requestedEncoding = 0);
FileStamp save(const fs::path& path, std::string_view text, Encoding encoding,
               bool replace, const FileStamp* expected = nullptr);

} // namespace docedit
