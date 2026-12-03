#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <cstring>
#include <string>
#include <winrt/base.h>

namespace package_trust {
inline constexpr wchar_t markerKey[]=L"Software\\FW3Compress\\Installer";
inline constexpr wchar_t markerValue[]=L"ManagedCertificate";
inline BYTE thumbprint[]{0xE9,0x06,0xAB,0x98,0x82,0xF3,0x5B,0x9A,0x5D,0x17,
                        0x00,0x90,0x26,0x71,0x8F,0xB0,0xDB,0xD6,0x6F,0x19};

inline void verify(DWORD error) {
    if(error!=ERROR_SUCCESS) throw winrt::hresult_error(HRESULT_FROM_WIN32(error));
}

struct Certificate {
    PCCERT_CONTEXT context=nullptr;
    ~Certificate(){if(context) CertFreeCertificateContext(context);}
};
struct Store {
    HCERTSTORE handle=CertOpenStore(CERT_STORE_PROV_SYSTEM_W,0,0,
        CERT_SYSTEM_STORE_LOCAL_MACHINE|CERT_STORE_OPEN_EXISTING_FLAG,L"TrustedPeople");
    ~Store(){if(handle) CertCloseStore(handle,0);}
};

inline PCCERT_CONTEXT findCertificate(HCERTSTORE store) {
    CRYPT_HASH_BLOB hash{sizeof(thumbprint),thumbprint};
    return CertFindCertificateInStore(store,X509_ASN_ENCODING|PKCS_7_ASN_ENCODING,0,CERT_FIND_SHA1_HASH,&hash,nullptr);
}

inline void trust(const std::wstring& dir) {
    Store store;
    if(!store.handle) verify(GetLastError());
    Certificate existing{findCertificate(store.handle)};
    if(existing.context) return;
    Certificate input;
    const auto file=dir+L"\\FW3-local-dev.cer";
    const void* data=nullptr;
    if(!CryptQueryObject(CERT_QUERY_OBJECT_FILE,file.c_str(),CERT_QUERY_CONTENT_FLAG_CERT,CERT_QUERY_FORMAT_FLAG_ALL,
                         0,nullptr,nullptr,nullptr,nullptr,nullptr,&data)) verify(GetLastError());
    input.context=static_cast<PCCERT_CONTEXT>(data);
    BYTE hash[sizeof(thumbprint)];
    DWORD length=sizeof(hash);
    if(!CertGetCertificateContextProperty(input.context,CERT_SHA1_HASH_PROP_ID,hash,&length) ||
       length!=sizeof(hash) || std::memcmp(hash,thumbprint,sizeof(hash))!=0) verify(ERROR_INVALID_DATA);
    Certificate added;
    if(!CertAddCertificateContextToStore(store.handle,input.context,CERT_STORE_ADD_NEW,&added.context)) verify(GetLastError());
    HKEY key=nullptr;
    auto status=RegCreateKeyExW(HKEY_LOCAL_MACHINE,markerKey,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr);
    if(status==ERROR_SUCCESS) {
        const DWORD managed=1;
        status=RegSetValueExW(key,markerValue,0,REG_DWORD,reinterpret_cast<const BYTE*>(&managed),sizeof(managed));
        RegCloseKey(key);
    }
    if(status!=ERROR_SUCCESS) {
        CertDeleteCertificateFromStore(added.context);
        added.context=nullptr;
        verify(status);
    }
}

inline void untrust() {
    DWORD managed=0,size=sizeof(managed);
    if(RegGetValueW(HKEY_LOCAL_MACHINE,markerKey,markerValue,RRF_RT_REG_DWORD,nullptr,&managed,&size)!=ERROR_SUCCESS || !managed) return;
    Store store;
    if(!store.handle) verify(GetLastError());
    if(const auto cert=findCertificate(store.handle)) {
        if(!CertDeleteCertificateFromStore(cert)) verify(GetLastError());
    }
    const auto result=RegDeleteKeyW(HKEY_LOCAL_MACHINE,markerKey);
    if(result!=ERROR_FILE_NOT_FOUND) verify(result);
}

inline void verifySignature(const std::wstring& package) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct=sizeof(file);
    file.pcwszFilePath=package.c_str();
    WINTRUST_DATA data{};
    data.cbStruct=sizeof(data);
    data.dwUIChoice=WTD_UI_NONE;
    data.dwUnionChoice=WTD_CHOICE_FILE;
    data.pFile=&file;
    data.dwStateAction=WTD_STATEACTION_VERIFY;
    data.dwProvFlags=WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID policy=WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const auto hwnd=reinterpret_cast<HWND>(INVALID_HANDLE_VALUE);
    const auto result=WinVerifyTrust(hwnd,&policy,&data);
    bool pinned=false;
    if(result==ERROR_SUCCESS) {
        const auto provider=WTHelperProvDataFromStateData(data.hWVTStateData);
        const auto signer=provider?WTHelperGetProvSignerFromChain(provider,0,FALSE,0):nullptr;
        if(signer && signer->csCertChain && signer->pasCertChain[0].pCert) {
            BYTE hash[sizeof(thumbprint)]{};
            DWORD length=sizeof(hash);
            pinned=CertGetCertificateContextProperty(signer->pasCertChain[0].pCert,CERT_SHA1_HASH_PROP_ID,hash,&length) &&
                length==sizeof(hash) && std::memcmp(hash,thumbprint,sizeof(hash))==0;
        }
    }
    data.dwStateAction=WTD_STATEACTION_CLOSE;
    WinVerifyTrust(hwnd,&policy,&data);
    if(result!=ERROR_SUCCESS) throw winrt::hresult_error(static_cast<HRESULT>(result));
    if(!pinned) throw winrt::hresult_error(TRUST_E_SUBJECT_NOT_TRUSTED);
}
}
