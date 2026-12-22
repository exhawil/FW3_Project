#pragma once
#include <optional>
#include <virtdisk.h>
#include <shellapi.h>

namespace {
using Bytes = unsigned long long;
constexpr Bytes MiB=1ull<<20;
fs::path diskPath(){
    auto dir=home()/L"Linux", file=dir/L"ext4.vhdx";
    if(!installed() || ((GetFileAttributesW(dir.c_str())|GetFileAttributesW(file.c_str()))&FILE_ATTRIBUTE_REPARSE_POINT))
        throw Text(L"FW3 가상 디스크 경로를 확인하세요.");
    return file;
}
Bytes occupied(const fs::path& file){
    DWORD high=0;
    SetLastError(0);
    DWORD low=GetCompressedFileSizeW(file.c_str(),&high);
    if(low==INVALID_FILE_SIZE && GetLastError())throw Text(L"Windows 디스크 점유량을 확인하지 못했습니다.");
    return (Bytes(high)<<32)|low;
}

// Read only a detached, standalone WSL VHDX. Unknown layouts fall back to df.
std::optional<Bytes> payloadEstimate(const fs::path& file,Bytes size){
    Handle h{CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr)};
    if(h.h==INVALID_HANDLE_VALUE || (GetFileAttributesW(file.c_str())&FILE_ATTRIBUTE_SPARSE_FILE))return std::nullopt;
    auto read=[&](Bytes off,void* dst,DWORD n){
        LARGE_INTEGER pos{};pos.QuadPart=off;DWORD got=0;
        return off<size && n<=size-off && SetFilePointerEx(h.h,pos,nullptr,FILE_BEGIN) &&
            ReadFile(h.h,dst,n,&got,nullptr) && got==n;
    };
    struct Header{char magic[8];DWORD count,reserved;};
    struct Region{GUID id;Bytes offset;DWORD length,flags;};
    struct Item{GUID id;DWORD offset,length,flags,reserved;};
    Header r{},m{};Region regions[2]{},bat{},meta{};
    if(!read(192*1024,&r,sizeof r)||memcmp(r.magic,"regi",4)||r.count!=2||
       !read(192*1024+16,regions,sizeof regions))return std::nullopt;
    Bytes overhead=2*MiB;
    for(auto& e:regions){
        if(e.offset>=size||e.length>size-e.offset)return std::nullopt;
        overhead=(std::max)(overhead,e.offset+e.length);
        if(e.id.Data1==0x2dc27766)bat=e;
        if(e.id.Data1==0x8b7ca206)meta=e;
    }
    if(!bat.length||!meta.length||!read(meta.offset,&m,sizeof m)||memcmp(m.magic,"metadata",8)||(m.count>>16)>64)return std::nullopt;
    DWORD params[2]{},sector=0;Bytes capacity=0;
    for(DWORD i=0;i<(m.count>>16);++i){
        Item e{};
        if(!read(meta.offset+32+i*sizeof e,&e,sizeof e)||Bytes(e.offset)+e.length>meta.length)return std::nullopt;
        auto at=meta.offset+e.offset;
        if(e.id.Data1==0xcaa16737 && !read(at,params,8))return std::nullopt;
        if(e.id.Data1==0x8141bf1d && !read(at,&sector,4))return std::nullopt;
        if(e.id.Data1==0x2fa54224 && !read(at,&capacity,8))return std::nullopt;
    }
    if(params[0]!=MiB||params[1]||sector!=512||!capacity||capacity%MiB||bat.length>64*MiB)return std::nullopt;
    const Bytes blocks=capacity/MiB;
    std::vector<Bytes> table(bat.length/8);
    if(bat.length%8||blocks+(blocks-1)/4096>table.size()||!read(bat.offset,table.data(),bat.length))return std::nullopt;
    for(size_t i=0;i<blocks;++i){
        auto state=table[i+i/4096]&7;
        if(state==6)overhead+=MiB;
        else if(state>3)return std::nullopt;
    }
    return size>overhead?size-overhead:0;
}
}

DWORD compactFw3File(){
    auto file=diskPath();
    VIRTUAL_STORAGE_TYPE type{VIRTUAL_STORAGE_TYPE_DEVICE_VHDX,{0xec984aec,0xa0f9,0x47e9,{0x90,0x1f,0x71,0x41,0x5a,0x66,0x34,0x5b}}};
    OPEN_VIRTUAL_DISK_PARAMETERS open{};
    open.Version=OPEN_VIRTUAL_DISK_VERSION_1;
    open.Version1.RWDepth=OPEN_VIRTUAL_DISK_RW_DEPTH_DEFAULT;
    COMPACT_VIRTUAL_DISK_PARAMETERS op{};
    op.Version=COMPACT_VIRTUAL_DISK_VERSION_1;
    for(int i=0;i<30;++i){
        Handle disk{};
        DWORD err=OpenVirtualDisk(&type,file.c_str(),VIRTUAL_DISK_ACCESS_METAOPS,OPEN_VIRTUAL_DISK_FLAG_NONE,&open,&disk.h);
        if(!err)err=CompactVirtualDisk(disk.h,COMPACT_VIRTUAL_DISK_FLAG_NONE,&op,nullptr);
        if(err!=ERROR_SHARING_VIOLATION && err!=ERROR_BUSY && err!=ERROR_DEVICE_IN_USE)return err;
        Sleep(500);
    }
    return ERROR_BUSY;
}

