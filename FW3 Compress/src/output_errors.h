#pragma once

static bool out_of_disk_space(DWORD code) noexcept {
    return code==ERROR_DISK_FULL || code==ERROR_HANDLE_DISK_FULL || code==ERROR_DISK_QUOTA_EXCEEDED;
}

static struct OutputStorageError {
    mutex lock;
    DWORD code=0;
    wstring path;

    void capture(DWORD error,const fs::path* destination=nullptr,HANDLE file=INVALID_HANDLE_VALUE) noexcept {
        if(!out_of_disk_space(error))return;
        lock_guard guard(lock);
        if(code)return;
        code=error;
        try {
            if(destination)path=destination->wstring();
            else if(file!=INVALID_HANDLE_VALUE) {
                wchar_t name[32768];
                const auto size=GetFinalPathNameByHandleW(file,name,static_cast<DWORD>(std::size(name)),FILE_NAME_OPENED);
                if(size && size<std::size(name))path=fs::path(wstring_view(name,size)).parent_path().wstring();
            }
        }catch(...){}
    }
} outputStorageError;

static bool write_output(HANDLE file,const void* data,DWORD size,const fs::path* dest=nullptr) noexcept {
    DWORD written=0;
    if(WriteFile(file,data,size,&written,nullptr))return written==size;
    outputStorageError.capture(GetLastError(),dest,file);
    return false;
}

static bool resize_output(HANDLE file,const fs::path& dest) noexcept {
    if(SetEndOfFile(file))return true;
    outputStorageError.capture(GetLastError(),&dest,file);
    return false;
}
