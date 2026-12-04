#include <windows.h>

#include "transfer_records.hpp"

#include <deque>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>

namespace fw3::transfer {
namespace {
std::string single_line(std::wstring_view value) {
    auto encoded = utf8(value);
    for (char& character : encoded) {
        if (character == '\r' || character == '\n' || character == '\t') character = ' ';
    }
    return encoded;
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
    const auto line = output.str();
    const auto file = CreateFileW((data / L"history.tsv").c_str(), FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD length{};
    const bool saved = WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &length, nullptr) &&
                       length == line.size();
    CloseHandle(file);
    return saved;
}

std::vector<TransferRecord> read_records(const fs::path& data) {
    std::ifstream input(data / L"history.tsv");
    std::deque<TransferRecord> recent;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream columns(line);
        columns.imbue(std::locale::classic());
        TransferRecord record;
        std::string peer, address, path, status;
        if (!(columns >> record.time >> record.incoming >> record.success >> std::quoted(peer) >> std::quoted(address)
                      >> std::quoted(path) >> std::quoted(status) >> record.bytes >> record.seconds)) continue;
        columns >> std::quoted(record.deviceId);
        try {
            record.peer = wide(peer);
            record.address = wide(address);
            record.path = wide(path);
            record.status = wide(status);
        } catch (const Error&) {
            continue;
        }
        recent.push_back(std::move(record));
        if (recent.size() > 500) recent.pop_front();
    }
    return {std::make_move_iterator(recent.rbegin()), std::make_move_iterator(recent.rend())};
}

std::wstring record_time(const TransferRecord& record) {
    std::tm parts{};
    if (localtime_s(&parts, &record.time) != 0) return {};
    wchar_t text[32]{};
    wcsftime(text, std::size(text), L"%Y-%m-%d %H:%M:%S", &parts);
    return text;
}

} // namespace fw3::transfer
