#include "inspection_identity.hpp"
#include "host_name.hpp"
#include "proxy_journal.hpp"

#include <windows.h>
#include <ncrypt.h>
#include <wincrypt.h>
#include <cryptuiapi.h>
#include <objbase.h>
#include <bcrypt.h>

#include <array>
#include <fstream>
#include <memory>
#include <map>
#include <mutex>
#include <vector>

namespace fw3::guard {
namespace {

constexpr std::wstring_view keyPrefix = L"FW3 Guard HTTPS ";
constexpr wchar_t friendlyName[] = L"FW3 Guard HTTPS inspection";
using Certificate = std::unique_ptr<const CERT_CONTEXT, decltype(&CertFreeCertificateContext)>;

class Store {
public:
    Store(const wchar_t* name, bool readOnly = false)
        : handle(CertOpenStore(CERT_STORE_PROV_SYSTEM_REGISTRY_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER |
                 (readOnly ? CERT_STORE_READONLY_FLAG : 0), name)) {}
    ~Store() { if (handle) CertCloseStore(handle, 0); }
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    HCERTSTORE handle;
};

class KeyStorage {
public:
    KeyStorage() {
        if (NCryptOpenStorageProvider(&provider, MS_KEY_STORAGE_PROVIDER, 0) != ERROR_SUCCESS) provider = 0;
    }
    ~KeyStorage() {
        if (key && (!discard || NCryptDeleteKey(key, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS)) NCryptFreeObject(key);
        if (provider) NCryptFreeObject(provider);
    }
    KeyStorage(const KeyStorage&) = delete;
    KeyStorage& operator=(const KeyStorage&) = delete;
    NCRYPT_PROV_HANDLE provider{};
    NCRYPT_KEY_HANDLE key{};
    bool discard = false;
};

std::string thumbprint(PCCERT_CONTEXT cert) {
    std::array<BYTE, 20> hash{};
    DWORD size = static_cast<DWORD>(hash.size());
    if (!CertGetCertificateContextProperty(cert, CERT_SHA1_HASH_PROP_ID, hash.data(), &size) ||
        size != hash.size()) return {};
    std::string output;
    constexpr char digits[] = "0123456789ABCDEF";
    for (const auto value : hash) {
        output.push_back(digits[value >> 4]);
        output.push_back(digits[value & 15]);
    }
    return output;
}

std::wstring owned_key_name(PCCERT_CONTEXT cert) {
    DWORD size = 0;
    if (!CertGetCertificateContextProperty(cert, CERT_KEY_PROV_INFO_PROP_ID, nullptr, &size) ||
        size < sizeof(CRYPT_KEY_PROV_INFO) || size > 8192) return {};
    std::vector<std::byte> bytes(size);
    if (!CertGetCertificateContextProperty(cert, CERT_KEY_PROV_INFO_PROP_ID, bytes.data(), &size)) return {};
    const auto* info = reinterpret_cast<const CRYPT_KEY_PROV_INFO*>(bytes.data());
    if (info->dwProvType != 0 || (info->dwKeySpec != 0 && info->dwKeySpec != CERT_NCRYPT_KEY_SPEC) ||
        !info->pwszProvName || std::wstring_view(info->pwszProvName) != MS_KEY_STORAGE_PROVIDER ||
        !info->pwszContainerName || !std::wstring_view(info->pwszContainerName).starts_with(keyPrefix)) return {};
    return info->pwszContainerName;
}

bool encode(LPCSTR kind, const void* data, std::vector<BYTE>& bytes, CERT_EXTENSION& extension) {
    DWORD size = 0;
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, kind, data, 0, nullptr, nullptr, &size)) return false;
    bytes.resize(size);
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, kind, data, 0, nullptr, bytes.data(), &size)) return false;
    extension.Value = {size, bytes.data()};
    return true;
}

