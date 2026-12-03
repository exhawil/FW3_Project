#include "playback.hpp"
#include <shlwapi.h>

namespace fw3::media {
HRESULT local_file_url(const wchar_t* path, std::wstring& url) {
    const DWORD needed = GetFullPathNameW(path, 0, nullptr, nullptr);
    if (!needed) return HRESULT_FROM_WIN32(GetLastError());
    std::wstring absolute(needed, L'\0');
    const DWORD length = GetFullPathNameW(path, needed, absolute.data(), nullptr);
    if (!length || length >= needed) return E_INVALIDARG;
    DWORD capacity = length * 12 + 32;
    url.resize(capacity);
    const HRESULT result = UrlCreateFromPathW(absolute.c_str(), url.data(), &capacity, 0);
    if (SUCCEEDED(result)) url.resize(capacity);
    return result;
}

Platform::~Platform() {
    if (started_) MFShutdown();
}

HRESULT Platform::start() noexcept {
    if (started_) return S_OK;
    const HRESULT result = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    started_ = SUCCEEDED(result);
    return result;
}

}

