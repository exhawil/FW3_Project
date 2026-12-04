#include "connect_request.hpp"
#include "host_name.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <array>
#include <charconv>

namespace fw3::guard {
namespace {

constexpr std::size_t maxHeaderBytes = 16 * 1024;

bool token_char(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        std::string_view("!#$%&'*+-.^_`|~").find(static_cast<char>(c)) != std::string_view::npos;
}

bool parse_authority(std::string_view authority, ConnectRequest& request) {
    const auto separator = authority.rfind(':');
    if (separator == authority.npos) return false;
    const auto portText = authority.substr(separator + 1);
    unsigned port = 0;
    const auto [end, error] = std::from_chars(portText.data(), portText.data() + portText.size(), port);
    if (error != std::errc{} || end != portText.data() + portText.size() || port == 0 || port > 65535) return false;

    const auto host = authority.substr(0, separator);
    if (host.starts_with('[') && host.ends_with(']') && host.size() > 2) {
        const std::string address(host.substr(1, host.size() - 2));
        IN6_ADDR binary{};
        if (InetPtonA(AF_INET6, address.c_str(), &binary) != 1) return false;
        std::array<char, INET6_ADDRSTRLEN> canonical{};
        if (!InetNtopA(AF_INET6, &binary, canonical.data(), canonical.size())) return false;
        request.host = canonical.data();
    } else {
        request.host = normalize_host(host);
        if (!valid_hostname(request.host)) return false;
    }
    request.port = static_cast<std::uint16_t>(port);
    return true;
}

std::string_view trim_value(std::string_view value) {
    const auto first = value.find_first_not_of(" \t");
    if (first == value.npos) return {};
    return value.substr(first, value.find_last_not_of(" \t") - first + 1);
}

bool valid_headers(std::string_view headers) {
    bool contentLengthSeen = false;
    while (!headers.empty()) {
        const auto newline = headers.find("\r\n");
        const auto line = headers.substr(0, newline);
        const auto colon = line.find(':');
        if (colon == line.npos || colon == 0 || !std::ranges::all_of(line.substr(0, colon), token_char)) return false;
        const auto name = ascii_lower(line.substr(0, colon));
        const auto value = trim_value(line.substr(colon + 1));
        if (!std::ranges::all_of(value, [](unsigned char c) {
            return c == '\t' || (c >= 32 && c != 127);
        })) return false;
        if (name == "transfer-encoding") return false;
        if (name == "content-length") {
            if (contentLengthSeen || value != "0") return false;
            contentLengthSeen = true;
        }
        if (newline == headers.npos) return true;
        headers.remove_prefix(newline + 2);
    }
    return true;
}

} // namespace

ConnectRequest parse_connect_request(std::string_view bytes) {
    ConnectRequest result;
    const auto end = bytes.substr(0, maxHeaderBytes).find("\r\n\r\n");
    if (end == bytes.npos) {
        if (bytes.size() >= maxHeaderBytes) result.status = ConnectParseStatus::invalid;
        return result;
    }
    result.status = ConnectParseStatus::invalid;
    const auto header = bytes.substr(0, end);
    const auto newline = header.find("\r\n");
    const auto firstLine = header.substr(0, newline);
    const auto firstSpace = firstLine.find(' ');
    if (firstSpace == firstLine.npos || firstSpace == 0) return result;
    const auto method = firstLine.substr(0, firstSpace);
    if (!std::ranges::all_of(method, token_char)) return result;
    if (method != "CONNECT") {
        result.status = ConnectParseStatus::otherMethod;
        return result;
    }
    const auto secondSpace = firstLine.find(' ', firstSpace + 1);
    if (secondSpace == firstLine.npos) return result;
    const auto version = firstLine.substr(secondSpace + 1);
    if (version != "HTTP/1.1" && version != "HTTP/1.0") return result;
    if (newline != header.npos && !valid_headers(header.substr(newline + 2))) return result;
    if (!parse_authority(firstLine.substr(firstSpace + 1, secondSpace - firstSpace - 1), result)) return result;
    result.status = ConnectParseStatus::ready;
    result.headerBytes = end + 4;
    return result;
}

} // namespace fw3::guard
