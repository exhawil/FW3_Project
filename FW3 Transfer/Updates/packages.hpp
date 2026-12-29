#pragma once
#include <windows.h>
#include <functional>
#include <bcrypt.h>
#include <sddl.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <msi.h>
#include <msiquery.h>
#include <tlhelp32.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <string_view>

namespace fw3::packages {
namespace fs = std::filesystem;
using namespace std::string_literals;
using Bytes = std::vector<BYTE>;
inline constexpr wchar_t serviceName[] = L"FW3Update";
inline constexpr wchar_t server[] = L"192.168.1.153";
inline constexpr char tlsPin[] = "6260b001c8457c76e96695a45ec4d91b06f56786b366e93960e511cff57604a5";
inline constexpr char releasePin[] = "75c69a376fedb82e12945ea5f42bb65fa748b4d27be1d9cf83f6ab1526a62316";
struct App { const char* id; const wchar_t* name; const wchar_t* upgrade; };
inline constexpr App products[]{
#include "apps.inc"
};
using Web = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Cert = std::unique_ptr<const CERT_CONTEXT, decltype(&CertFreeCertificateContext)>;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
inline void require(bool value, const char* why) {
    if (!value) throw std::runtime_error(why);
}
inline std::wstring wide(std::string_view value) { return {value.begin(), value.end()}; }
inline std::string hash(const BYTE* data, size_t size) {
    BYTE digest[32];
    DWORD length = sizeof digest;
    require(CryptHashCertificate2(L"SHA256", 0, nullptr, data, static_cast<DWORD>(size), digest, &length) &&
            length == sizeof digest, "SHA-256 failed");
    std::string result;
    for (auto b : digest) {
        constexpr char hex[] = "0123456789abcdef";
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}
inline void verify_cert(const Cert& cert, const char* expected) {
    require(cert && CertVerifyTimeValidity(nullptr, cert->pCertInfo) == 0 &&
        hash(cert->pbCertEncoded, cert->cbCertEncoded) == expected, "Certificate mismatch or expired");
}

inline void send_body(HINTERNET req,const void* data,DWORD length) {
    for (DWORD pos=0;pos<length;) {
        DWORD written{};
        require(WinHttpWriteData(req,static_cast<const BYTE*>(data)+pos,length-pos,&written) && written,"Upload failed");
        pos+=written;
    }
}
inline std::string key_id(std::string_view key) {
    return hash(reinterpret_cast<const BYTE*>(key.data()),key.size());
}
inline bool busy_session() {
    Handle event(OpenEventW(SYNCHRONIZE,FALSE,L"Global\\FW3.Transfer.Busy"),CloseHandle);
    return event && WaitForSingleObject(event.get(),0)==WAIT_OBJECT_0;
}
// Lock the file from validation to the last write. No contiguous MSI allocation.
struct Image {
    Handle file{nullptr,CloseHandle}, mapping{nullptr,CloseHandle};
    std::unique_ptr<const void,decltype(&UnmapViewOfFile)> view{nullptr,UnmapViewOfFile};
    DWORD size{};
    explicit Image(const fs::path& path) {
        file.reset(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        require(file.get()!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(file.get(),&info) &&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
            !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow<=10000000,"Unsafe MSI");
        size=info.nFileSizeLow;
        mapping.reset(CreateFileMappingW(file.get(),nullptr,PAGE_READONLY,0,0,nullptr));
        require(mapping!=nullptr,"Mapping failed");
        view.reset(MapViewOfFile(mapping.get(),FILE_MAP_READ,0,0,0));
        require(view!=nullptr,"MSI read failed");
    }
    const BYTE* data() const {return static_cast<const BYTE*>(view.get());}
    std::string digest() const {return hash(data(),size);}
};
struct Client {
    Bytes post(const std::string& body,DWORD limit=65536) {
        return get(L"/publish",limit,static_cast<DWORD>(body.size()),[&](HINTERNET req){
            send_body(req,body.data(),static_cast<DWORD>(body.size()));
        });
    }
    Web session{WinHttpOpen(L"FW3Transfer/Update", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0), WinHttpCloseHandle};
    Web connection{WinHttpConnect(session.get(), server, 47650, 0), WinHttpCloseHandle};
    Bytes get(const std::wstring& path, DWORD limit, DWORD bytes=0,const std::function<void(HINTERNET)>& upload={}, bool defer=false) {
        require(connection != nullptr, "WinHTTP initialization failed");
        Web req(WinHttpOpenRequest(connection.get(), upload?L"POST":L"GET", path.c_str(), nullptr, nullptr, nullptr,
                                   WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH), WinHttpCloseHandle);
        // This private endpoint has no public CA. Require the exact embedded certificate.
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA;
        DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;

        require(req && WinHttpSetTimeouts(req.get(), 2000, 3000, upload?30000:5000, upload?120000:5000) &&
            WinHttpSetOption(req.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof disable) &&
            WinHttpSetOption(req.get(), WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof flags) &&
            WinHttpSendRequest(req.get(), nullptr, 0, nullptr, 0, bytes, 0),
            "Update server unavailable or TLS failure");
        PCCERT_CONTEXT raw{};
        DWORD size = sizeof raw;
        require(WinHttpQueryOption(req.get(), WINHTTP_OPTION_SERVER_CERT_CONTEXT, &raw, &size), "No TLS certificate");
        verify_cert(Cert(raw, CertFreeCertificateContext), tlsPin);
        if (upload) upload(req.get());
        require(WinHttpReceiveResponse(req.get(),nullptr),"No response from update server");
        auto number = [&](DWORD field) {
            DWORD result{}, bytes = sizeof result;
            require(WinHttpQueryHeaders(req.get(), field | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &result, &bytes, nullptr),
                    "Invalid HTTP response");
            return result;
        };
        const auto status=number(WINHTTP_QUERY_STATUS_CODE);
        if (upload && status==403) throw std::runtime_error("denied");
        if (upload && status==409) throw std::runtime_error("stale");
        require(status == 200, "Update not found");
        const auto length = number(WINHTTP_QUERY_CONTENT_LENGTH);
        require(length && length <= limit, "Unexpected file length");
        Bytes result(length);
        const auto started = GetTickCount64();
        for (DWORD offset = 0; offset < length;) {
            if (defer && busy_session()) throw std::runtime_error("busy");
            DWORD read{};
            require(GetTickCount64() - started < 30000 &&
                WinHttpReadData(req.get(), result.data()+offset, (std::min)(DWORD(262144),length-offset), &read) && read, "Incomplete download");
            offset += read;
        }
        return result;
    }
};

inline std::string authenticate(const Bytes& blob) {
    CRYPT_VERIFY_MESSAGE_PARA params{};
    params.cbSize = sizeof params;
    params.dwMsgAndCertEncodingType = X509_ASN_ENCODING | PKCS_7_ASN_ENCODING;
    DWORD length = static_cast<DWORD>(blob.size());
    std::string text(length, '\0');
    PCCERT_CONTEXT signer{};
    require(CryptVerifyMessageSignature(&params, 0, blob.data(), static_cast<DWORD>(blob.size()),
        reinterpret_cast<BYTE*>(text.data()), &length, &signer), "Catalog signature invalid");
    verify_cert(Cert(signer, CertFreeCertificateContext), releasePin);
    text.resize(length);
    return text;
}
using Version = std::array<unsigned,3>;
inline Version version(std::string_view s) {
    Version result{};
    for (size_t i=0; i<3; ++i) {
        const auto end = s.data()+s.size();
        const auto [p, ec] = std::from_chars(s.data(),end,result[i]);
        require(ec == std::errc{} && result[i] <= (i==2 ? 65535u : 255u) &&
            (i==2 ? p==end : p!=end && *p=='.'), "Invalid MSI version");
        if (i!=2) s.remove_prefix(p-s.data()+1);
    }
    return result;
}
struct Release { const App* app; std::string number; DWORD bytes; std::string digest; };
inline std::vector<Release> parse(const std::string& text) {
    std::istringstream stream(text);
    std::string tag, id;
    long long issued{}, expires{};
    stream >> tag >> issued >> expires;
    const auto now = std::time(nullptr);
    require(tag=="FW3-1" && issued<=now+300 && expires>now && issued>now-91*86400 && expires-issued<=90*86400,
            "Catalog expired or clock incorrect");
    std::vector<Release> result;
    std::set<std::string> seen;
    while (stream >> id) {
        auto app = std::ranges::find(products,id,&App::id);
        require(app!=std::end(products) && seen.insert(id).second,"Unknown or repeated product");
        Release r{app};
        require((stream >> r.number >> r.bytes >> r.digest) && r.bytes && r.bytes<=10000000 &&
                r.digest.size()==64 && r.digest.find_first_not_of("abcdef0123456789")==std::string::npos,
                "Invalid catalog entry");
        version(r.number);
        result.push_back(r);
    }
    require(result.size()==std::size(products), "Incomplete release");
    return result;
}

struct Database {
    PMSIHANDLE db;
    explicit Database(const fs::path& file) {
        require(MsiOpenDatabaseW(file.c_str(),MSIDBOPEN_READONLY,&db)==ERROR_SUCCESS,"Cannot open MSI");
    }
    std::wstring field(const wchar_t* key) {
        PMSIHANDLE view,row;
        const auto sql=L"SELECT "+std::wstring(L"Value FROM Property WHERE Property='")+key+L"'";
        wchar_t buffer[256]{};
        DWORD n=static_cast<DWORD>(std::size(buffer));
        require(MsiDatabaseOpenViewW(db,sql.c_str(),&view)==ERROR_SUCCESS && MsiViewExecute(view,0)==ERROR_SUCCESS &&
            MsiViewFetch(view,&row)==ERROR_SUCCESS && MsiRecordGetStringW(row,1,buffer,&n)==ERROR_SUCCESS,
            "Missing MSI property");
        return buffer;
    }
    std::set<std::wstring> validate(const Release& r) {
        require(field(L"ProductName")==r.app->name && field(L"Manufacturer")==L"FW3" &&
            field(L"UpgradeCode")==r.app->upgrade && field(L"ProductVersion")==wide(r.number),"MSI product mismatch");
        PMSIHANDLE summary,view;
        wchar_t target[128]{};
        DWORD n=static_cast<DWORD>(std::size(target));
        UINT type{};
        require(MsiGetSummaryInformationW(db,nullptr,0,&summary)==ERROR_SUCCESS &&
            MsiSummaryInfoGetPropertyW(summary,7,&type,nullptr,nullptr,target,&n)==ERROR_SUCCESS &&
            std::wstring_view(target).starts_with(L"x64;"),"Wrong architecture");
        require(MsiDatabaseOpenViewW(db,L"SELECT FileName,FileSize FROM File",&view)==ERROR_SUCCESS &&
                MsiViewExecute(view,0)==ERROR_SUCCESS,"Invalid MSI files");
        std::set<std::wstring> names;
        unsigned long long total{};
        for (;;) {
            PMSIHANDLE row;
            auto rc=MsiViewFetch(view,&row);
            if (rc==ERROR_NO_MORE_ITEMS) break;
            wchar_t name[512]{};
            DWORD length=static_cast<DWORD>(std::size(name));
            require(rc==ERROR_SUCCESS && MsiRecordGetStringW(row,1,name,&length)==ERROR_SUCCESS,"Invalid MSI record");
            const int size=MsiRecordGetInteger(row,2);
            require(size>=0 && (total+=size)<=10000000,"Package payload too large");
            const auto bar=wcschr(name,L'|');
            std::wstring file=bar ? bar+1 : name;
            if (file.size()>4 && !_wcsicmp(file.c_str()+file.size()-4,L".exe") &&
                _wcsicmp(file.c_str(),L"FW3Update.exe") && _wcsicmp(file.c_str(),L"FW3TransferConsent.exe") &&
                _wcsicmp(file.c_str(),L"FW3TransferService.exe"))
                names.insert(file);
        }
        require(!names.empty(),"No app in package");
        return names;
    }
};

inline Bytes read(const fs::path& path, size_t limit) {
    const auto size=fs::file_size(path);
    require(size && size<=limit,"Invalid local size");
    Bytes data(static_cast<size_t>(size));
    require(bool(std::ifstream(path,std::ios::binary).read(reinterpret_cast<char*>(data.data()),size)),"Local read failed");
    return data;
}
inline void save(const fs::path& path, const Bytes& data) {
    auto temp=path;
    temp+=L".tmp";
    fs::remove(temp);
    {
        Handle file(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr),CloseHandle);
        DWORD written{};
        require(file.get()!=INVALID_HANDLE_VALUE && WriteFile(file.get(),data.data(),static_cast<DWORD>(data.size()),&written,nullptr) &&
            written==data.size(),"Staging failed");
    }
    require(MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),"Cannot publish staged file");
}
inline void verify(const Release& r,const Bytes& data) {
    require(data.size()==r.bytes && hash(data.data(),data.size())==r.digest,"Package signature digest mismatch");
}

} // namespace fw3::packages