bool subject_key_identifier(NCRYPT_KEY_HANDLE key, std::vector<BYTE>& bytes, CERT_EXTENSION& extension) {
    DWORD size = 0;
    if (!CryptExportPublicKeyInfo(key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING, nullptr, &size)) return false;
    std::vector<BYTE> buffer(size);
    const auto info = reinterpret_cast<CERT_PUBLIC_KEY_INFO*>(buffer.data());
    if (!CryptExportPublicKeyInfo(key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING, info, &size)) return false;
    std::array<BYTE, 32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, info->PublicKey.pbData,
                   info->PublicKey.cbData, digest.data(), static_cast<ULONG>(digest.size()))) return false;
    CRYPT_DATA_BLOB id{20, digest.data()};
    return encode(X509_OCTET_STRING, &id, bytes, extension);
}

Certificate make_certificate(KeyStorage& storage, std::wstring& keyName, std::wstring& host) {
    const bool authority = host == L"*";
    const auto label = authority ? std::wstring(L"CN=FW3 Guard HTTPS Root") : L"CN=FW3 Guard " + host;
    DWORD subjectSize = 0;
    if (!CertStrToNameW(X509_ASN_ENCODING, label.c_str(), CERT_X500_NAME_STR, nullptr, nullptr, &subjectSize, nullptr)) {
        return Certificate(nullptr, CertFreeCertificateContext);
    }
    std::vector<BYTE> subjectBuffer(subjectSize);
    if (!CertStrToNameW(X509_ASN_ENCODING, label.c_str(), CERT_X500_NAME_STR, nullptr,
                        subjectBuffer.data(), &subjectSize, nullptr)) return Certificate(nullptr, CertFreeCertificateContext);
    CERT_NAME_BLOB subject{subjectSize, subjectBuffer.data()};
    CERT_ALT_NAME_ENTRY dns{};
    dns.dwAltNameChoice = CERT_ALT_NAME_DNS_NAME;
    dns.pwszDNSName = host.data();
    CERT_ALT_NAME_INFO altNames{1, &dns};
    CERT_BASIC_CONSTRAINTS2_INFO constraints{};
    constraints.fCA = authority;
    constraints.fPathLenConstraint = authority;
    LPSTR ekuOid = const_cast<LPSTR>(szOID_PKIX_KP_SERVER_AUTH);
    CERT_ENHKEY_USAGE usage{1, &ekuOid};
    BYTE keyUsageFlags = authority ? CERT_KEY_CERT_SIGN_KEY_USAGE | CERT_CRL_SIGN_KEY_USAGE
                                   : CERT_DIGITAL_SIGNATURE_KEY_USAGE | CERT_KEY_ENCIPHERMENT_KEY_USAGE;
    CRYPT_BIT_BLOB keyUsage{1, &keyUsageFlags, 0};
    std::array<CERT_EXTENSION, 5> extensions{{
        {const_cast<LPSTR>(szOID_SUBJECT_ALT_NAME2), FALSE, {}},
        {const_cast<LPSTR>(szOID_BASIC_CONSTRAINTS2), TRUE, {}},
        {const_cast<LPSTR>(szOID_ENHANCED_KEY_USAGE), TRUE, {}},
        {const_cast<LPSTR>(szOID_KEY_USAGE), TRUE, {}},
        {const_cast<LPSTR>(szOID_SUBJECT_KEY_IDENTIFIER), FALSE, {}}
    }};
    std::array<std::vector<BYTE>, 5> encoded;
    if (!subject_key_identifier(storage.key, encoded[4], extensions[4])) return Certificate(nullptr, CertFreeCertificateContext);
    if ((!authority && !encode(X509_ALTERNATE_NAME, &altNames, encoded[0], extensions[0])) ||
        !encode(X509_BASIC_CONSTRAINTS2, &constraints, encoded[1], extensions[1]) ||
        !encode(X509_ENHANCED_KEY_USAGE, &usage, encoded[2], extensions[2]) ||
        !encode(X509_KEY_USAGE, &keyUsage, encoded[3], extensions[3])) return Certificate(nullptr, CertFreeCertificateContext);
    CERT_EXTENSIONS extensionList{static_cast<DWORD>(extensions.size() - authority), extensions.data() + authority};
    CRYPT_KEY_PROV_INFO keyInfo{};
    keyInfo.pwszContainerName = keyName.data();
    keyInfo.pwszProvName = const_cast<LPWSTR>(MS_KEY_STORAGE_PROVIDER);
    keyInfo.dwKeySpec = 0;
    CRYPT_ALGORITHM_IDENTIFIER algorithm{};
    algorithm.pszObjId = const_cast<LPSTR>(szOID_RSA_SHA256RSA);
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    ULARGE_INTEGER current{};
    current.LowPart = time.dwLowDateTime;
    current.HighPart = time.dwHighDateTime;
    constexpr ULONGLONG minute = 60ULL * 10000000;
    const ULARGE_INTEGER expiry{.QuadPart = current.QuadPart + 30 * 24 * 60 * minute};
    current.QuadPart -= 5 * minute;
    FILETIME startFile{current.LowPart, current.HighPart};
    FILETIME endFile{expiry.LowPart, expiry.HighPart};
    SYSTEMTIME startTime{}, endTime{};
    if (!FileTimeToSystemTime(&startFile, &startTime) || !FileTimeToSystemTime(&endFile, &endTime)) {
        return Certificate(nullptr, CertFreeCertificateContext);
    }
    return Certificate(CertCreateSelfSignCertificate(storage.key, &subject, 0, &keyInfo, &algorithm,
                                                     &startTime, &endTime, &extensionList), CertFreeCertificateContext);
}

