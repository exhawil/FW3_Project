#include "open_files.hpp"
#include <tlhelp32.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace openfiles {
namespace {
struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    void close() { if (*this) CloseHandle(value); value = nullptr; }
};

// NtQuerySystemInformation(SystemExtendedHandleInformation) on Windows x64.
struct SystemHandle {
    PVOID object;
    ULONG_PTR pid, value;
    ULONG access;
    USHORT trace, type;
    ULONG attributes, reserved;
};
struct SystemHandles {
    ULONG_PTR count, reserved;
    SystemHandle handles[1];
};
struct Packet { DWORD pid, path, process, executable; };
constexpr size_t maxPath = 32767;
constexpr DWORD handleInfoClass = 64;
constexpr LONG lengthMismatch = static_cast<LONG>(0xC0000004u);
using QuerySystem = LONG (NTAPI*)(ULONG, PVOID, ULONG, PULONG);

std::wstring modulePath() {
    std::wstring path(maxPath + 1, L'\0');
    const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) return {};
    path.resize(size);
    return path;
}

std::vector<SystemHandle> fileHandles(HANDLE reference) {
    const auto address = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    if (!address) throw ntfs::Error{L"Windows 핸들 조회를 사용할 수 없습니다."};
    QuerySystem query{};
    static_assert(sizeof(query) == sizeof(address));
    memcpy(&query, &address, sizeof(query));
    for (size_t capacity = 2 * 1024 * 1024; capacity <= 128 * 1024 * 1024;) {
        std::vector<unsigned char> buffer(capacity);
        ULONG needed = 0;
        const auto status = query(handleInfoClass, buffer.data(), static_cast<ULONG>(capacity), &needed);
        if (status == lengthMismatch) {
            capacity = std::max(capacity * 2, static_cast<size_t>(needed) + 1024 * 1024);
            continue;
        }
        if (status < 0) break;
        const auto& result = *reinterpret_cast<const SystemHandles*>(buffer.data());
        if (result.count > (capacity - offsetof(SystemHandles, handles)) / sizeof(SystemHandle)) break;
        const auto pid = GetCurrentProcessId();
        const auto handleValue = reinterpret_cast<ULONG_PTR>(reference);
        const auto* end = result.handles + result.count;
        const auto* probe = std::find_if(result.handles, end,
            [&](const auto& item) { return item.pid == pid && item.value == handleValue; });
        if (probe == end) break;
        std::vector<SystemHandle> files;
        for (auto item = result.handles; item != end; ++item)
            if (item->type == probe->type && item->pid && item->pid != pid && item->pid <= MAXDWORD)
                files.push_back(*item);
        std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
            return std::tie(a.pid, a.value) < std::tie(b.pid, b.value);
        });
        return files;
    }
    throw ntfs::Error{L"Windows 핸들 목록을 읽을 수 없습니다."};
}

std::unordered_map<DWORD, std::wstring> processNames() {
    std::unordered_map<DWORD, std::wstring> names;
    Handle snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    PROCESSENTRY32W process{sizeof(process)};
    if (snapshot && Process32FirstW(snapshot.value, &process)) {
        do { names.emplace(process.th32ProcessID, process.szExeFile); }
        while (Process32NextW(snapshot.value, &process));
    }
    return names;
}

