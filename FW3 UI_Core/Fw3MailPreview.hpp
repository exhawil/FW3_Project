#pragma once
#include "Fw3AppLaunch.hpp"
#include "Fw3MailImage.hpp"
#include "Fw3PreviewProcess.hpp"
#include <stop_token>

namespace fw3::mailimage {
namespace detail {
using Handle = std::unique_ptr<void,decltype(&CloseHandle)>;

inline bool pipe(Handle& read,Handle& write,bool childReads,SECURITY_ATTRIBUTES& sa) {
    HANDLE r{},w{};
    if (!CreatePipe(&r,&w,&sa,65536)) return false;
    read.reset(r);
    write.reset(w);
    return SetHandleInformation(childReads ? w : r,HANDLE_FLAG_INHERIT,0) != FALSE;
}

inline bool receive(HANDLE pipe,void* dest,size_t size) {
    auto* p = static_cast<BYTE*>(dest);
    while (size) {
        DWORD n{};
        if (!ReadFile(pipe,p,static_cast<DWORD>(size),&n,nullptr) || !n) return false;
        size -= n;
        p += n;
    }
    return true;
}

inline Bitmap receive_bitmap(HANDLE pipe,unsigned bounds) {
    ImageHeader header{};
    if (!receive(pipe,&header,sizeof(header)) || !preview_wire::valid_header(header,bounds,bounds)) return {};
    auto result = decode_rows(header,[&](BYTE* buffer,size_t count) {
        return receive(pipe,buffer,count);
    });
    DWORD n{};
    BYTE trailing{};
    if (!result.width || ReadFile(pipe,&trailing,1,&n,nullptr) || GetLastError()!=ERROR_BROKEN_PIPE) return {};
    return result;
}
} // namespace detail

struct PreviewResult {
    Bitmap bitmap;
    bool unsupported = false;
};

inline PreviewResult preview(const std::filesystem::path& cli,const std::filesystem::path& path,
                             std::string_view bytes,unsigned bounds,std::stop_token stop = {},DWORD timeout = 10000) {
    const bool fromInput = path.empty();
    if (stop.stop_requested() || !bounds || bounds > maxImageSide ||
        (fromInput && (bytes.empty() || bytes.size() > preview_wire::maxInputBytes))) return {};
    const auto side = std::to_wstring(bounds);
    const std::wstring args[]{L"preview",fromInput ? L"--stdin" : path.native(),side,side,
                              L"--bytes",std::to_wstring(bytes.size())};
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    detail::Handle reader(nullptr,CloseHandle),writer(nullptr,CloseHandle),
                   input(nullptr,CloseHandle),send(nullptr,CloseHandle);
    if (!detail::pipe(reader,writer,false,sa) || (fromInput && !detail::pipe(input,send,true,sa))) return {};
    const auto null = CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                  &sa,OPEN_EXISTING,0,nullptr);
    if (null == INVALID_HANDLE_VALUE) return {};
    detail::Handle sink(null,CloseHandle);
    HANDLE child{};
    if (!app::launch_cli(cli,{args,fromInput ? 6u : 4u},fromInput ? input.get() : null,writer.get(),null,child)) return {};
    detail::Handle process(child,CloseHandle);
    writer.reset();
    input.reset();
    fw3::preview::Deadline deadline(child,timeout);
    if (!deadline.timer) return {};
    std::stop_callback cancel(stop,[child] { TerminateProcess(child,ERROR_CANCELLED); });
    // The --bytes protocol consumes the complete input before producing pixels.
    while (send && !bytes.empty()) {
        DWORD n{};
        if (!WriteFile(send.get(),bytes.data(),static_cast<DWORD>(std::min<size_t>(bytes.size(),65536)),&n,nullptr) || !n)
            break;
        bytes.remove_prefix(n);
    }
    send.reset();
    auto bitmap = detail::receive_bitmap(reader.get(),bounds);
    reader.reset();
    DWORD code{};
    if (WaitForSingleObject(child,timeout) != WAIT_OBJECT_0 || !GetExitCodeProcess(child,&code) || stop.stop_requested())
        return {};
    if (code || !bytes.empty()) return {{},fromInput && code == 2};
    return {std::move(bitmap),false};
}
} // namespace fw3::mailimage
