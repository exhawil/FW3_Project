#pragma once

#include <winsock2.h>
#include <windows.h>
#include <wincrypt.h>
#include <security.h>

#include <string>
#include <string_view>

namespace fw3::guard {

// The caller owns the connected socket and the server certificate.
class SecureServerStream {
public:
    explicit SecureServerStream(SOCKET socket);
    ~SecureServerStream();
    SecureServerStream(const SecureServerStream&) = delete;
    SecureServerStream& operator=(const SecureServerStream&) = delete;

    bool handshake(PCCERT_CONTEXT certificate, std::string_view initialBytes);
    bool read(std::string& plaintext);
    bool write(std::string_view plaintext);
    void finish();

private:
    bool read_ciphertext();
    bool send_ciphertext(std::string_view bytes) const;

    SOCKET socket_;
    CredHandle credentials_{};
    CtxtHandle context_{};
    SecPkgContext_StreamSizes sizes_{};
    std::string ciphertext_;
};

} // namespace fw3::guard
