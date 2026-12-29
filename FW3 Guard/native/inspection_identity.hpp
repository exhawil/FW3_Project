#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <memory>
#include <windows.h>
#include <wincrypt.h>

namespace fw3::guard {

struct IssuedIdentity {
    std::string thumbprint;
    std::filesystem::path publicCertificate;
};

struct PreparedAuthority {
    std::string thumbprint;
    bool trusted = false;
};

[[nodiscard]] std::optional<IssuedIdentity> issue_inspection_identity(std::string_view hostname);
[[nodiscard]] std::optional<PreparedAuthority> prepare_inspection_authority(std::string_view preferred);
[[nodiscard]] bool remove_inspection_identity(std::string_view thumbprint);
[[nodiscard]] bool remove_owned_inspection_identities();
[[nodiscard]] bool trust_inspection_identity(HWND owner, std::string_view thumbprint);

class InspectionAuthority {
public:
    explicit InspectionAuthority(PCCERT_CONTEXT root);
    ~InspectionAuthority();
    [[nodiscard]] bool ready() const;
    [[nodiscard]] std::shared_ptr<const CERT_CONTEXT> certificate_for(std::string_view hostname, unsigned short port);
    [[nodiscard]] std::string signed_crl();
private:
    struct State;
    std::unique_ptr<State> state_;
};

[[nodiscard]] bool inspection_authority_is_trusted(PCCERT_CONTEXT root);

} // namespace fw3::guard