bool remove_owned(PCCERT_CONTEXT cert, std::wstring_view keyName) {
    const auto id = thumbprint(cert);
    if (id.empty()) return false;
    const Store root(L"ROOT");
    if (!root.handle) return false;
    const Certificate trusted(CertFindCertificateInStore(root.handle, X509_ASN_ENCODING, 0, CERT_FIND_EXISTING,
                                                         cert, nullptr), CertFreeCertificateContext);
    if (trusted && !CertDeleteCertificateFromStore(CertDuplicateCertificateContext(trusted.get()))) return false;
    KeyStorage storage;
    if (!storage.provider) return false;
    const auto key = std::wstring(keyName);
    const auto serverKey = key + L" server";
    const auto openedServer = NCryptOpenKey(storage.provider, &storage.key, serverKey.c_str(), 0, NCRYPT_SILENT_FLAG);
    if (openedServer == ERROR_SUCCESS) {
        if (NCryptDeleteKey(storage.key, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS) return false;
        storage.key = 0;
    } else if (openedServer != NTE_BAD_KEYSET && openedServer != NTE_NOT_FOUND) {
        return false;
    }
    const auto opened = NCryptOpenKey(storage.provider, &storage.key, key.c_str(), 0, NCRYPT_SILENT_FLAG);
    if (opened == ERROR_SUCCESS) {
        if (NCryptDeleteKey(storage.key, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS) return false;
        storage.key = 0;
    } else if (opened != NTE_BAD_KEYSET && opened != NTE_NOT_FOUND) {
        return false;
    }
    const auto directory = guard_data_path();
    if (!directory.empty()) {
        std::error_code error;
        std::filesystem::remove(directory / (L"inspection-" + std::wstring(id.begin(), id.end()) + L".cer"), error);
        if (error) return false;
    }
    return CertDeleteCertificateFromStore(CertDuplicateCertificateContext(cert)) != FALSE;
}

bool remove_identities(std::string_view selected) {
    const Store personal(L"MY");
    if (!personal.handle) return false;
    std::vector<Certificate> owned;
    for (PCCERT_CONTEXT cert = nullptr; (cert = CertEnumCertificatesInStore(personal.handle, cert)) != nullptr;) {
        if (!owned_key_name(cert).empty() && (selected.empty() || ascii_lower(thumbprint(cert)) == selected)) {
            owned.emplace_back(CertDuplicateCertificateContext(cert), CertFreeCertificateContext);
        }
    }
    if (!selected.empty() && owned.empty()) return false;
    bool success = true;
    for (const auto& cert : owned) success = remove_owned(cert.get(), owned_key_name(cert.get())) && success;
    return success;
}

} // namespace

std::optional<IssuedIdentity> issue_inspection_identity(std::string_view hostname) {
    const auto domain = normalize_host(hostname);
    if (domain != "*" && (!valid_hostname(domain) || domain.find('.') == domain.npos ||
        std::ranges::all_of(domain, [](char c) { return (c >= '0' && c <= '9') || c == '.'; }))) return std::nullopt;
    const auto directory = guard_data_path();
    if (directory.empty()) return std::nullopt;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return std::nullopt;
    GUID guid{};
    std::array<wchar_t, 40> guidText{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, guidText.data(), static_cast<int>(guidText.size()))) {
        return std::nullopt;
    }
    std::wstring keyName(keyPrefix);
    keyName += guidText.data();
    KeyStorage storage;
    if (!storage.provider || NCryptCreatePersistedKey(storage.provider, &storage.key, NCRYPT_RSA_ALGORITHM,
                                                       keyName.c_str(), 0, 0) != ERROR_SUCCESS) return std::nullopt;
    storage.discard = true;
    DWORD bits = 2048;
    DWORD usage = NCRYPT_ALLOW_SIGNING_FLAG | NCRYPT_ALLOW_DECRYPT_FLAG;
    if (NCryptSetProperty(storage.key, NCRYPT_LENGTH_PROPERTY, reinterpret_cast<PBYTE>(&bits), sizeof(bits), 0) != ERROR_SUCCESS ||
        NCryptSetProperty(storage.key, NCRYPT_KEY_USAGE_PROPERTY, reinterpret_cast<PBYTE>(&usage), sizeof(usage), 0) != ERROR_SUCCESS ||
        NCryptFinalizeKey(storage.key, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS) return std::nullopt;
    std::wstring dnsName(domain.begin(), domain.end());
    const auto certificate = make_certificate(storage, keyName, dnsName);
    if (!certificate) return std::nullopt;
    const CRYPT_DATA_BLOB label{sizeof(friendlyName), reinterpret_cast<BYTE*>(const_cast<wchar_t*>(friendlyName))};
    if (!CertSetCertificateContextProperty(certificate.get(), CERT_FRIENDLY_NAME_PROP_ID, 0, &label)) return std::nullopt;
    const auto id = thumbprint(certificate.get());
    if (id.empty()) return std::nullopt;
    auto path = directory / (L"inspection-" + std::wstring(id.begin(), id.end()) + L".cer");
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(certificate->pbCertEncoded), certificate->cbCertEncoded);
    output.close();
    const Store personal(L"MY");
    if (!output || !personal.handle ||
        !CertAddCertificateContextToStore(personal.handle, certificate.get(), CERT_STORE_ADD_NEW, nullptr)) {
        std::filesystem::remove(path, error);
        return std::nullopt;
    }
    storage.discard = false;
    return IssuedIdentity{id, std::move(path)};
}

