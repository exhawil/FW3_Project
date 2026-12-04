#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

static bool write_selection_manifest(HANDLE output,const std::vector<std::wstring>& paths) {
    constexpr size_t blockSize=65536;
    std::string buffer;
    buffer.reserve(blockSize);
    auto flush=[&] {
        DWORD written=0;
        if(!WriteFile(output,buffer.data(),static_cast<DWORD>(buffer.size()),&written,nullptr) || written!=buffer.size())
            return false;
        buffer.clear();
        return true;
    };
    for(const auto& path:paths) {
        const auto encoded=std::filesystem::path(path).u8string();
        if(encoded.empty() || encoded.size()>131068 || encoded.find_first_of(u8"\r\n")!=std::u8string::npos)return false;
        buffer.append(reinterpret_cast<const char*>(encoded.data()),encoded.size());
        buffer.push_back('\n');
        if(buffer.size()>=blockSize && !flush())return false;
    }
    return buffer.empty() || flush();
}
