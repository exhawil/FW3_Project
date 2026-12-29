#include "remote_tls.hpp"

#define SECURITY_WIN32
#include <windows.h>
#include <ncrypt.h>
#include <objbase.h>
#include <security.h>
#include <schannel.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fw3::transfer::remote {
namespace {

void check(LONG status, const char* operation) {
    if (status != SEC_E_OK)
        throw std::runtime_error(std::string(operation) + " (" + std::to_string(status) + ")");
}

struct Certificate {
    NCRYPT_PROV_HANDLE provider{};
    NCRYPT_KEY_HANDLE key{};
    PCCERT_CONTEXT context{};

    ~Certificate() {
        if (context) CertFreeCertificateContext(context);
        if (key && NCryptDeleteKey(key, NCRYPT_SILENT_FLAG) != ERROR_SUCCESS) NCryptFreeObject(key);
        if (provider) NCryptFreeObject(provider);
    }

    void create() {
        GUID instance{};
        check(CoCreateGuid(&instance), "Create TLS key identifier");
        wchar_t keyName[64] = L"FW3 Transfer Remote ";
        constexpr std::size_t prefix = std::wstring_view(L"FW3 Transfer Remote ").size();
        if (!StringFromGUID2(instance, keyName + prefix, static_cast<int>(std::size(keyName) - prefix)))
            throw std::runtime_error("Cannot format TLS key identifier");
        check(NCryptOpenStorageProvider(&provider, MS_KEY_STORAGE_PROVIDER, 0), "Open TLS key provider");
        check(NCryptCreatePersistedKey(provider, &key, NCRYPT_ECDSA_P256_ALGORITHM, keyName, 0, 0),
              "Create temporary TLS key");
        check(NCryptFinalizeKey(key, 0), "Finalize TLS key");
        std::array<BYTE, 128> name{};
        DWORD size = static_cast<DWORD>(name.size());
        if (!CertStrToNameW(X509_ASN_ENCODING, L"CN=FW3 Transfer Remote", CERT_X500_NAME_STR, nullptr,
                            name.data(), &size, nullptr))
            throw std::runtime_error("Cannot encode TLS certificate subject");
        CERT_NAME_BLOB subject{size, name.data()};
        CRYPT_ALGORITHM_IDENTIFIER signature{const_cast<LPSTR>(szOID_ECDSA_SHA256), {}};
        CRYPT_KEY_PROV_INFO keyInfo{};
        keyInfo.pwszContainerName = keyName;
        keyInfo.pwszProvName = const_cast<LPWSTR>(MS_KEY_STORAGE_PROVIDER);
        // Allow ordinary clock skew between peers while keeping the Android validity check.
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER ticks{};
        ticks.LowPart = now.dwLowDateTime;
        ticks.HighPart = now.dwHighDateTime;
        constexpr ULONGLONG ticksPerSecond = 10'000'000;
        ticks.QuadPart -= 600 * ticksPerSecond;
        FILETIME earlier{ticks.LowPart, ticks.HighPart};
        SYSTEMTIME validFrom{};
        if (!FileTimeToSystemTime(&earlier, &validFrom))
            throw std::runtime_error("Cannot set temporary TLS certificate validity");
        context = CertCreateSelfSignCertificate(key, &subject, 0, &keyInfo,
                                                &signature, &validFrom, nullptr, nullptr);
        if (!context) throw std::runtime_error("Cannot create temporary TLS certificate");
    }
};

struct Credentials {
    Certificate certificate;
    CredHandle handle{};