bool remove_inspection_identity(std::string_view id) {
    return id.size() == 40 && remove_identities(ascii_lower(id));
}

bool remove_owned_inspection_identities() {
    return remove_identities({});
}

bool trust_inspection_identity(HWND owner, std::string_view id) {
    if (id.size() != 40) return false;
    const auto selected = ascii_lower(id);
    const Store personal(L"MY", true);
    const Store root(L"ROOT");
    if (!personal.handle || !root.handle) return false;
    for (PCCERT_CONTEXT raw = nullptr; (raw = CertEnumCertificatesInStore(personal.handle, raw)) != nullptr;) {
        if (owned_key_name(raw).empty() || ascii_lower(thumbprint(raw)) != selected) continue;
        const Certificate cert(raw, CertFreeCertificateContext);
        const Certificate alreadyTrusted(CertFindCertificateInStore(root.handle, X509_ASN_ENCODING,
            0, CERT_FIND_EXISTING, cert.get(), nullptr), CertFreeCertificateContext);
        if (alreadyTrusted) return true;
        const Certificate publicCertificate(CertCreateCertificateContext(X509_ASN_ENCODING,
            cert->pbCertEncoded, cert->cbCertEncoded), CertFreeCertificateContext);
        if (!publicCertificate) return false;
        CRYPTUI_WIZ_IMPORT_SRC_INFO source{};
        source.dwSize = sizeof(source);
        source.dwSubjectChoice = CRYPTUI_WIZ_IMPORT_SUBJECT_CERT_CONTEXT;
        source.pCertContext = publicCertificate.get();
        return CryptUIWizImport(CRYPTUI_WIZ_IMPORT_NO_CHANGE_DEST_STORE | CRYPTUI_WIZ_IMPORT_ALLOW_CERT |
                                CRYPTUI_WIZ_IMPORT_TO_CURRENTUSER, owner,
                                L"FW3 Guard HTTPS 검사 인증서", &source, root.handle) != FALSE;
    }
    return false;
}

