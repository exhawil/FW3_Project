#include "file_audit.hpp"

#include <array>
#include <map>
#include <bcrypt.h>
#include <wincrypt.h>
#include <mscat.h>
#include <softpub.h>
#include <wintrust.h>
#include <winver.h>

namespace sysinfo {
namespace {

Text hex(std::span<const BYTE> bytes, View digits) {
    Text result;
    result.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

void check_cancelled(std::stop_token cancellation) {
    if (cancellation.stop_requested()) fail(L"File audit cancelled.", ERROR_CANCELLED);
}

void rewind_file(HANDLE file) {
    if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN)) win_fail(L"Seek audit file");
}

Text sha256_file(HANDLE file, ULONGLONG size, std::stop_token cancellation) {
    rewind_file(file);
    struct Hash {
        BCRYPT_HASH_HANDLE handle{};
        ~Hash() { if (handle) BCryptDestroyHash(handle); }
    } hash;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash.handle, nullptr, 0, nullptr, 0, 0) < 0)
        fail(L"Initialize SHA-256");
    std::vector<BYTE> data(256 * 1024);
    ULONGLONG total = 0;
    for (;;) {
        check_cancelled(cancellation);
        DWORD read = 0;
        if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read, nullptr)) win_fail(L"Read audit file");
        if (!read) break;
        total += read;
        if (BCryptHashData(hash.handle, data.data(), read, 0) < 0) fail(L"Calculate SHA-256");
    }
    if (total != size) fail(L"File size changed while calculating SHA-256.", ERROR_REVISION_MISMATCH);
    std::array<BYTE, 32> digest{};
    if (BCryptFinishHash(hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
        fail(L"Finish SHA-256");
    return hex(digest, L"0123456789abcdef");
}

struct Trust {
    LONG code = TRUST_E_NOSIGNATURE;
    Text signer;
};

LONG catalog_error() {
    const auto error = GetLastError();
    return HRESULT_FROM_WIN32(error ? error : ERROR_GEN_FAILURE);
}

Trust verify(WINTRUST_DATA& data) {
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    data.cbStruct = sizeof data;
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    const auto code = WinVerifyTrust(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE), &policy, &data);
    struct TrustState {
        GUID& policy;
        WINTRUST_DATA& data;
        ~TrustState() {
            data.dwStateAction = WTD_STATEACTION_CLOSE;
            WinVerifyTrust(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE), &policy, &data);
        }
    } state{policy, data};
    Trust result{code, {}};
    if (const auto provider = WTHelperProvDataFromStateData(data.hWVTStateData)) {
        if (const auto chain = WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0)) {
            if (const auto cert = WTHelperGetProvCertFromChain(chain, 0); cert && cert->pCert) {
                const auto length = CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, nullptr, 0);
                if (length > 1) {
                    result.signer.resize(length);
                    const auto written = CertGetNameStringW(cert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0,
                                                            nullptr, result.signer.data(), length);
                    result.signer.resize(written > 1 ? written - 1 : 0);
                }
            }
        }
    }
    return result;
}

Trust verify_embedded(const Text& path, HANDLE file) {
    WINTRUST_FILE_INFO info{};
    info.cbStruct = sizeof info;
    info.pcwszFilePath = path.c_str();
    info.hFile = file;
    WINTRUST_DATA data{};
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &info;
    return verify(data);
}

bool no_signature(LONG code) {
    return code == TRUST_E_NOSIGNATURE;
}

