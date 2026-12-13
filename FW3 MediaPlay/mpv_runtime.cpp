#include "mpv_runtime.hpp"
#include <bcrypt.h>
#include "Fw3Data.hpp"
#include <array>
#include <filesystem>
#include <memory>
#include <string>

namespace fw3::media {
namespace fs = std::filesystem;
namespace {
struct Module {
    const wchar_t* name;
    const wchar_t* url;
    const char* archiveHash;
    const char* fileHash;
    const wchar_t* extract;
    size_t bytes;
};
constexpr wchar_t url[] = L"https://github.com/shinchiro/mpv-winbuild-cmake/releases/download/"
    L"20261210/mpv-dev-x86_64-20261210-git-afd386480c.7z";
constexpr char archiveHash[] = "9f7cb0c52e4e1297aa5ab2e33fe59273b81646a8d93b9361042d8d4c875d3af5";
constexpr char dllHash[] = "0cdea144d82472c0fa7b74e6184d30cbea123d2bcad9f4f8dec9bded4fccb62a";
constexpr wchar_t dll[] = L"libmpv-2.dll";

constexpr Module player{dll, url, archiveHash, dllHash, L"-xf module.pkg libmpv-2.dll", 32156873};
constexpr Module audio{L"ffmpeg.exe",
    L"https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip",
    "b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd",
    "ed8f66cb877087a96f5bbb40a2944f0e764f2ad8870d5cb647360d912e62bc07",
    L"-xf module.pkg --strip-components 2 ffmpeg-9.1-essentials_build/bin/ffmpeg.exe", 119467219};

using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
Handle verified_file(const fs::path& path, const char* expected) {
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr), CloseHandle);
    if (file.get() == INVALID_HANDLE_VALUE) file.release();
    if (!file) return file;
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) < 0) {
        file.reset();
        return file;
    }
    std::array<UCHAR, 65536> buffer;
    DWORD count{};
    while (true) {
        if (!ReadFile(file.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) ||
            (count && BCryptHashData(hash, buffer.data(), count, 0) < 0)) {
            file.reset();
            break;
        }
        if (!count) break;
    }
    UCHAR digest[32];
    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) file.reset();
    BCryptDestroyHash(hash);
    constexpr char hex[] = "0123456789abcdef";
    for (size_t i = 0; file && i < sizeof(digest); ++i)
        if (hex[digest[i] >> 4] != expected[2*i] || hex[digest[i] & 15] != expected[2*i+1]) file.reset();
    return file;
}

bool succeeded(HANDLE process) {
    Handle owner(process, CloseHandle);
    DWORD result{};
    return WaitForSingleObject(process, INFINITE) == WAIT_OBJECT_0 &&
           GetExitCodeProcess(process, &result) && result == 0;
}

bool run_tool(const fs::path& dir, const wchar_t* tool, const std::wstring& args) {
    wchar_t system[MAX_PATH];
    const auto n = GetSystemDirectoryW(system, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const auto exe = fs::path(system) / tool;
    auto command = L"\"" + exe.wstring() + L"\" " + args;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, dir.c_str(), &startup, &process)) return false;
    CloseHandle(process.hThread);
    return succeeded(process.hProcess);
}

struct Staging {
    fs::path dir;
    const wchar_t* name;
    ~Staging() {
        DeleteFileW((dir / L"module.pkg").c_str());
        DeleteFileW((dir / name).c_str());
        RemoveDirectoryW(dir.c_str());
    }
};
}

static int install_module(const fs::path& folder, const Module& module) try {
    fs::create_directories(folder);
    const auto target = folder / module.name;
    if (verified_file(target, module.fileHash)) return 0;
    const auto dir = folder / (L".mpv-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!CreateDirectoryW(dir.c_str(), nullptr)) return static_cast<int>(GetLastError());
    Staging cleanup{dir, module.name};
    if (!run_tool(dir, L"curl.exe", std::wstring(L"-q --proto =https --proto-redir =https -fsSL "
                  L"--retry 2 --connect-timeout 15 --max-time 300 --max-filesize ") + std::to_wstring(module.bytes) +
                  L" -o module.pkg " + module.url))
        return ERROR_NETWORK_UNREACHABLE;
    auto archive = verified_file(dir / L"module.pkg", module.archiveHash);
    if (!archive || !run_tool(dir, L"tar.exe", module.extract) ||
        !verified_file(dir / module.name, module.fileHash)) return ERROR_INVALID_DATA;
    if (MoveFileExW((dir / module.name).c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return 0;
    return verified_file(target, module.fileHash) ? 0 : ERROR_WRITE_FAULT;
} catch (...) { return ERROR_INSTALL_FAILURE; }

HANDLE prepare_audio_tool(std::wstring& path) try {
    const auto root = data::directory(L"FW3 MediaPlay");
    if (root.empty()) return nullptr;
    const auto folder = root / L"Modules";
    path = (folder / audio.name).wstring();
    auto file = verified_file(path, audio.fileHash);
    if (file) return file.release();
    if (install_module(folder, audio)) return nullptr;
    return verified_file(path, audio.fileHash).release();
} catch (...) { return nullptr; }

HMODULE load_mpv(HWND owner) try {
    const auto dataDir = data::directory(L"FW3 MediaPlay");
    if (dataDir.empty()) return nullptr;
    const auto folder = dataDir / L"Modules";
    const auto path = folder / dll;
    auto file = verified_file(path, dllHash);
    if (!file) {
        PostMessageW(owner, mpv_downloading, 0, 0);
        if (install_module(folder, player)) return nullptr;
        file = verified_file(path, dllHash);
    }
    return file ? LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) : nullptr;
} catch (...) { return nullptr; }
}