namespace {
bool is_owned_authority(PCCERT_CONTEXT root) {
    if (!root || owned_key_name(root).empty() || CertVerifyTimeValidity(nullptr, root->pCertInfo)) return false;
    const auto ext = CertFindExtension(szOID_BASIC_CONSTRAINTS2, root->pCertInfo->cExtension, root->pCertInfo->rgExtension);
    CERT_BASIC_CONSTRAINTS2_INFO decoded{};
    DWORD size = sizeof(decoded);
    return ext && CryptDecodeObjectEx(X509_ASN_ENCODING, X509_BASIC_CONSTRAINTS2, ext->Value.pbData,
        ext->Value.cbData, 0, nullptr, &decoded, &size) && decoded.fCA && decoded.fPathLenConstraint &&
        decoded.dwPathLenConstraint == 0;
}
} // namespace

bool inspection_authority_is_trusted(PCCERT_CONTEXT root) {
    if (!is_owned_authority(root)) return false;
    const Store trusted(L"ROOT", true);
    const Certificate match(trusted.handle ? CertFindCertificateInStore(trusted.handle, X509_ASN_ENCODING,
        0, CERT_FIND_EXISTING, root, nullptr) : nullptr, CertFreeCertificateContext);
    return match != nullptr;
}

std::optional<PreparedAuthority> prepare_inspection_authority(std::string_view preferred) {
    // Serialize the selection and first issuance when setup is opened twice.
    const std::unique_ptr<void, decltype(&CloseHandle)> mutex(
        CreateMutexW(nullptr, FALSE, L"Local\\FW3GuardInspectionAuthority"), CloseHandle);
    if (!mutex) return std::nullopt;
    const auto acquired = WaitForSingleObject(mutex.get(), 10000);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) return std::nullopt;
    const std::unique_ptr<void, decltype(&ReleaseMutex)> ownership(mutex.get(), ReleaseMutex);
    const Store personal(L"MY", true);
    const Store trusted(L"ROOT", true);
    KeyStorage storage;
    if (!personal.handle || !trusted.handle || !storage.provider) return std::nullopt;
    const auto preferredId = ascii_lower(preferred);
    std::optional<PreparedAuthority> best;
    int bestPriority = 0;
    FILETIME bestExpiry{};
    for (PCCERT_CONTEXT cert = nullptr; (cert = CertEnumCertificatesInStore(personal.handle, cert)) != nullptr;) {
        if (!is_owned_authority(cert)) continue;
        const auto keyName = owned_key_name(cert);
        NCRYPT_KEY_HANDLE key = 0;
        if (NCryptOpenKey(storage.provider, &key, keyName.c_str(), 0, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS) continue;
        NCryptFreeObject(key);
        const Certificate match(CertFindCertificateInStore(trusted.handle, X509_ASN_ENCODING,
            0, CERT_FIND_EXISTING, cert, nullptr), CertFreeCertificateContext);
        const auto id = thumbprint(cert);
        if (id.empty()) continue;
        const auto expiry = cert->pCertInfo->NotAfter;
        const int priority = 1 + (match ? 2 : 0) + (ascii_lower(id) == preferredId ? 1 : 0);
        if (priority > bestPriority || (priority == bestPriority && CompareFileTime(&expiry, &bestExpiry) > 0)) {
            best = PreparedAuthority{id, match != nullptr};
            bestPriority = priority;
            bestExpiry = expiry;
        }
    }
    if (best) return best;
    if (const auto issued = issue_inspection_identity("*")) return PreparedAuthority{issued->thumbprint, false};
    return std::nullopt;
}