Trust verify_catalog(const Text& path, HANDLE file, const wchar_t* algorithm, std::stop_token cancellation) {
    struct Catalog {
        HCATADMIN admin{};
        HCATINFO current{};
        ~Catalog() {
            if (current) CryptCATAdminReleaseCatalogContext(admin, current, 0);
            if (admin) CryptCATAdminReleaseContext(admin, 0);
        }
        bool next(std::span<BYTE> hash) {
            auto previous = current;
            current = CryptCATAdminEnumCatalogFromHash(admin, hash.data(), static_cast<DWORD>(hash.size()), 0,
                                                       previous ? &previous : nullptr);
            return current != nullptr;
        }
    } catalog;
    if (!CryptCATAdminAcquireContext2(&catalog.admin, nullptr, algorithm, nullptr, 0))
        return {catalog_error(), {}};
    std::array<BYTE, 64> storage{};
    DWORD length = static_cast<DWORD>(storage.size());
    rewind_file(file);
    if (!CryptCATAdminCalcHashFromFileHandle2(catalog.admin, file, &length, storage.data(), 0))
        return {catalog_error(), {}};
    if (!length || length > storage.size()) return {E_UNEXPECTED, {}};
    const auto digest = std::span(storage).first(length);
    const auto tag = hex(digest, L"0123456789ABCDEF");
    Trust found;
    while (catalog.next(digest)) {
        check_cancelled(cancellation);
        CATALOG_INFO registration{};
        registration.cbStruct = sizeof registration;
        if (!CryptCATCatalogInfoFromContext(catalog.current, &registration, 0)) {
            found = {catalog_error(), {}};
            continue;
        }
        WINTRUST_CATALOG_INFO info{};
        info.cbStruct = sizeof info;
        info.pcwszCatalogFilePath = registration.wszCatalogFile;
        info.pcwszMemberTag = tag.c_str();
        info.pcwszMemberFilePath = path.c_str();
        info.hMemberFile = file;
        info.pbCalculatedFileHash = digest.data();
        info.cbCalculatedFileHash = length;
        info.hCatAdmin = catalog.admin;
        WINTRUST_DATA data{};
        data.dwUnionChoice = WTD_CHOICE_CATALOG;
        data.pCatalog = &info;
        rewind_file(file);
        auto result = verify(data);
        if (!result.code) return result;
        if (!no_signature(result.code)) found = std::move(result);
    }
    return found;
}

SignatureStatus classify(LONG code) {
    switch (code) {
    case ERROR_SUCCESS: return SignatureStatus::trusted;
    case TRUST_E_NOSIGNATURE: return SignatureStatus::unsigned_file;
    case TRUST_E_BAD_DIGEST: case TRUST_E_CERT_SIGNATURE: return SignatureStatus::invalid;
    case TRUST_E_EXPLICIT_DISTRUST: case TRUST_E_SUBJECT_NOT_TRUSTED:
    case CERT_E_UNTRUSTEDROOT: case CERT_E_EXPIRED: case CERT_E_REVOKED: case CERT_E_CHAINING:
        return SignatureStatus::untrusted;
    default: return SignatureStatus::unavailable;
    }
}

void inspect_version(FileAudit& audit) {
    DWORD ignored = 0;
    const auto size = GetFileVersionInfoSizeW(audit.path.c_str(), &ignored);
    if (!size || size > 1024 * 1024) return;
    std::vector<BYTE> resource(size);
    if (!GetFileVersionInfoW(audit.path.c_str(), 0, size, resource.data())) return;
    VS_FIXEDFILEINFO* fixed{};
    UINT length = 0;
    if (VerQueryValueW(resource.data(), L"\\", reinterpret_cast<void**>(&fixed), &length) &&
        length >= sizeof(*fixed) && fixed->dwSignature == VS_FFI_SIGNATURE) {
        audit.file_version = number(HIWORD(fixed->dwFileVersionMS)) + L"." + number(LOWORD(fixed->dwFileVersionMS)) +
            L"." + number(HIWORD(fixed->dwFileVersionLS)) + L"." + number(LOWORD(fixed->dwFileVersionLS));
    }
    struct Translation { WORD language, codepage; };
    Translation* languages{};
    if (!VerQueryValueW(resource.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&languages), &length)) return;
    const auto field = [&](const Translation& language, const wchar_t* name) {
        wchar_t query[60]{};
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\%s",
                   static_cast<unsigned>(language.language), static_cast<unsigned>(language.codepage), name);
        wchar_t* value{};
        UINT chars = 0;
        return VerQueryValueW(resource.data(), query, reinterpret_cast<void**>(&value), &chars) && chars ?
            Text(value, chars - 1) : Text{};
    };
    for (UINT i = 0; i < length / sizeof(Translation); ++i) {
        if (audit.product.empty()) audit.product = field(languages[i], L"ProductName");
        if (audit.registered_company.empty()) audit.registered_company = field(languages[i], L"CompanyName");
        if (!audit.product.empty() && !audit.registered_company.empty()) break;
    }
}

