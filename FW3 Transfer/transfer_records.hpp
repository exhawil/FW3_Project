#pragma once

#include "transfer.hpp"

#include <ctime>

namespace fw3::transfer {

struct TransferRecord {
    std::time_t time{};
    bool incoming{}, success{};
    std::wstring peer, address;
    fs::path path;
    std::wstring status;
    std::uint64_t bytes{};
    double seconds{};
    std::string deviceId;
};

bool append_record(const fs::path& data, const TransferRecord& record);
std::vector<TransferRecord> read_records(const fs::path& data);
std::wstring record_time(const TransferRecord& record);

} // namespace fw3::transfer