struct InspectionAuthority::State {
    Certificate root{nullptr, CertFreeCertificateContext};
    KeyStorage signer;
    KeyStorage server;
    std::wstring serverKeyName;
    std::vector<BYTE> publicKey;
    std::array<BYTE, 20> issuerKeyId{};
    CERT_EXTENSION issuerExtension{const_cast<LPSTR>(szOID_AUTHORITY_KEY_IDENTIFIER2), FALSE, {}};
    std::vector<BYTE> issuerBytes;
    CERT_EXTENSION subjectExtension{const_cast<LPSTR>(szOID_SUBJECT_KEY_IDENTIFIER), FALSE, {}};
    std::vector<BYTE> subjectBytes;
    std::mutex access;
    std::string crl;
    ULONGLONG refreshCrl = 0;
    std::map<std::string, std::shared_ptr<const CERT_CONTEXT>, std::less<>> certificates;
};

InspectionAuthority::InspectionAuthority(PCCERT_CONTEXT root) : state_(std::make_unique<State>()) {
    if (!is_owned_authority(root) || !state_->signer.provider || !state_->server.provider) return;
    const auto name = owned_key_name(root);
    if (NCryptOpenKey(state_->signer.provider, &state_->signer.key, name.c_str(), 0, NCRYPT_SILENT_FLAG)) return;
    state_->serverKeyName = name + L" server";
    const auto opened = NCryptOpenKey(state_->server.provider, &state_->server.key,
                                    state_->serverKeyName.c_str(), 0, NCRYPT_SILENT_FLAG);
    if (opened != ERROR_SUCCESS) {
        if (opened != NTE_BAD_KEYSET && opened != NTE_NOT_FOUND) return;
        if (NCryptCreatePersistedKey(state_->server.provider, &state_->server.key, NCRYPT_RSA_ALGORITHM,
                                    state_->serverKeyName.c_str(), 0, 0)) return;
        state_->server.discard = true;
        DWORD bits = 2048;
        DWORD usage = NCRYPT_ALLOW_SIGNING_FLAG | NCRYPT_ALLOW_DECRYPT_FLAG;
        if (NCryptSetProperty(state_->server.key, NCRYPT_LENGTH_PROPERTY, reinterpret_cast<PBYTE>(&bits), sizeof(bits), 0) ||
            NCryptSetProperty(state_->server.key, NCRYPT_KEY_USAGE_PROPERTY, reinterpret_cast<PBYTE>(&usage), sizeof(usage), 0) ||
            NCryptFinalizeKey(state_->server.key, NCRYPT_SILENT_FLAG)) return;
        state_->server.discard = false;
    }
    DWORD length = 0;
    if (!CryptExportPublicKeyInfo(state_->server.key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING, nullptr, &length)) return;
    state_->publicKey.resize(length);
    if (!CryptExportPublicKeyInfo(state_->server.key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING,
                                 reinterpret_cast<CERT_PUBLIC_KEY_INFO*>(state_->publicKey.data()), &length)) return;
    if (!subject_key_identifier(state_->server.key, state_->subjectBytes, state_->subjectExtension)) return;
    DWORD idSize = static_cast<DWORD>(state_->issuerKeyId.size());
    if (!CertGetCertificateContextProperty(root, CERT_KEY_IDENTIFIER_PROP_ID,
                                           state_->issuerKeyId.data(), &idSize)) return;
    CERT_AUTHORITY_KEY_ID2_INFO issuer{};
    issuer.KeyId = {idSize, state_->issuerKeyId.data()};
    CERT_ALT_NAME_ENTRY directory{};
    directory.dwAltNameChoice = CERT_ALT_NAME_DIRECTORY_NAME;
    directory.DirectoryName = root->pCertInfo->Issuer;
    issuer.AuthorityCertIssuer = {1, &directory};
    issuer.AuthorityCertSerialNumber = root->pCertInfo->SerialNumber;
    if (!encode(X509_AUTHORITY_KEY_ID2, &issuer, state_->issuerBytes, state_->issuerExtension)) return;
    state_->root.reset(CertDuplicateCertificateContext(root));
}

InspectionAuthority::~InspectionAuthority() = default;

bool InspectionAuthority::ready() const { return state_->root != nullptr; }