FileAudit inspect_file(View candidate, bool hash, bool version, std::stop_token cancellation) {
    check_cancelled(cancellation);
    const auto path = fs::path(path_argument(candidate));
    if (local_file_health(path) != Health::present)
        fail(L"Choose an existing file on a local fixed drive with a directly verifiable path.", ERROR_NOT_SUPPORTED);
    const Text absolute = L"\\\\?\\" + path.native();
    const Handle file(CreateFileW(absolute.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file) win_fail(L"Open file for inspection");
    BY_HANDLE_FILE_INFORMATION before{};
    if (!GetFileInformationByHandle(file.get(), &before)) win_fail(L"Read file information");
    if (before.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"File attributes prevent direct inspection.", ERROR_NOT_SUPPORTED);
    Text resolved(absolute.size() + 1, L'\0');
    const auto length = GetFinalPathNameByHandleW(file.get(), resolved.data(), static_cast<DWORD>(resolved.size()), 0);
    if (!length || length >= resolved.size() || !equal(absolute, View(resolved.data(), length)))
        fail(L"File was opened through a redirected or aliased path.", ERROR_NOT_SUPPORTED);

    FileAudit audit;
    audit.path = path.native();
    audit.bytes = (static_cast<ULONGLONG>(before.nFileSizeHigh) << 32) | before.nFileSizeLow;
    audit.last_write = filetime_value(before.ftLastWriteTime);
    auto trust = verify_embedded(audit.path, file.get());
    if (!no_signature(trust.code)) audit.signature_type = L"embedded";
    else {
        for (const auto algorithm : {BCRYPT_SHA256_ALGORITHM, BCRYPT_SHA1_ALGORITHM}) {
            check_cancelled(cancellation);
            auto catalog = verify_catalog(audit.path, file.get(), algorithm, cancellation);
            if (!no_signature(catalog.code)) {
                trust = std::move(catalog);
                audit.signature_type = L"catalog";
                if (!trust.code) break;
            }
        }
    }
    audit.status = classify(trust.code);
    audit.signer = std::move(trust.signer);
    audit.verification_code = trust.code;
    if (version) inspect_version(audit);
    if (hash) audit.sha256 = sha256_file(file.get(), audit.bytes, cancellation);
    BY_HANDLE_FILE_INFORMATION after{};
    if (!GetFileInformationByHandle(file.get(), &after)) win_fail(L"Recheck inspected file");
    if (after.nFileSizeHigh != before.nFileSizeHigh || after.nFileSizeLow != before.nFileSizeLow ||
        filetime_value(after.ftLastWriteTime) != audit.last_write)
        fail(L"File changed during signature inspection.", ERROR_REVISION_MISMATCH);
    return audit;
}

} // namespace

FileAudit audit_file(View candidate, bool hash, std::stop_token cancellation) {
    return inspect_file(candidate, hash, true, cancellation);
}

std::vector<StartupFileAudit> audit_startup_files(std::span<const Entry> entries, std::stop_token cancellation) {
    std::map<Text, std::vector<Text>, OrdinalLess> targets;
    for (const auto& entry : entries) {
        if (entry.target.health == Health::present && !entry.target.path.empty())
            targets[entry.target.path].push_back(id_text(entry.id));
    }
    std::vector<StartupFileAudit> result;
    result.reserve(targets.size());
    for (auto& [path, registrations] : targets) {
        check_cancelled(cancellation);
        StartupFileAudit item;
        item.registrations = std::move(registrations);
        try { item.file = inspect_file(path, false, false, cancellation); }
        catch (const Failure& error) {
            if (error.code == ERROR_CANCELLED) throw;
            item.file.path = path;
            item.error = error.message;
        }
        result.push_back(std::move(item));
    }
    return result;
}

View signature_status_name(SignatureStatus status) {
    switch (status) {
    case SignatureStatus::trusted: return L"trusted";
    case SignatureStatus::unsigned_file: return L"unsigned";
    case SignatureStatus::invalid: return L"invalid";
    case SignatureStatus::untrusted: return L"untrusted";
    case SignatureStatus::unavailable: return L"unavailable";
    }
    return {};
}

} // namespace sysinfo