std::wstring imagePath(HANDLE process) {
    std::wstring path(maxPath + 1, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

std::wstring filePath(HANDLE handle, std::wstring& buffer) {
    if (GetFileType(handle) != FILE_TYPE_DISK) return {};
    FILE_STANDARD_INFO info{};
    if (!GetFileInformationByHandleEx(handle, FileStandardInfo, &info, sizeof(info)) || info.Directory) return {};
    const auto capacity = static_cast<DWORD>(buffer.size());
    auto size = GetFinalPathNameByHandleW(handle, buffer.data(), capacity, FILE_NAME_OPENED | VOLUME_NAME_DOS);
    if (!size || size >= capacity) {
        size = GetFinalPathNameByHandleW(handle, buffer.data(), capacity, FILE_NAME_OPENED | VOLUME_NAME_GUID);
        if (!size || size >= capacity) return {};
    }
    const std::wstring_view path(buffer.data(), size);
    if (path.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + std::wstring(path.substr(8));
    if (path.size() > 7 && path.starts_with(L"\\\\?\\") && path[5] == L':') return std::wstring(path.substr(4));
    return std::wstring(path);
}

bool writePacket(HANDLE output, const Entry& entry, std::vector<unsigned char>& buffer) {
    const Packet header{entry.pid, static_cast<DWORD>(entry.path.size()), static_cast<DWORD>(entry.process.size()),
        static_cast<DWORD>(entry.executable.size())};
    buffer.resize(sizeof(header) + (header.path + header.process + header.executable) * sizeof(wchar_t));
    auto* destination = buffer.data();
    memcpy(destination, &header, sizeof(header));
    destination += sizeof(header);
    for (const auto* text : {&entry.path, &entry.process, &entry.executable}) {
        const auto bytes = text->size() * sizeof(wchar_t);
        memcpy(destination, text->data(), bytes);
        destination += bytes;
    }
    DWORD written = 0;
    return WriteFile(output, buffer.data(), static_cast<DWORD>(buffer.size()), &written, nullptr) &&
        written == buffer.size();
}

int scan(HANDLE output) {
    const auto self = modulePath();
    Handle probe{CreateFileW(self.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!probe) return 1;
    const auto names = processNames();
    const auto files = fileHandles(probe.value);
    Handle process, duplicate;
    DWORD currentPid = 0, inaccessible = 0;
    Entry entry{};
    std::wstring pathBuffer(maxPath + 1, L'\0');
    std::vector<unsigned char> packet;
    for (const auto& item : files) {
        if (item.pid != currentPid) {
            currentPid = static_cast<DWORD>(item.pid);
            process.close();
            process.value = OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, currentPid);
            if (!process) process.value = OpenProcess(PROCESS_DUP_HANDLE, FALSE, currentPid);
            if (!process) { ++inaccessible; continue; }
            entry.pid = currentPid;
            entry.executable = imagePath(process.value);
            const auto name = names.find(currentPid);
            if (!entry.executable.empty()) {
                const auto slash = entry.executable.find_last_of(L'\\');
                entry.process = entry.executable.substr(slash == entry.executable.npos ? 0 : slash + 1);
            } else entry.process = name == names.end() ? L"" : name->second;
        }
        if (!process) continue;
        if (!DuplicateHandle(process.value, reinterpret_cast<HANDLE>(item.value), GetCurrentProcess(),
            &duplicate.value, 0, FALSE, DUPLICATE_SAME_ACCESS)) continue;
        entry.path = filePath(duplicate.value, pathBuffer);
        duplicate.close();
        if (!entry.path.empty() && !writePacket(output, entry, packet)) return 1;
    }
    const Packet done{0, inaccessible, 0, 0};
    DWORD written = 0;
    return WriteFile(output, &done, sizeof(done), &written, nullptr) && written == sizeof(done) ? 0 : 1;
}

struct Receiver {
    Snapshot snapshot;
    std::vector<unsigned char> input;
    bool done = false;
    bool drain(HANDLE pipe) {
        std::array<unsigned char, 64 * 1024> chunk;
        DWORD available = 0;
        for (int batch = 0; batch < 16 &&
            PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) && available; ++batch) {
            DWORD size = 0;
            if (!ReadFile(pipe, chunk.data(), std::min<DWORD>(available, static_cast<DWORD>(chunk.size())),
                &size, nullptr) || !size) break;
            input.insert(input.end(), chunk.begin(), chunk.begin() + size);
            size_t used = 0;
            while (input.size() - used >= sizeof(Packet)) {
                Packet header{};
                memcpy(&header, input.data() + used, sizeof(header));
                if (!header.pid) {
                    snapshot.inaccessible = header.path;
                    done = true;
                    used += sizeof(header);
                    break;
                }
                if (!header.path || header.path > maxPath || header.process > maxPath || header.executable > maxPath)
                    return false;
                const size_t bytes = sizeof(Packet) +
                    (size_t(header.path) + header.process + header.executable) * sizeof(wchar_t);
                if (input.size() - used < bytes) break;
                size_t next = used + sizeof(Packet);
                const auto readText = [&](DWORD chars) {
                    std::wstring value(chars, L'\0');
                    memcpy(value.data(), input.data() + next, size_t(chars) * sizeof(wchar_t));
                    next += size_t(chars) * sizeof(wchar_t);
                    return value;
                };
                snapshot.entries.push_back({header.pid, readText(header.path), readText(header.process),
                    readText(header.executable)});
                used += bytes;
            }
            if (used) input.erase(input.begin(), input.begin() + used);
            if (done) break;
        }
        return true;
    }
};

bool launch(const std::wstring& executable, HANDLE pipe, PROCESS_INFORMATION& process) {
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) return false;
    std::vector<unsigned char> buffer(bytes);
    const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &bytes)) return false;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes;
    const bool ready = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        &pipe, sizeof(pipe), nullptr, nullptr) != FALSE;
    auto command = L"\"" + executable + L"\" --open-files-worker " +
        std::to_wstring(reinterpret_cast<ULONG_PTR>(pipe));
    const bool started = ready && CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr,
        TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr,
        &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(attributes);
    return started;
}
}

