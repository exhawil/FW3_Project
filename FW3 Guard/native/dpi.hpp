#pragma once
#include <string_view>
namespace fw3::guard {
// Only alter TCP write boundaries. The original TLS transcript stays byte-for-byte intact.
inline int hello_boundary(std::string_view data, std::string_view host) {
    if (data.size() < 6 || data[0] != 22 || data[1] != 3 || data[5] != 1 || host.size() < 2) return 0;
    const size_t length = static_cast<unsigned char>(data[3]) * 256u + static_cast<unsigned char>(data[4]);
    auto record = data.substr(5, length);
    const auto pos = record.find(host);
    if (pos == record.npos) return 0;
    return static_cast<int>(5 + pos + host.size() / 2);
}
}
