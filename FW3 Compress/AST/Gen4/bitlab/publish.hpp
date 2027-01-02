#pragma once
#include "samples.hpp"
#include <system_error>
#include <cerrno>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace g4 {
#ifdef _WIN32
using Arg=wchar_t;
[[noreturn]] inline void ioError(const char *where) {
    throw std::system_error(int(GetLastError()),std::system_category(),where);
}
inline void publish(const fs::path &dest,View bytes) {
    const auto path=fs::absolute(dest);
    const auto &name=path.native();
    require(!path.filename().empty() && path.filename().native().find(L':')==std::wstring::npos &&
            name.size()<32768);
    const size_t len=name.size()*sizeof(wchar_t);
    std::vector<u64> space((sizeof(FILE_RENAME_INFO)+len+7)/8);
    auto *info=reinterpret_cast<FILE_RENAME_INFO*>(space.data());
    info->ReplaceIfExists=FALSE;
    info->RootDirectory=nullptr;
    info->FileNameLength=DWORD(len);
    std::memcpy(info->FileName,name.data(),len);
    const auto dir=path.parent_path();
    HANDLE h=INVALID_HANDLE_VALUE;
    for(DWORD i=0;i<32;++i) {
        const auto temp=dir/(L".g4-"+std::to_wstring(GetCurrentProcessId())+L"-"+
                     std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(i)+L".part");
        if(temp==path) continue;
        h=CreateFileW(temp.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
                      FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        if(h!=INVALID_HANDLE_VALUE) break;
        if(GetLastError()!=ERROR_FILE_EXISTS) ioError("create staging file");
    }
    if(h==INVALID_HANDLE_VALUE) throw std::runtime_error("staging name unavailable");
    FILE_DISPOSITION_INFO discard{TRUE};
    try {
        if(!SetFileInformationByHandle(h,FileDispositionInfo,&discard,sizeof(discard))) ioError("protect partial file");
        while(!bytes.empty()) {
            const auto count=DWORD(std::min<size_t>(bytes.size(),1u<<20));
            DWORD used=0;
            if(!WriteFile(h,bytes.data(),count,&used,nullptr)) ioError("write");
            if(used==0) throw std::runtime_error("short write");
            bytes=bytes.subspan(used);
        }
        if(!FlushFileBuffers(h)) ioError("flush");
        FILE_DISPOSITION_INFO keep{FALSE};
        if(!SetFileInformationByHandle(h,FileDispositionInfo,&keep,sizeof(keep))) ioError("commit staging file");
        if(!SetFileInformationByHandle(h,FileRenameInfo,info,DWORD(space.size()*sizeof(u64)))) ioError("publish without overwrite");
    } catch(...) {
        SetFileInformationByHandle(h,FileDispositionInfo,&discard,sizeof(discard));
        CloseHandle(h);
        throw;
    }
    if(!CloseHandle(h)) ioError("close");
}
#else
using Arg=char;
inline void publish(const fs::path &dest,View bytes) {
    const auto path=fs::absolute(dest);
    require(!path.filename().empty());
    auto tmp=(path.parent_path()/".g4-XXXXXX").native();
    int fd=::mkstemp(tmp.data());
    if(fd<0) throw std::system_error(errno,std::generic_category(),"staging");
    try {
        while(!bytes.empty()) {
            const auto n=::write(fd,bytes.data(),std::min<size_t>(1u<<20,bytes.size()));
            if(n<0 && errno==EINTR) continue;
            if(n<=0) throw std::system_error(n<0?errno:EIO,std::generic_category(),"write");
            bytes=bytes.subspan(size_t(n));
        }
        if(::fsync(fd)) throw std::system_error(errno,std::generic_category(),"flush");
        const int status=::close(fd);fd=-1;
        if(status) throw std::system_error(errno,std::generic_category(),"close");
        if(::link(tmp.c_str(),path.c_str())) throw std::system_error(errno,std::generic_category(),"publish without overwrite");
    } catch(...) {
        if(fd>=0) ::close(fd);
        ::unlink(tmp.c_str());
        throw;
    }
    if(::unlink(tmp.c_str())) throw std::system_error(errno,std::generic_category(),"unstage");
}
#endif
}