namespace {
DWORD elevatedCompact(){
    wchar_t path[32768]{};
    if(!GetModuleFileNameW(nullptr,path,32768))return GetLastError();
    auto cli=fs::path(path).parent_path()/L"fw3wsl.exe";
    SHELLEXECUTEINFOW si{sizeof si};
    si.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    si.lpVerb=L"runas";si.lpFile=cli.c_str();si.lpParameters=L"--compact-detached-fw3";si.nShow=SW_HIDE;
    if(!ShellExecuteExW(&si))return GetLastError();
    Handle proc{si.hProcess};
    DWORD code=1;
    if(WaitForSingleObject(proc.h,INFINITE)==WAIT_OBJECT_0)GetExitCodeProcess(proc.h,&code);
    return code;
}

Text manageDisk(const Text& action,const Progress& report){
    auto path=diskPath();
    bool clean=action==L"disk-clean",compact=action==L"disk-compact"||action==L"disk-compact-ui";
    report(5,L"가상 디스크 확인",L"FW3-WSL2 · ext4.vhdx");
    Bytes initial=occupied(path);
    auto estimate=clean||compact?std::nullopt:payloadEstimate(path,initial);
    if((clean||compact)&&(reachable()||!linuxRun(owns)))throw Text(L"ComfyUI를 중지한 후 다시 시도하세요.");
    if(clean){
        report(30,L"패키지 캐시 정리",L"pip · APT");
        if(linuxRun(L"cd /home/fw3; if [ -d .cache/pip ]; then venv/bin/python -I -m pip --isolated cache purge; fi")||
           linuxRun(L"/usr/bin/apt-get clean",true))throw Text(L"캐시 정리 중 오류가 발생했습니다. 사용량을 다시 확인하세요.");
    }
    Bytes used=0,cache=0,backup=0;
    auto code=process(systemTool(L"wsl.exe"),{L"-d",distro,L"-u",L"root",L"--cd",L"/",L"--exec",L"/bin/sh",L"-ec",LR"sh(
export LC_ALL=C
df -B1 --output=used / | tail -1
for dir in /home/fw3/.cache/pip /var/cache/apt/archives /home/fw3/.fw3-updates/previous; do
  if [ -d "$dir" ]; then du -sxB1 "$dir"; fi
done
)sh"},true,false,nullptr,[&](const std::string& line){
        std::istringstream in(line);Bytes n;std::string name;
        if(!(in>>n))return;
        if(!(in>>name))used=n;
        else if(name=="/home/fw3/.fw3-updates/previous")backup=n;
        else cache+=n;
    });
    if(code||!used)throw Text(L"Linux 사용량을 읽지 못했습니다.");
    Bytes before=occupied(path);
    if(compact){
        report(22,L"빈 공간 표시",L"파일 동기화 · TRIM");
        if(linuxRun(L"sync; /usr/sbin/fstrim /; sync",true))throw Text(L"TRIM 실패로 압축을 중단했습니다.");
        report(45,L"가상 디스크 분리",distro);
        if(reachable()||!linuxRun(owns)||process(systemTool(L"wsl.exe"),{L"--terminate",distro}))
            throw Text(L"FW3-WSL2를 종료하지 못했습니다.");
        report(60,L"가상 디스크 압축",L"완료될 때까지 FW3-WSL2를 실행하지 마세요.");
        DWORD err=compactFw3File();
        if((err==ERROR_ACCESS_DENIED||err==ERROR_PRIVILEGE_NOT_HELD||err==ERROR_ELEVATION_REQUIRED)&&action==L"disk-compact-ui")
            err=elevatedCompact();
        if(err==ERROR_CANCELLED)throw Text(L"압축이 취소되었습니다. FW3-WSL2는 종료된 상태입니다.");
        if(err)throw Text(L"압축 실패 · Windows 오류 ")+std::to_wstring(err)+L" · 디스크 사용 여부와 관리자 권한을 확인하세요.";
    }
    Bytes after=occupied(path),gap=after>used?after-used:0;
    if(compact)estimate=payloadEstimate(path,after);
    else if(initial!=after)estimate.reset();
    report(100,L"확인 완료",L"FW3-WSL2");
    return L"windows="+std::to_wstring(after)+L" linux="+std::to_wstring(used)+
        L" gap="+std::to_wstring(gap)+L" estimate="+std::to_wstring(estimate?(std::min)(*estimate,gap):gap)+
        L" bat="+std::to_wstring(estimate?1:0)+L" cache="+std::to_wstring(cache)+L" backup="+std::to_wstring(backup)+
        L" before="+std::to_wstring(before)+L" compact="+std::to_wstring(compact)+
        L" reclaimed="+std::to_wstring(before>after?before-after:0);
}
}
