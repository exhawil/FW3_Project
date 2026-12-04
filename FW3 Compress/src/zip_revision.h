#pragma once
#include <windows.h>
#include <string>

static std::wstring zip_revision(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_BASIC_INFO times{};
    if(!GetFileInformationByHandle(file,&info) ||
        (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileInformationByHandleEx(file,FileBasicInfo,&times,sizeof(times)))return {};
    return std::to_wstring(info.dwVolumeSerialNumber)+L":"+std::to_wstring(info.nFileIndexHigh)+L":"+
        std::to_wstring(info.nFileIndexLow)+L":"+std::to_wstring(info.nFileSizeHigh)+L":"+
        std::to_wstring(info.nFileSizeLow)+L":"+std::to_wstring(times.ChangeTime.QuadPart)+L":"+
        std::to_wstring(times.LastWriteTime.QuadPart);
}