// The local CA issues short-lived leaves and retires the whole key pair
// together. No individual serials are revoked during that lifetime.
std::string InspectionAuthority::signed_crl() {
    if (!ready()) return {};
    std::scoped_lock lock(state_->access);
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const ULARGE_INTEGER t{.LowPart = now.dwLowDateTime, .HighPart = now.dwHighDateTime};
    if (t.QuadPart < state_->refreshCrl) return state_->crl;
    constexpr ULONGLONG minute = 600000000;
    const ULARGE_INTEGER start{.QuadPart = t.QuadPart - minute};
    const ULARGE_INTEGER end{.QuadPart = t.QuadPart + 60 * minute};
    CRL_INFO info{};
    info.dwVersion = CRL_V2;
    info.Issuer = state_->root->pCertInfo->Subject;
    info.SignatureAlgorithm.pszObjId = const_cast<LPSTR>(szOID_RSA_SHA256RSA);
    info.cExtension = 1;
    info.rgExtension = &state_->issuerExtension;
    info.ThisUpdate = {start.LowPart, start.HighPart};
    info.NextUpdate = {end.LowPart, end.HighPart};
    DWORD size = 0;
    auto sign = [&](BYTE* output) {
        return CryptSignAndEncodeCertificate(state_->signer.key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING,
            X509_CERT_CRL_TO_BE_SIGNED, &info, &info.SignatureAlgorithm, nullptr, output, &size);
    };
    if (!sign(nullptr)) return {};
    std::string result(size, '\0');
    if (!sign(reinterpret_cast<BYTE*>(result.data()))) return {};
    result.resize(size);
    state_->crl = result;
    state_->refreshCrl = end.QuadPart - 5 * minute;
    return result;
}

