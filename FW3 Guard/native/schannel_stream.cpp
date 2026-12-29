#include "schannel_stream.hpp"

#include <winternl.h>
#define SCHANNEL_USE_BLACKLISTS
#include <schannel.h>

#include <algorithm>
#include <array>

namespace fw3::guard {
namespace {

constexpr std::size_t maxBufferedCiphertext = 256 * 1024;
constexpr ULONG serverContextFlags =
    ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT | ASC_REQ_CONFIDENTIALITY |
    ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM | ASC_REQ_EXTENDED_ERROR;

SecBufferDesc describe(SecBuffer* buffers, ULONG count) {
    return {SECBUFFER_VERSION, count, buffers};
}

} // namespace

SecureServerStream::SecureServerStream(SOCKET socket) : socket_(socket) {
    SecInvalidateHandle(&credentials_);
    SecInvalidateHandle(&context_);
}

SecureServerStream::~SecureServerStream() {
    if (SecIsValidHandle(&context_)) DeleteSecurityContext(&context_);
    if (SecIsValidHandle(&credentials_)) FreeCredentialsHandle(&credentials_);
}

bool SecureServerStream::read_ciphertext() {
    if (ciphertext_.size() >= maxBufferedCiphertext) return false;
    std::array<char, 16384> buffer{};
    const auto capacity = std::min(buffer.size(), maxBufferedCiphertext - ciphertext_.size());
    const int received = recv(socket_, buffer.data(), static_cast<int>(capacity), 0);
    if (received <= 0) return false;
    ciphertext_.append(buffer.data(), static_cast<std::size_t>(received));
    return true;
}

bool SecureServerStream::send_ciphertext(std::string_view bytes) const {
    while (!bytes.empty()) {
        const int sent = send(socket_, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (sent <= 0) return false;
        bytes.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
}

HandshakeResult SecureServerStream::handshake(PCCERT_CONTEXT certificate, std::string_view initialBytes) {
    if (!certificate || initialBytes.size() > maxBufferedCiphertext) return HandshakeResult::failed;
    ciphertext_.assign(initialBytes);
    if (ciphertext_.empty() && !read_ciphertext()) return HandshakeResult::noHandshake;
    SCH_CREDENTIALS settings{};
    settings.dwVersion = SCH_CREDENTIALS_VERSION;
    settings.cCreds = 1;
    settings.paCred = &certificate;
    TLS_PARAMETERS protocols{};
    protocols.grbitDisabledProtocols = SP_PROT_TLS1_0_SERVER | SP_PROT_TLS1_1_SERVER |
                                       SP_PROT_SSL2_SERVER | SP_PROT_SSL3_SERVER;
    settings.cTlsParameters = 1;
    settings.pTlsParameters = &protocols;
    const auto acquired = AcquireCredentialsHandleW(nullptr, const_cast<wchar_t*>(UNISP_NAME_W), SECPKG_CRED_INBOUND,
                                                    nullptr, &settings, nullptr, nullptr, &credentials_, nullptr);
    if (acquired != SEC_E_OK) return HandshakeResult::failed;
    bool sentFlight = false;
    for (;;) {
        if (ciphertext_.empty() && !read_ciphertext()) return HandshakeResult::failed;
        // Only explicit fatal certificate alerts after our server flight qualify.
        // A disconnect, timeout or malformed ClientHello is not a trust signal.
        if (sentFlight && ciphertext_.size() >= 7 && ciphertext_[0] == 21 && ciphertext_[1] == 3 &&
            ciphertext_[3] == 0 && ciphertext_[4] == 2 && ciphertext_[5] == 2 &&
            (ciphertext_[6] == 42 || ciphertext_[6] == 46 || ciphertext_[6] == 48))
            return HandshakeResult::certificateRejected;
        SecBuffer input[]{{static_cast<ULONG>(ciphertext_.size()), SECBUFFER_TOKEN, ciphertext_.data()},
                          {0, SECBUFFER_EMPTY, nullptr}};
        auto inputMessage = describe(input, 2);
        SecBuffer output{0, SECBUFFER_TOKEN, nullptr};
        auto outputMessage = describe(&output, 1);
        ULONG attributes = 0;
        const auto status = AcceptSecurityContext(&credentials_, SecIsValidHandle(&context_) ? &context_ : nullptr,
                                                  &inputMessage, serverContextFlags, SECURITY_NATIVE_DREP, &context_,
                                                  &outputMessage, &attributes, nullptr);
        if (output.pvBuffer) {
            const bool sent = send_ciphertext({static_cast<const char*>(output.pvBuffer), output.cbBuffer});
            FreeContextBuffer(output.pvBuffer);
            if (!sent) return HandshakeResult::failed;
            if (output.cbBuffer) sentFlight = true;
        }
        if (status == SEC_E_INCOMPLETE_MESSAGE) {
            if (!read_ciphertext()) return HandshakeResult::failed;
            continue;
        }
        if (sentFlight && (status == SEC_E_UNTRUSTED_ROOT || status == SEC_E_CERT_UNKNOWN))
            return HandshakeResult::certificateRejected;
        if (status != SEC_I_CONTINUE_NEEDED && status != SEC_E_OK) return HandshakeResult::failed;
        const auto extra = input[1].BufferType == SECBUFFER_EXTRA ? input[1].cbBuffer : 0;
        if (extra > ciphertext_.size()) return HandshakeResult::failed;
        ciphertext_.erase(0, ciphertext_.size() - extra);
        if (status == SEC_E_OK) {
            return QueryContextAttributesW(&context_, SECPKG_ATTR_STREAM_SIZES, &sizes_) == SEC_E_OK &&
                   sizes_.cbMaximumMessage != 0 ? HandshakeResult::established : HandshakeResult::failed;
        }
    }
}

bool SecureServerStream::read(std::string& plaintext) {
    for (;;) {
        if (ciphertext_.empty() && !read_ciphertext()) return false;
        SecBuffer fragments[]{{static_cast<ULONG>(ciphertext_.size()), SECBUFFER_DATA, ciphertext_.data()},
                              {0, SECBUFFER_EMPTY, nullptr}, {0, SECBUFFER_EMPTY, nullptr},
                              {0, SECBUFFER_EMPTY, nullptr}};
        auto message = describe(fragments, 4);
        const auto status = DecryptMessage(&context_, &message, 0, nullptr);
        if (status == SEC_E_INCOMPLETE_MESSAGE) {
            if (!read_ciphertext()) return false;
            continue;
        }
        if (status != SEC_E_OK) return false;
        std::size_t extra = 0;
        const auto previousSize = plaintext.size();
        for (const auto& fragment : fragments) {
            if (fragment.BufferType == SECBUFFER_DATA && fragment.cbBuffer != 0) {
                plaintext.append(static_cast<const char*>(fragment.pvBuffer), fragment.cbBuffer);
            } else if (fragment.BufferType == SECBUFFER_EXTRA) {
                extra = fragment.cbBuffer;
            }
        }
        if (extra >= ciphertext_.size()) return false;
        ciphertext_.erase(0, ciphertext_.size() - extra);
        if (plaintext.size() != previousSize) return true;
    }
}

bool SecureServerStream::write(std::string_view plaintext) {
    if (sizes_.cbMaximumMessage == 0) return false;
    while (!plaintext.empty()) {
        const auto size = std::min<std::size_t>(plaintext.size(), sizes_.cbMaximumMessage);
        const auto bytes = sizes_.cbHeader + size + sizes_.cbTrailer;
        std::string buffer(bytes, '\0');
        buffer.replace(sizes_.cbHeader, size, plaintext.substr(0, size));
        SecBuffer fragments[]{{sizes_.cbHeader, SECBUFFER_STREAM_HEADER, buffer.data()},
                              {static_cast<ULONG>(size), SECBUFFER_DATA, buffer.data() + sizes_.cbHeader},
                              {sizes_.cbTrailer, SECBUFFER_STREAM_TRAILER, buffer.data() + sizes_.cbHeader + size},
                              {0, SECBUFFER_EMPTY, nullptr}};
        auto message = describe(fragments, 4);
        if (EncryptMessage(&context_, 0, &message, 0) != SEC_E_OK) return false;
        std::array<WSABUF, 3> pieces{};
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            pieces[i] = {fragments[i].cbBuffer, static_cast<char*>(fragments[i].pvBuffer)};
        }
        std::size_t first = 0;
        while (first < pieces.size()) {
            if (!pieces[first].len) {
                ++first;
                continue;
            }
            DWORD sent = 0;
            if (WSASend(socket_, pieces.data() + first, static_cast<DWORD>(pieces.size() - first),
                        &sent, 0, nullptr, nullptr) != 0 || !sent) return false;
            while (first < pieces.size() && sent >= pieces[first].len) sent -= pieces[first++].len;
            if (first < pieces.size()) {
                pieces[first].buf += sent;
                pieces[first].len -= sent;
            }
        }
        plaintext.remove_prefix(size);
    }
    return true;
}

void SecureServerStream::finish() {
    if (!SecIsValidHandle(&context_)) return;
    DWORD shutdown = SCHANNEL_SHUTDOWN;
    SecBuffer input{sizeof(shutdown), SECBUFFER_TOKEN, &shutdown};
    auto inputMessage = describe(&input, 1);
    if (ApplyControlToken(&context_, &inputMessage) != SEC_E_OK) return;
    SecBuffer output{0, SECBUFFER_TOKEN, nullptr};
    auto outputMessage = describe(&output, 1);
    ULONG attributes = 0;
    AcceptSecurityContext(&credentials_, &context_, nullptr, serverContextFlags, SECURITY_NATIVE_DREP, &context_,
                          &outputMessage, &attributes, nullptr);
    if (output.pvBuffer) {
        send_ciphertext({static_cast<const char*>(output.pvBuffer), output.cbBuffer});
        FreeContextBuffer(output.pvBuffer);
    }
}

} // namespace fw3::guard
