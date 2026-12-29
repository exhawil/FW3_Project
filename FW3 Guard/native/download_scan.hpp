#pragma once
#include <string_view>
#include <charconv>
#include <atomic>
#include <semaphore>
#include <windows.h>
#include <amsi.h>
#include "host_name.hpp"

namespace fw3::guard::download {
inline std::atomic_uint64_t scanned{}, detected{}, unavailable{}, skipped{};
inline std::counting_semaphore<2> slots{2};
inline constexpr unsigned limit=2*1024*1024;
inline bool dangerous(AMSI_RESULT verdict) {
    return AmsiResultIsMalware(verdict) ||
        (verdict>=AMSI_RESULT_BLOCKED_BY_ADMIN_START && verdict<=AMSI_RESULT_BLOCKED_BY_ADMIN_END);
}
inline unsigned eligible_size(std::string_view target,std::string_view headers) {
    if (!headers.starts_with("HTTP/1.1 200 ") && !headers.starts_with("HTTP/2 200 ")) return 0;
    const auto path=target.substr(0,target.find('?'));
    const auto extension=path.rfind('.');
    bool binary=false;
    if (extension!=path.npos && path.size()-extension<=6) {
        auto ext=ascii_lower(path.substr(extension));
        for (auto suffix:{".exe",".msi",".dll",".vbs",".cmd",".bat",".ps1",".scr",".hta",".msix",".com"})
            if (ext==suffix) binary=true;
    }
    unsigned length=0;
    while (!headers.empty()) {
        const auto end=headers.find("\r\n");
        if (!end || end==headers.npos) break;
        auto line=headers.substr(0,end);
        headers.remove_prefix(end+2);
        if (line.empty() || (line[0]!='C' && line[0]!='c' && line[0]!='T' && line[0]!='t')) continue;
        auto colon=line.find(':');
        if (colon==line.npos) continue;
        auto field=ascii_lower(line.substr(0,colon));
        auto value=line.substr(colon+1);
        while (value.starts_with(' ') || value.starts_with('\t')) value.remove_prefix(1);
        if (field=="content-encoding" || field=="transfer-encoding" || field=="content-range") return 0;
        if (field=="content-disposition" && ascii_lower(value).starts_with("attachment")) binary=true;
        if (field=="content-type" && ascii_lower(value).starts_with("application/x-msdownload")) binary=true;
        if (field=="content-length") {
            if (length) return 0;
            auto [ptr,err]=std::from_chars(value.data(),value.data()+value.size(),length);
            if (err!=std::errc{} || ptr!=value.data()+value.size() || !length) return 0;
        }
    }
    return binary?length:0;
}
inline bool scan(std::string& bytes) {
    HAMSICONTEXT context{};
    if (FAILED(AmsiInitialize(L"FW3 Guard",&context))) {++unavailable;return false;}
    AMSI_RESULT verdict{};
    const auto hr=AmsiScanBuffer(context,bytes.data(),static_cast<ULONG>(bytes.size()),L"FW3 download",nullptr,&verdict);
    AmsiUninitialize(context);
    if (FAILED(hr)) {++unavailable;return false;}
    ++scanned;
    if (!dangerous(verdict)) return false;
    ++detected;
    return true;
}
}
