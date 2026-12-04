#pragma once

#include <string>
#include <string_view>

namespace fw3::guard {

struct ProtectionSettings {
    std::string allowedHosts;
    std::string inspectHost;
    std::string pathPrefix;
    std::string certificate;
};

enum class ProtectionResult { ok, active, proxyConflict, recoveryFailed, startupFailed, invalidSettings, untrustedCertificate };
enum class ProtectionStatus { inactive, active, recoveryRequired, unavailable };

[[nodiscard]] ProtectionStatus protection_status();
[[nodiscard]] bool protection_certificate_is_trusted(const ProtectionSettings& settings);
[[nodiscard]] ProtectionResult start_protection(const ProtectionSettings& settings);
[[nodiscard]] ProtectionResult stop_protection();
[[nodiscard]] ProtectionResult run_protection_worker(const ProtectionSettings& settings);
[[nodiscard]] ProtectionResult watch_protection(unsigned long workerPid);
void notify_filter_cache();

} // namespace fw3::guard
