#include <windows.h>

#include "transfer_records.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <memory>
#include <type_traits>

namespace fw3::transfer {
namespace {
constexpr size_t visibleRecords = 500;
// Allows escaped UTF-8 Windows paths and status text while bounding damaged rows.
constexpr size_t maximumRecordBytes = 512 * 1024;
constexpr std::string_view incompleteRowEnd = "\t!";

bool valid_seconds(double seconds) {
    return std::isfinite(seconds) && seconds >= 0 && seconds < std::ldexp(1.0, 64);
}

bool regular_history_file(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    return GetFileType(file) == FILE_TYPE_DISK && GetFileInformationByHandle(file, &info) &&
           info.nNumberOfLinks == 1 &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

void append_quoted(std::string& line, std::string_view text) {
    line += '"';
    for (char character : text) {
        if (character == '"' || character == '\\') line += '\\';
        line += character == '\r' || character == '\n' || character == '\t' ? ' ' : character;
    }
    line += '"';
}

template<typename Number>
void append_number(std::string& line, Number value) {
    char buffer[32];
    const auto result = [&] {
        if constexpr (std::is_floating_point_v<Number>)
            return std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 6);
        else
            return std::to_chars(buffer, buffer + sizeof(buffer), value);
    }();
    line.append(buffer, result.ptr);
}

std::string record_line(const TransferRecord& record, const fs::path& path) {
    std::string line;
    line.reserve(256);
    append_number(line, record.time);
    line += record.incoming ? "\t1" : "\t0";
    line += record.success ? "\t1\t" : "\t0\t";
    for (const std::wstring_view column : {std::wstring_view(record.peer), std::wstring_view(record.address),
                                          std::wstring_view(path.native()), std::wstring_view(record.status)}) {
        append_quoted(line, utf8(column));
        line += '\t';
    }
    append_number(line, record.bytes);
    line += '\t';
    append_number(line, record.seconds);
    line += '\t';
    append_quoted(line, record.deviceId);
    line += '\n';
    return line;
}

std::string_view next_column(std::string_view& line) {
    const auto separator = line.find('\t');
    const auto column = line.substr(0, separator);
    if (separator == std::string_view::npos) line = {};
    else line.remove_prefix(separator + 1);
    return column;
}

template<typename Number>
bool read_number(std::string_view& line, Number& value) {
    const auto column = next_column(line);
    if (column.empty()) return false;
    const auto end = column.data() + column.size();
    const auto result = std::from_chars(column.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

std::optional<std::string_view> read_text(std::string_view& line, std::string& scratch) {
    const auto column = next_column(line);
    if (column.size() < 2 || column.front() != '"' || column.back() != '"') return {};
    const auto text = column.substr(1, column.size() - 2);
    if (text.find_first_of("\\\"") == std::string_view::npos) return text;
    scratch.clear();
    scratch.reserve(text.size());
    for (size_t index = 0; index < text.size(); ++index) {
        if (text[index] == '"') return {};
        if (text[index] == '\\' && ++index == text.size()) return {};
        scratch += text[index];
    }
    return scratch;
}

std::optional<TransferRecord> parse_record(std::string_view line, std::string& scratch) {
    if (line.ends_with('\r')) line.remove_suffix(1);
    if (line.size() > maximumRecordBytes || line.ends_with(incompleteRowEnd)) return {};
    TransferRecord record;
    if (!read_number(line, record.time)) return {};
    const auto incoming = next_column(line);
    const auto success = next_column(line);
    if ((incoming != "0" && incoming != "1") || (success != "0" && success != "1")) return {};
    record.incoming = incoming == "1";
    record.success = success == "1";
    const auto read_wide = [&](auto& destination) {
        const auto value = read_text(line, scratch);
        if (!value) return false;
        auto decoded = wide(*value);
        if (decoded.empty() && !value->empty()) return false;
        destination = std::move(decoded);
        return true;
    };
    if (!read_wide(record.peer) || !read_wide(record.address) ||
        !read_wide(record.path) || !read_wide(record.status)) return {};
    if (!read_number(line, record.bytes) || !read_number(line, record.seconds) || !valid_seconds(record.seconds)) return {};
    if (!line.empty()) {
        const auto deviceId = read_text(line, scratch);
        if (!deviceId || !line.empty()) return {};
        record.deviceId = *deviceId;
    }
    return record;
}
} // namespace

bool append_record(const fs::path& data, const TransferRecord& record) noexcept try {
    if (!valid_seconds(record.seconds) || record.deviceId.find_first_of("\r\n\t") != std::string::npos) return false;
    std::error_code error;
    fs::create_directories(data, error);
    if (error) return false;
    auto path = record.path;
    if (!record.incoming && path.is_relative()) {
        const auto absolute = fs::absolute(path, error);
        if (!error) path = absolute.lexically_normal();
    }
    auto line = record_line(record, path);
    if (line.size() > maximumRecordBytes + 1) return false;
    const auto opened = CreateFileW((data / L"history.tsv").c_str(), GENERIC_READ | FILE_APPEND_DATA,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (opened == INVALID_HANDLE_VALUE) return false;
    const std::unique_ptr<void, decltype(&CloseHandle)> file(opened, CloseHandle);
    if (!regular_history_file(file.get())) return false;

    // Serialize the tail check and append without locking any history bytes readers use.
    OVERLAPPED appendLock{};
    appendLock.Offset = 0xfffffffe;
    appendLock.OffsetHigh = 0x7fffffff;
    if (!LockFileEx(file.get(), LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &appendLock)) return false;
    struct Unlock {
        HANDLE file;
        OVERLAPPED& offset;
        ~Unlock() { UnlockFileEx(file, 0, 1, 0, &offset); }
    } unlock{file.get(), appendLock};
    LARGE_INTEGER end{};
    if (!GetFileSizeEx(file.get(), &end)) return false;
    if (end.QuadPart > 0) {
        LARGE_INTEGER last{};
        last.QuadPart = -1;
        char tail{};
        DWORD read{};
        if (!SetFilePointerEx(file.get(), last, nullptr, FILE_END) ||
            !ReadFile(file.get(), &tail, 1, &read, nullptr) || read != 1) return false;
        if (tail != '\n') {
            line.insert(0, 1, '\n');
            line.insert(0, incompleteRowEnd);
        }
    }
    DWORD length{};
    return WriteFile(file.get(), line.data(), static_cast<DWORD>(line.size()), &length, nullptr) &&
           length == line.size();
} catch (...) { return false; }

std::vector<TransferRecord> read_records(const fs::path& data, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    const auto opened = CreateFileW((data / L"history.tsv").c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (opened == INVALID_HANDLE_VALUE) {
        const auto failure = GetLastError();
        if (failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND) return {};
        throw Error{L"전송 기록을 열 수 없습니다. (" + std::to_wstring(failure) + L")"};
    }
    const std::unique_ptr<void, decltype(&CloseHandle)> file(opened, CloseHandle);
    if (!regular_history_file(file.get())) throw Error{L"전송 기록이 일반 파일이 아닙니다."};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size)) throw Error{L"전송 기록의 크기를 읽을 수 없습니다."};
    if (!size.QuadPart) return {};

    std::vector<TransferRecord> recent;
    recent.reserve(visibleRecords);
    std::array<char, 64 * 1024> buffer;
    std::string reversed, scratch;
    bool terminated = false, oversized = false;
    auto offset = size.QuadPart;
    const auto save = [&](std::string_view line) {
        if (auto record = parse_record(line, scratch)) recent.push_back(std::move(*record));
    };
    const auto collect = [&](std::string_view fragment) {
        if (!terminated || oversized) return;
        if (fragment.size() > maximumRecordBytes - reversed.size()) {
            reversed.clear();
            oversized = true;
        } else {
            reversed.append(fragment.rbegin(), fragment.rend());
        }
    };
    while (offset > 0 && recent.size() < visibleRecords && !stop.stop_requested()) {
        const auto length = static_cast<DWORD>(std::min<LONGLONG>(offset, buffer.size()));
        offset -= length;
        LARGE_INTEGER position{};
        position.QuadPart = offset;
        DWORD read{};
        if (!SetFilePointerEx(file.get(), position, nullptr, FILE_BEGIN) ||
            !ReadFile(file.get(), buffer.data(), length, &read, nullptr) || read != length)
            throw Error{L"전송 기록을 끝까지 읽을 수 없습니다."};
        std::string_view chunk(buffer.data(), read);
        while (!chunk.empty() && recent.size() < visibleRecords && !stop.stop_requested()) {
            const auto separator = chunk.rfind('\n');
            if (separator == std::string_view::npos) {
                collect(chunk);
                break;
            }
            if (terminated && !oversized) {
                const auto line = chunk.substr(separator + 1);
                if (reversed.empty()) save(line);
                else {
                    collect(line);
                    if (!oversized) {
                        std::ranges::reverse(reversed);
                        save(reversed);
                    }
                }
            }
            terminated = true;
            oversized = false;
            reversed.clear();
            chunk.remove_suffix(chunk.size() - separator);
        }
    }
    if (offset == 0 && !stop.stop_requested() && !oversized && recent.size() < visibleRecords && !reversed.empty()) {
        std::ranges::reverse(reversed);
        save(reversed);
    }
    return recent;
}

std::wstring record_time(const TransferRecord& record) {
    std::tm parts{};
    if (localtime_s(&parts, &record.time) != 0) return {};
    wchar_t text[32]{};
    wcsftime(text, std::size(text), L"%Y-%m-%d %H:%M:%S", &parts);
    return text;
}

} // namespace fw3::transfer
