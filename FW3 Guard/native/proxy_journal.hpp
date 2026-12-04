#pragma once

#include "windows_proxy.hpp"

#include <filesystem>
#include <optional>

namespace fw3::guard {

struct ProxyJournal {
    WindowsProxy previous;
    WindowsProxy installed;
    bool operator==(const ProxyJournal&) const = default;
};

[[nodiscard]] std::filesystem::path guard_data_path();
[[nodiscard]] std::optional<ProxyJournal> read_proxy_journal(const std::filesystem::path& path);
[[nodiscard]] bool save_proxy_journal(const std::filesystem::path& path, const ProxyJournal& journal);

} // namespace fw3::guard