int runWorker(std::wstring_view handleArgument) {
    if (handleArgument.empty() || handleArgument.find_first_not_of(L"0123456789") != handleArgument.npos) return 1;
    try {
        const auto value = std::stoull(std::wstring(handleArgument));
        const auto pipe = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(value));
        if (GetFileType(pipe) != FILE_TYPE_PIPE) return 1;
        return scan(pipe);
    } catch (...) { return 1; }
}

Snapshot capture(std::stop_token stop) {
    if (stop.stop_requested()) return {};
    Handle read, write;
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    if (!CreatePipe(&read.value, &write.value, &security, 64 * 1024))
        return {{}, 0, false, L"열린 파일 조회 통로를 만들 수 없습니다."};
    PROCESS_INFORMATION process{};
    if (!launch(modulePath(), write.value, process))
        return {{}, 0, false, L"열린 파일 조회를 시작할 수 없습니다."};
    Handle child{process.hProcess}, thread{process.hThread};
    Handle job{CreateJobObjectW(nullptr, nullptr)};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job && (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !AssignProcessToJobObject(job.value, child.value))) job.close();
    if (ResumeThread(thread.value) == static_cast<DWORD>(-1)) {
        TerminateProcess(child.value, 1);
        return {{}, 0, false, L"열린 파일 조회를 시작할 수 없습니다."};
    }
    thread.close();
    write.close();
    Receiver receiver;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
    try {
        while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            if (!receiver.drain(read.value) || receiver.done) break;
            if (WaitForSingleObject(child.value, 20) != WAIT_TIMEOUT) {
                receiver.drain(read.value);
                break;
            }
        }
    } catch (...) {
        TerminateProcess(child.value, 1);
        throw;
    }
    if (!receiver.done && WaitForSingleObject(child.value, 0) == WAIT_TIMEOUT) {
        TerminateProcess(child.value, 1);
        receiver.snapshot.partial = true;
    }
    if (!receiver.done) {
        if (receiver.snapshot.entries.empty() && !receiver.snapshot.partial)
            receiver.snapshot.error = L"Windows 핸들 목록을 읽을 수 없습니다.";
        else receiver.snapshot.partial = true;
    }
    const auto comparePaths = [](const Entry& a, const Entry& b) {
        return CompareStringOrdinal(a.path.c_str(), -1, b.path.c_str(), -1, FALSE);
    };
    auto& entries = receiver.snapshot.entries;
    std::sort(entries.begin(), entries.end(), [&](const Entry& a, const Entry& b) {
        return a.pid == b.pid ? comparePaths(a, b) == CSTR_LESS_THAN : a.pid < b.pid;
    });
    entries.erase(std::unique(entries.begin(), entries.end(), [&](const Entry& a, const Entry& b) {
        return a.pid == b.pid && comparePaths(a, b) == CSTR_EQUAL;
    }), entries.end());
    return std::move(receiver.snapshot);
}
}
