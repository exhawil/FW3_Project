#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace fw3::guard {

enum class ConnectParseStatus { incomplete, invalid, otherMethod, ready };

struct ConnectRequest {
    ConnectParseStatus status = ConnectParseStatus::incomplete;
    std::string host;
    std::uint16_t port = 0;
    std::size_t headerBytes = 0;
};

[[nodiscard]] ConnectRequest parse_connect_request(std::string_view bytes);

} // namespace fw3::guard
