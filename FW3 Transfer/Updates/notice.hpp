#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <charconv>
#include <ctime>
#include <string>
#include <string_view>

namespace fw3::updates {
// FW3UP1 <Unix seconds> <catalog SHA-256> followed by a 3072-bit RSA signature.
inline bool accept_notice(std::string_view packet, std::string& last) {
    constexpr size_t size=7+10+1+64;
    if (packet.size()!=size+384 || !packet.starts_with("FW3UP1 ") || packet[17]!=' ') return false;
    const auto id=packet.substr(18,64);
    if (packet.substr(0,size)==last || id.find_first_not_of("0123456789abcdef")!=id.npos) return false;
    long long issued{};
    const auto end=packet.data()+17;
    const auto [ptr,error]=std::from_chars(packet.data()+7,end,issued);
    const auto now=std::time(nullptr);
    if (error!=std::errc{} || ptr!=end || issued<now-300 || issued>now+300) return false;
    // SubjectPublicKeyInfo from the pinned LAN release certificate.
    constexpr char key[]=
        "MIIBojANBgkqhkiG9w0BAQEFAAOCAY8AMIIBigKCAYEAmpiF7f8F9i8YpFRK8bVA"
        "ycEAYc7VBSk9cTlc5R83STV6DQxFOKvr85ue2kDGnz+UhVYGR1h4Kd2NKtF7iDVR"
        "jyVjkVbgZIKxpOpXJnrGXYvNC6tob+fuS+F4K2hF5rj/AUejxQukMKKj2HrMmzUH"
        "7pmv1l5GoYe9GE90mz/V+nro5+stBbKF3pqL8lgijcf/QJh6jA6jLcshGS3907/d"
        "bozKVo/h1tB3CSiN+Gm/ta6n0H1MMaBvv8Nsvm+B1PUWPBDJyIm0Af+RGfi/7ygn"
        "45apVnr0jOe2cNLrhToHUydmd/TL85L0k20aLuXDrHasegyCNkFIk3famQz7/FcB"
        "Xclv4SbbTDZB64hHWHJpfDFg+Dq7Z37P9nmU+ewpnUljik4TVS+nku6xHWxX9PuJ"
        "zT2MNogh/6MjofSa7owJ9OcyiOxDGtnPVEh7YnAFTRMpGR1comobe/uOpGjAv9eh"
        "QtNa4YWbasDCqwWvwPjpd8oJn/qlJHr3JuMk4pWFQ3+5AgMBAAE=";
    BYTE der[512], digest[32];
    DWORD bytes=sizeof der, length=sizeof digest, infoBytes{};
    const auto data=reinterpret_cast<const BYTE*>(packet.data());
    CERT_PUBLIC_KEY_INFO* info{};
    if (!CryptHashCertificate2(L"SHA256",0,nullptr,data,size,digest,&length) ||
        !CryptStringToBinaryA(key,0,CRYPT_STRING_BASE64,der,&bytes,nullptr,nullptr) ||
        !CryptDecodeObjectEx(X509_ASN_ENCODING,X509_PUBLIC_KEY_INFO,der,bytes,
                             CRYPT_DECODE_ALLOC_FLAG,nullptr,&info,&infoBytes)) return false;
    BCRYPT_KEY_HANDLE handle{};
    const auto imported=CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING,info,0,nullptr,&handle);
    LocalFree(info);
    if (!imported) return false;
    BCRYPT_PKCS1_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM};
    const auto status=BCryptVerifySignature(handle,&padding,digest,length,
        const_cast<BYTE*>(data+size),384,BCRYPT_PAD_PKCS1);
    BCryptDestroyKey(handle);
    if (status!=0) return false;
    last=packet.substr(0,size);
    return true;
}
}