    explicit Credentials(bool server) {
        SecInvalidateHandle(&handle);
        // FW3 authenticates the certificate using its own device key and fresh nonces inside TLS.
        // Use TLS 1.2 to avoid TLS 1.3 post-handshake context changes during duplex I/O.
        SCHANNEL_CRED credential{};
        credential.dwVersion = SCHANNEL_CRED_VERSION;
        credential.grbitEnabledProtocols = server ? SP_PROT_TLS1_2_SERVER : SP_PROT_TLS1_2_CLIENT;
        credential.dwFlags = SCH_USE_STRONG_CRYPTO | SCH_CRED_NO_SYSTEM_MAPPER;
        if (server) {
            certificate.create();
            credential.cCreds = 1;
            credential.paCred = &certificate.context;
        } else {
            credential.dwFlags |= SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS;
        }
        check(AcquireCredentialsHandleW(nullptr, const_cast<LPWSTR>(UNISP_NAME_W),
              server ? SECPKG_CRED_INBOUND : SECPKG_CRED_OUTBOUND, nullptr, &credential,
              nullptr, nullptr, &handle, nullptr), "Acquire TLS credentials");
    }

    ~Credentials() { if (SecIsValidHandle(&handle)) FreeCredentialsHandle(&handle); }
};

std::shared_ptr<Credentials> credentials_for(bool server) {
    if (!server) return std::make_shared<Credentials>(false);
    // Retain the server key across pairing attempts. Active sessions keep their own reference during renewal.
    static std::mutex mutex;
    static std::shared_ptr<Credentials> cached;
    static std::chrono::steady_clock::time_point renew;
    std::lock_guard lock(mutex);
    const auto now = std::chrono::steady_clock::now();
    if (!cached || now >= renew) {
        cached = std::make_shared<Credentials>(true);
        renew = now + std::chrono::hours(12);
    }
    return cached;
}

constexpr std::size_t maximumBuffered = 128 * 1024;

} // namespace

struct TlsStream::State {
    Reader receive;
    Writer send;
    std::shared_ptr<Credentials> credentials;
    CtxtHandle context{};
    SecPkgContext_StreamSizes sizes{};
    Binding channelBinding{};
    std::unique_ptr<char[]> encrypted;
    std::unique_ptr<char[]> outgoing;
    std::size_t outputCapacity{};
    std::span<const char> plaintext;
    std::size_t cipherCapacity{}, cipherSize{}, cipherOffset{};
    bool server{};

    State(Reader reader, Writer writer, bool inbound)
        : receive(std::move(reader)), send(std::move(writer)), credentials(credentials_for(inbound)), server(inbound) {
        SecInvalidateHandle(&context);
    }
    ~State() {
        if (SecIsValidHandle(&context)) DeleteSecurityContext(&context);
    }

    void append_ciphertext() {
        const auto remaining = cipherSize - cipherOffset;
        if (remaining >= maximumBuffered) throw std::runtime_error("TLS record exceeds receive limit");
        const auto block = std::min<std::size_t>(remaining ? 32 * 1024 + 512 : 16 * 1024 + 512, maximumBuffered - remaining);
        if (!remaining) cipherOffset = cipherSize = 0;
        if (remaining + block > cipherCapacity) {
            const auto capacity = std::min(maximumBuffered, std::max(remaining + block, cipherCapacity * 2));
            auto next = std::make_unique_for_overwrite<char[]>(capacity);
            if (remaining) std::memcpy(next.get(), encrypted.get() + cipherOffset, remaining);
            encrypted = std::move(next);
            cipherCapacity = capacity;
            cipherOffset = 0;
            cipherSize = remaining;
        } else if (cipherCapacity - cipherSize < block) {
            std::memmove(encrypted.get(), encrypted.get() + cipherOffset, remaining);
            cipherOffset = 0;
            cipherSize = remaining;
        }
        const auto count = receive({encrypted.get() + cipherSize, cipherCapacity - cipherSize});
        if (!count) throw std::runtime_error("Remote connection closed");
        cipherSize += count;
    }

    std::span<char> ciphertext() const noexcept {
        return std::span(encrypted.get(), cipherSize).subspan(cipherOffset);
    }

    static std::size_t extra_bytes(std::span<const SecBuffer> buffers, std::size_t inputSize) {
        for (const auto& buffer : buffers) {
            if (buffer.BufferType == SECBUFFER_EXTRA) {
                if (buffer.cbBuffer > inputSize) throw std::runtime_error("Invalid TLS record");
                return buffer.cbBuffer;
            }
        }
        return 0;
    }

