#include <windows.h>

#include "transfer_records.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <memory>
#include <sstream>

namespace fw3::transfer {
namespace {
constexpr size_t visibleRecords = 500;
// Allows escaped UTF-8 Windows paths and status text while bounding damaged rows.
constexpr size_t maximumRecordBytes = 512 * 1024;
constexpr std::string_view incompleteRowEnd = "\t!";

bool regular_history_file(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    return GetFileType(file) == FILE_TYPE_DISK && GetFileInformationByHandle(file, &info) &&
           info.nNumberOfLinks == 1 &&
           !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

std::string single_line(std::wstring_view value) {
    auto encoded = utf8(value);
    for (char& character : encoded) {
        if (character == '\r' || character == '\n' || character == '\t') character = ' ';
    }
    return encoded;
}

std::optional<TransferRecord> parse_record(std::string_view line) {
    if (line.empty() || line.size() > maximumRecordBytes || line.ends_with(incompleteRowEnd)) return {};
    std::istringstream columns{std::string(line)};
    columns.imbue(std::locale::classic());
    TransferRecord record;
    std::string peer, address, path, status;
    if (!(columns >> record.time >> record.incoming >> record.success >> std::quoted(peer) >> std::quoted(address)
                  >> std::quoted(path) >> std::quoted(status) >> record.bytes >> record.seconds) ||
        !std::isfinite(record.seconds) || record.seconds < 0 || record.seconds >= std::ldexp(1.0, 64)) return {};
    columns >> std::ws;
    if (!columns.eof()) {
        if (!(columns >> std::quoted(record.deviceId))) return {};
        columns >> std::ws;
        if (!columns.eof()) return {};
    }
    try {
        record.peer = wide(peer);
        record.address = wide(address);
        record.path = wide(path);
        record.status = wide(status);
    } catch (const Error&) {
        return {};
    }
    return record;
}
} // namespace

bool append_record(const fs::path& data, const TransferRecord& record) {
    std::error_code error;
    fs::create_directories(data, error);
    if (error) return false;
    auto path = record.path;
    if (!record.incoming && path.is_relative()) {
        const auto absolute = fs::absolute(path, error);
        if (!error) path = absolute.lexically_normal();
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << record.time << '\t' << record.incoming << '\t' << record.success << '\t'
           << std::quoted(single_line(record.peer)) << '\t' << std::quoted(single_line(record.address)) << '\t'
           << std::quoted(single_line(path.native())) << '\t' << std::quoted(single_line(record.status)) << '\t'
           << record.bytes << '\t' << record.seconds << '\t' << std::quoted(record.deviceId) << '\n';
    auto line = output.str();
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
}

std::vector<TransferRecord> read_records(const fs::path& data, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    const auto opened = CreateFileW((data / L"history.tsv").c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (opened == INVALID_HANDLE_VALUE) return {};
    const std::unique_ptr<void, decltype(&CloseHandle)> file(opened, CloseHandle);
    if (!regular_history_file(file.get())) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0) return {};

    std::vector<TransferRecord> recent;
    recent.reserve(visibleRecords);
    std::array<char, 64 * 1024> buffer;
    std::string reversed;
    bool terminated = false, oversized = false;
    auto offset = size.QuadPart;
    const auto save = [&](std::string_view line) {
        if (auto record = parse_record(line)) recent.push_back(std::move(*record));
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
            !ReadFile(file.get(), buffer.data(), length, &read, nullptr) || read != length) return recent;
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
