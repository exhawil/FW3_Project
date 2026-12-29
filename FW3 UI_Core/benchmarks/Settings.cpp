#include "Fw3Ui.hpp"
#include "Fw3Data.hpp"
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

namespace ui = fw3::ui;

int wmain(int argc, wchar_t** argv) {
    const auto group = L"FW3 UI Settings Test " + std::to_wstring(GetCurrentProcessId()) +
                       L"-" + std::to_wstring(GetTickCount64());
    const auto key = group.c_str();
    const auto folder = fw3::data::directory(key);
    std::error_code error;
    if (folder.empty() || !std::filesystem::create_directories(folder,error)) return 1;
    const auto path = folder / L"test.bin";
    const auto widthFile=folder / L"width.bin";
    struct Cleanup {
        const std::filesystem::path& file;
        const std::filesystem::path& width;
        const std::filesystem::path& dir;
        ~Cleanup() {
            DeleteFileW(file.c_str());
            DeleteFileW(width.c_str());
            RemoveDirectoryW(dir.c_str());
        }
    } cleanup{path,widthFile,folder};
    const auto sameFile = [&](auto save) {
        // Deny replacement but permit reads. A redundant write would fail.
        const auto file = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                      OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file==INVALID_HANDLE_VALUE) return false;
        const bool ok = save();
        CloseHandle(file);
        return ok;
    };
    constexpr auto name = L"test";
    const auto scalar = [&] { return ui::write_setting(key,name,17); };
    if (!scalar() || !sameFile(scalar)) return 2;
    if (!sameFile([&] { return !ui::write_setting(key,name,18); })) return 3;
    if (ui::read_setting(key,name,0)!=17) return 4;
    const auto text = [&] { return ui::write_setting_text(key,name,L"문서"); };
    if (!text() || !sameFile(text)) return 5;
    wchar_t value[8]{};
    if (!ui::read_setting_text(key,name,value,sizeof(value)) || wcscmp(value,L"문서")) return 6;
    std::array<unsigned char,1025> bytes{}, actual{};
    const auto save = [&](DWORD n) { return ui::write_setting_data(key,name,bytes.data(),n); };
    for (DWORD size : {0u,1u,4u,96u,1024u,1025u}) {
        if (!save(size) || !ui::read_setting_data(key,name,actual.data(),size)) return 7;
        if (size<=1024 && !sameFile([&] { return save(size); })) return 8;
        if (!size) continue;
        // A separate writer changes only the last byte. The next save must restore it.
        actual=bytes;
        actual[size-1]^=0xff;
        if (!fw3::data::write(key,name,actual.data(),size) || !save(size) ||
            !ui::read_setting_data(key,name,actual.data(),size) || actual!=bytes) return 9;
        if (!DeleteFileW(path.c_str()) || !save(size)) return 10;
    }
    if (ui::write_setting_data(key,name,nullptr,1)) return 11;
    if (!scalar()) return 14;
    IO_COUNTERS before{},same{},changed{};
    if (!GetProcessIoCounters(GetCurrentProcess(),&before) || !scalar() ||
        !GetProcessIoCounters(GetCurrentProcess(),&same) || !ui::write_setting(key,name,18) ||
        !GetProcessIoCounters(GetCurrentProcess(),&changed)) return 15;
    if (same.WriteTransferCount!=before.WriteTransferCount ||
        changed.WriteTransferCount<same.WriteTransferCount+sizeof(DWORD) ||
        changed.ReadTransferCount!=same.ReadTransferCount) return 16;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
        if (entry.path()!=path) return 12;
    std::puts("Settings: scalar, text, size boundaries, locks, external updates and deletion passed");
    if (argc!=2 || wcscmp(argv[1],L"--measure")) return 0;
    // Interleave reads and writes on the same volume and path. Each sample starts
    // with the same panel layout and changes only the workspace width.
    constexpr size_t trials=101;
    std::array<double,trials> samples[2]{};
    const auto run = [&](bool compare, DWORD width) {
        const auto before=std::chrono::steady_clock::now();
        const bool ok=compare ? save(96) && ui::write_setting(key,L"width",width)
                              : fw3::data::write_file_atomic(path,bytes.data(),96) &&
                                fw3::data::write_file_atomic(widthFile,&width,sizeof(width));
        if (!ok) return -1.0;
        return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count();
    };
    for (size_t i=0;i<trials+4;++i) {
        for (int j=0;j<2;++j) {
            const int which=int(i%2)^j;
            const auto elapsed=run(which!=0,280+8*j);
            if (elapsed<0) return 13;
            if (i>=4) samples[which][i-4]=elapsed;
        }
    }
    for (auto& times : samples) {
        std::sort(times.begin(),times.end());
        std::printf("%s median=%.3f p95=%.3f p99=%.3f ms\n",
                    &times==samples?"always-write":"compare",times[50],times[95],times[99]);
    }
    return 0;
}