    void handshake() {
        bool firstClientPass = !server;
        while (true) {
            if (cipherOffset == cipherSize && !firstClientPass) append_ciphertext();
            const auto bytes = ciphertext();
            SecBuffer input[]{{static_cast<ULONG>(bytes.size()), SECBUFFER_TOKEN, bytes.data()},
                              {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc in{SECBUFFER_VERSION, 2, input};
            SecBuffer output{0, SECBUFFER_TOKEN, nullptr};
            SecBufferDesc out{SECBUFFER_VERSION, 1, &output};
            ULONG flags{};
            PCtxtHandle previous = SecIsValidHandle(&context) ? &context : nullptr;
            const auto status = server
                ? AcceptSecurityContext(&credentials->handle, previous, &in,
                      ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_CONFIDENTIALITY | ASC_REQ_STREAM,
                      SECURITY_NATIVE_DREP, &context, &out, &flags, nullptr)
                : InitializeSecurityContextW(&credentials->handle, previous, const_cast<LPWSTR>(L"FW3 Transfer Remote"),
                      ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ISC_REQ_MANUAL_CRED_VALIDATION,
                      0, SECURITY_NATIVE_DREP, firstClientPass ? nullptr : &in, 0, &context, &out, &flags, nullptr);
            firstClientPass = false;
            struct FreeToken {
                void* data;
                ~FreeToken() { if (data) FreeContextBuffer(data); }
            } token{output.pvBuffer};
            if (status == SEC_E_INCOMPLETE_MESSAGE) {
                append_ciphertext();
                continue;
            }
            if (status != SEC_I_CONTINUE_NEEDED) check(status, "Establish TLS connection");
            if (output.cbBuffer) send({static_cast<const char*>(output.pvBuffer), output.cbBuffer});
            cipherOffset = cipherSize - extra_bytes(input, bytes.size());
            if (status == SEC_E_OK) break;
        }
        check(QueryContextAttributesW(&context, SECPKG_ATTR_STREAM_SIZES, &sizes), "Read TLS record sizes");
        if (!sizes.cbMaximumMessage || sizes.cbMaximumMessage > maximumBuffered)
            throw std::runtime_error("TLS record size unavailable");


        PCCERT_CONTEXT peer{};
        if (!server) check(QueryContextAttributesW(&context, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &peer),
                           "Read remote TLS certificate");
        struct FreeCertificate {
            PCCERT_CONTEXT context;
            ~FreeCertificate() { if (context) CertFreeCertificateContext(context); }
        } remoteCertificate{peer};
        const auto selected = server ? credentials->certificate.context : peer;
        DWORD length = static_cast<DWORD>(channelBinding.size());
        if (!selected || !CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr, selected->pbCertEncoded,
                selected->cbCertEncoded, reinterpret_cast<BYTE*>(channelBinding.data()), &length) ||
            length != channelBinding.size())
            throw std::runtime_error("Cannot bind device authentication to this TLS certificate");
    }

    void read_record() {
        for (;;) {
            if (cipherOffset == cipherSize) append_ciphertext();
            const auto input = ciphertext();
            SecBuffer buffers[4]{{static_cast<ULONG>(input.size()), SECBUFFER_DATA, input.data()},
                                  {0, SECBUFFER_EMPTY, nullptr}, {0, SECBUFFER_EMPTY, nullptr},
                                  {0, SECBUFFER_EMPTY, nullptr}};
            SecBufferDesc record{SECBUFFER_VERSION, 4, buffers};
            const auto status = DecryptMessage(&context, &record, 0, nullptr);
            if (status == SEC_E_INCOMPLETE_MESSAGE) {
                append_ciphertext();
                continue;
            }
            if (status == SEC_I_CONTEXT_EXPIRED) throw TlsPeerClosed{};
            check(status, "Decrypt remote session record");
            const auto remaining = extra_bytes(buffers, input.size());
            if (remaining == input.size()) throw std::runtime_error("TLS record consumed no data");
            cipherOffset = cipherSize - remaining;
            for (const auto& buffer : buffers) {
                if (buffer.BufferType == SECBUFFER_DATA && buffer.cbBuffer) {
                    // Schannel decrypts in place. Keep this view until the caller consumes the record.
                    plaintext = {static_cast<const char*>(buffer.pvBuffer), buffer.cbBuffer};
                    return;
                }
            }
        }
    }
};

TlsStream::TlsStream(Reader read, Writer write, bool server)
    : state_(std::make_unique<State>(std::move(read), std::move(write), server)) {
    state_->handshake();
}
TlsStream::~TlsStream() = default;

const TlsStream::Binding& TlsStream::binding() const { return state_->channelBinding; }

bool TlsStream::buffered() const noexcept {
    return !state_->plaintext.empty() || state_->cipherOffset != state_->cipherSize;
}

std::span<const char> TlsStream::read_view(std::size_t limit) {
    if (!limit) return {};
    auto& state = *state_;
    if (state.plaintext.empty()) state.read_record();
    const auto part = state.plaintext.first(std::min(limit, state.plaintext.size()));
    state.plaintext = state.plaintext.subspan(part.size());
    return part;
}

std::size_t TlsStream::read_some(std::span<char> bytes) {
    const auto part = read_view(bytes.size());
    if (!part.empty()) std::memcpy(bytes.data(), part.data(), part.size());
    return part.size();
}

void TlsStream::read(std::span<char> bytes) {
    while (!bytes.empty()) bytes = bytes.subspan(read_some(bytes));
}

void TlsStream::write(std::span<const char> bytes, std::span<const char> tail, Batch batch) {
    auto& state = *state_;
    const auto capacity = static_cast<std::size_t>(state.sizes.cbMaximumMessage);
    if (bytes.empty() && tail.empty()) return;
    // Batch only records already supplied by this write. Never wait for another input event.
    const auto stride = state.sizes.cbHeader + capacity + state.sizes.cbTrailer;
    // Bound the burst even if a previous foreground write grew the reusable buffer.
    const auto records = std::min<std::size_t>(batch == Batch::background ? 2 : 6,
                                               1 + (bytes.size() + tail.size() - 1) / capacity);
    const auto limit = stride * records;
    if (state.outputCapacity < limit) {
        state.outgoing = std::make_unique_for_overwrite<char[]>(limit);
        state.outputCapacity = limit;
    }
    std::size_t used{};
    while (!bytes.empty() || !tail.empty()) {
        const auto headCount = std::min(bytes.size(), capacity);
        const auto tailCount = std::min(tail.size(), capacity - headCount);
        const auto count = headCount + tailCount;
        const auto start = state.outgoing.get() + used;
        auto* const plaintext = start + state.sizes.cbHeader;
        if (headCount) std::memcpy(plaintext, bytes.data(), headCount);
        if (tailCount) std::memcpy(plaintext + headCount, tail.data(), tailCount);
        SecBuffer buffers[]{{state.sizes.cbHeader, SECBUFFER_STREAM_HEADER, start},
                            {static_cast<ULONG>(count), SECBUFFER_DATA, start + state.sizes.cbHeader},
                            {state.sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, start + state.sizes.cbHeader + count},
                            {0, SECBUFFER_EMPTY, nullptr}};
        SecBufferDesc record{SECBUFFER_VERSION, 4, buffers};
        check(EncryptMessage(&state.context, 0, &record, 0), "Encrypt remote session record");
        used += static_cast<std::size_t>(buffers[0].cbBuffer) + buffers[1].cbBuffer + buffers[2].cbBuffer;
        if (limit - used < stride || count == bytes.size() + tail.size()) {
            state.send({state.outgoing.get(), used});
            used = 0;
        }
        bytes = bytes.subspan(headCount);
        tail = tail.subspan(tailCount);
        if (bytes.empty()) {
            bytes = tail;
            tail = {};
        }
    }
}

} // namespace fw3::transfer::remote