std::shared_ptr<const CERT_CONTEXT> InspectionAuthority::certificate_for(std::string_view hostname, unsigned short port) {
    if (!ready() || !valid_hostname(hostname)) return {};
    std::scoped_lock lock(state_->access);
    if (auto found = state_->certificates.find(hostname); found != state_->certificates.end()) {
        if (!CertVerifyTimeValidity(nullptr, found->second->pCertInfo)) return found->second;
        state_->certificates.erase(found);
    }
    std::wstring dns(hostname.begin(), hostname.end());
    CERT_ALT_NAME_ENTRY entry{};
    entry.dwAltNameChoice = CERT_ALT_NAME_DNS_NAME;
    entry.pwszDNSName = dns.data();
    CERT_ALT_NAME_INFO san{1, &entry};
    LPSTR ekuOid = const_cast<LPSTR>(szOID_PKIX_KP_SERVER_AUTH);
    CERT_ENHKEY_USAGE usage{1, &ekuOid};
    auto url = L"http://127.0.0.1:" + std::to_wstring(port) + L"/fw3guard.crl";
    CERT_ALT_NAME_ENTRY location{};
    location.dwAltNameChoice = CERT_ALT_NAME_URL;
    location.pwszURL = url.data();
    CRL_DIST_POINT point{};
    point.DistPointName.dwDistPointNameChoice = CRL_DIST_POINT_FULL_NAME;
    point.DistPointName.FullName = {1, &location};
    CRL_DIST_POINTS_INFO distribution{1, &point};
    std::array<CERT_EXTENSION, 5> extensions{{
        {const_cast<LPSTR>(szOID_CRL_DIST_POINTS), FALSE, {}},
        {const_cast<LPSTR>(szOID_SUBJECT_ALT_NAME2), TRUE, {}},
        {const_cast<LPSTR>(szOID_ENHANCED_KEY_USAGE), FALSE, {}},
        state_->issuerExtension, state_->subjectExtension
    }};
    std::array<std::vector<BYTE>, 3> extensionBytes;
    if (!encode(X509_CRL_DIST_POINTS, &distribution, extensionBytes[0], extensions[0]) ||
        !encode(X509_ALTERNATE_NAME, &san, extensionBytes[1], extensions[1]) ||
        !encode(X509_ENHANCED_KEY_USAGE, &usage, extensionBytes[2], extensions[2])) return {};
    const auto subject = L"CN=" + dns;
    DWORD subjectLength = 0;
    if (!CertStrToNameW(X509_ASN_ENCODING, subject.c_str(), CERT_X500_NAME_STR, nullptr, nullptr, &subjectLength, nullptr)) return {};
    std::vector<BYTE> subjectBytes(subjectLength);
    if (!CertStrToNameW(X509_ASN_ENCODING, subject.c_str(), CERT_X500_NAME_STR, nullptr, subjectBytes.data(),
                        &subjectLength, nullptr)) return {};
    std::array<BYTE, 16> serial{};
    if (BCryptGenRandom(nullptr, serial.data(), static_cast<ULONG>(serial.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG)) return {};
    serial.back() = (serial.back() & 0x3f) | 0x40;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    constexpr ULONGLONG minute = 60ULL * 10000000;
    const ULARGE_INTEGER time{.LowPart = now.dwLowDateTime, .HighPart = now.dwHighDateTime};
    const auto rootExpiry = state_->root->pCertInfo->NotAfter;
    const ULARGE_INTEGER expires{.LowPart = rootExpiry.dwLowDateTime, .HighPart = rootExpiry.dwHighDateTime};
    const ULARGE_INTEGER start{.QuadPart = time.QuadPart - 5 * minute};
    const ULARGE_INTEGER end{.QuadPart = std::min(time.QuadPart + 24 * 60 * minute, expires.QuadPart)};
    if (end.QuadPart <= time.QuadPart) return {};
    CERT_INFO info{};
    info.dwVersion = CERT_V3;
    info.SerialNumber = {static_cast<DWORD>(serial.size()), serial.data()};
    info.SignatureAlgorithm.pszObjId = const_cast<LPSTR>(szOID_RSA_SHA256RSA);
    info.Issuer = state_->root->pCertInfo->Subject;
    info.NotBefore = {start.LowPart, start.HighPart};
    info.NotAfter = {end.LowPart, end.HighPart};
    info.Subject = {subjectLength, subjectBytes.data()};
    info.SubjectPublicKeyInfo = *reinterpret_cast<const CERT_PUBLIC_KEY_INFO*>(state_->publicKey.data());
    info.cExtension = static_cast<DWORD>(extensions.size());
    info.rgExtension = extensions.data();
    DWORD length = 0;
    if (!CryptSignAndEncodeCertificate(state_->signer.key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING,
        X509_CERT_TO_BE_SIGNED, &info, &info.SignatureAlgorithm, nullptr, nullptr, &length)) return {};
    std::vector<BYTE> bytes(length);
    if (!CryptSignAndEncodeCertificate(state_->signer.key, CERT_NCRYPT_KEY_SPEC, X509_ASN_ENCODING,
        X509_CERT_TO_BE_SIGNED, &info, &info.SignatureAlgorithm, nullptr, bytes.data(), &length)) return {};
    const auto memory = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, nullptr);
    if (!memory) return {};
    PCCERT_CONTEXT rawLeaf = nullptr;
    if (!CertAddEncodedCertificateToStore(memory, X509_ASN_ENCODING, state_->root->pbCertEncoded,
            state_->root->cbCertEncoded, CERT_STORE_ADD_NEW, nullptr) ||
        !CertAddEncodedCertificateToStore(memory, X509_ASN_ENCODING, bytes.data(), length, CERT_STORE_ADD_NEW, &rawLeaf)) {
        CertCloseStore(memory, 0);
        return {};
    }
    std::shared_ptr<const CERT_CONTEXT> leaf(rawLeaf, [memory](PCCERT_CONTEXT context) {
        CertFreeCertificateContext(context);
        CertCloseStore(memory, 0);
    });
    CRYPT_KEY_PROV_INFO key{};
    key.pwszContainerName = state_->serverKeyName.data();
    key.pwszProvName = const_cast<wchar_t*>(MS_KEY_STORAGE_PROVIDER);
    key.dwKeySpec = 0;
    if (!leaf || !CertSetCertificateContextProperty(leaf.get(), CERT_KEY_PROV_INFO_PROP_ID, 0, &key)) return {};
    if (state_->certificates.size() >= 128) state_->certificates.erase(state_->certificates.begin());
    state_->certificates.emplace(hostname, leaf);
    return leaf;
}

} // namespace fw3::guard
