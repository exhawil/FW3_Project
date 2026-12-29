#pragma once

#include "connect_request.hpp"
#include "filter_policy.hpp"
#include "schannel_stream.hpp"
#include <functional>

namespace fw3::guard {

class InspectionCertificate {
public:
    explicit InspectionCertificate(std::string_view thumbprint);
    ~InspectionCertificate();
    InspectionCertificate(const InspectionCertificate&) = delete;
    InspectionCertificate& operator=(const InspectionCertificate&) = delete;
    [[nodiscard]] PCCERT_CONTEXT get() const { return certificate_; }

private:
    HCERTSTORE store_ = nullptr;
    PCCERT_CONTEXT certificate_ = nullptr;
};

[[nodiscard]] bool certificate_matches_host(PCCERT_CONTEXT certificate, std::string_view host);
[[nodiscard]] bool inspection_certificate_is_trusted(std::string_view thumbprint, std::string_view host);
[[nodiscard]] inline bool is_naver_resource_host(std::string_view host) {
    return host == "naver.com" || host.ends_with(".naver.com") || host == "pstatic.net" || host.ends_with(".pstatic.net");
}
struct NetworkSettings;
bool configure_dpi_relay(std::uint16_t port);
std::vector<std::string> inspection_addresses(std::string_view host);
bool configure_inspection_dns(const NetworkSettings& settings,bool startup=false);
void network_changed() noexcept;
void stop_preparation();

[[nodiscard]] bool inspect_http(SOCKET socket, std::string_view received, const FilterPolicy& policy);
void inspect_https(SOCKET client, const ConnectRequest& connect, std::string_view initialBytes,
                   const FilterPolicy& policy, PCCERT_CONTEXT certificate, const std::function<bool()>& current);

} // namespace fw3::guard
