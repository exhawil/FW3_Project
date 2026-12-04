#pragma once

#include "inventory.hpp"
#include <stop_token>

namespace sysinfo {

enum class SignatureStatus { trusted, unsigned_file, invalid, untrusted, unavailable };

struct FileAudit {
    Text path, signer, sha256;
    Text file_version, product, registered_company;
    ULONGLONG bytes = 0, last_write = 0;
    SignatureStatus status = SignatureStatus::unavailable;
    View signature_type;
    LONG verification_code = 0;
};

struct StartupFileAudit {
    FileAudit file;
    std::vector<Text> registrations;
    Text error;
};

FileAudit audit_file(View path, bool hash, std::stop_token cancellation = {});
std::vector<StartupFileAudit> audit_startup_files(std::span<const Entry> entries,
                                                  std::stop_token cancellation = {});
View signature_status_name(SignatureStatus status);

} // namespace sysinfo
