#pragma once

#include <string>

namespace fw3::guard {

struct AppInspectionException {
    std::string host;
    std::wstring executable;
    bool operator==(const AppInspectionException&) const = default;
};

struct RequestInspectionException {
    std::string host;
    std::string target;
    bool secure = true;
    bool operator==(const RequestInspectionException&) const = default;
};

inline std::string inspection_request_url(const RequestInspectionException& rule) {
    return std::string(rule.secure ? "https://" : "http://") + rule.host + rule.target;
}

} // namespace fw3::guard
