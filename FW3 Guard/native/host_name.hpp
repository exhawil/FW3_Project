#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace fw3::guard {

inline std::string ascii_lower(std::string_view value) {
    std::string result(value);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 'a' - 'A');
    }
    return result;
}

inline std::string normalize_host(std::string_view host) {
    if (host.ends_with('.')) host.remove_suffix(1);
    return ascii_lower(host);
}

inline bool domain_matches(std::string_view host, std::string_view domain) {
    return host == domain ||
        (host.size() > domain.size() && host.ends_with(domain) && host[host.size() - domain.size() - 1] == '.');
}

inline constexpr std::string_view domainExceptionPrefix = "*.";

inline bool site_exception_matches(std::string_view host, std::string_view exception) {
    if (!exception.starts_with(domainExceptionPrefix)) return host == exception;
    return domain_matches(host, exception.substr(domainExceptionPrefix.size()));
}

inline bool valid_hostname(std::string_view host) {
    if (host.empty() || host.size() > 253) return false;
    for (;;) {
        const auto dot = host.find('.');
        const auto label = host.substr(0, dot);
        if (label.empty() || label.size() > 63 || label.starts_with('-') || label.ends_with('-') ||
            !std::ranges::all_of(label, [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-';
            })) return false;
        if (dot == host.npos) return true;
        host.remove_prefix(dot + 1);
    }
}

} // namespace fw3::guard
