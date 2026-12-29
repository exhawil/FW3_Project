#pragma once
#include <windows.h>
#include <utility>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace fw3::app {
inline std::filesystem::path executable() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const auto count = GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        if (!count) return {};
        if (count < path.size()) {
            path.resize(count);
            return std::filesystem::path(std::move(path));
        }
        if (path.size() == 32768) return {};
        path.resize(path.size() < 16384 ? path.size()*2 : 32768);
    }
}

inline std::filesystem::path registered_path(const wchar_t* name, HKEY root = HKEY_LOCAL_MACHINE) {
    const auto key = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + name;
    wchar_t value[32768];
    DWORD bytes = sizeof(value);
    std::error_code error;
    if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,
                     nullptr, value, &bytes) == ERROR_SUCCESS) {
        const std::filesystem::path path(value);
        if (path.is_absolute() && std::filesystem::is_regular_file(path, error)) return path;
    }
    return {};
}

inline std::filesystem::path sibling_path(const wchar_t* name) {
    const auto sibling = executable().parent_path() / name;
    std::error_code error;
    if (sibling.is_absolute() && std::filesystem::is_regular_file(sibling, error)) return sibling;
    return {};
}

inline std::filesystem::path find(const wchar_t* name) {
    auto path = registered_path(name);
    if (!path.empty()) return path;
    return sibling_path(name);
}

inline std::wstring quote(std::wstring_view value) {
    std::wstring result(1, L'"');
    std::size_t slashes = 0;
    for (const wchar_t ch : value) {
        if (ch == L'\\') { ++slashes; continue; }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        result += ch;
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    result += L'"';
    return result;
}

namespace detail {
// Restore the failure code after freeing attributes and closing duplicate handles.
struct LastError {
    DWORD code{};
    bool failed() { code = GetLastError(); return false; }
    ~LastError() { if (code) SetLastError(code); }
};
inline std::wstring command_line(const std::filesystem::path& application, std::span<const std::wstring> args) {
    auto command = quote(application.native());
    for (const auto& arg : args) {
        command += L' ';
        command += quote(arg);
    }
    return command;
}

inline bool start(const std::filesystem::path& application, std::wstring command,
                  std::span<HANDLE> inherited, STARTUPINFOEXW& startup, DWORD flags,
                  PROCESS_INFORMATION& process, const wchar_t* directory = nullptr, LPWCH environment = nullptr,
                  HANDLE job = nullptr) {
    if (!application.is_absolute()) { SetLastError(ERROR_BAD_PATHNAME); return false; }
    LastError error;
    startup.StartupInfo.cb = sizeof(STARTUPINFOW);
    std::unique_ptr<std::byte[]> attributes;
    const DWORD attributeCount = static_cast<DWORD>(!inherited.empty()) + static_cast<DWORD>(job != nullptr);
    if (attributeCount) {
        SIZE_T bytes{};
        InitializeProcThreadAttributeList(nullptr,attributeCount,0,&bytes);
        if (!bytes) return false;
        attributes = std::make_unique<std::byte[]>(bytes);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.get());
        if (!InitializeProcThreadAttributeList(startup.lpAttributeList,attributeCount,0,&bytes)) return false;
        startup.StartupInfo.cb = sizeof(startup);
    }
    struct AttributeList {
        LPPROC_THREAD_ATTRIBUTE_LIST value;
        ~AttributeList() { if (value) DeleteProcThreadAttributeList(value); }
    } cleanup{startup.lpAttributeList};
    if (!inherited.empty()) {
        if (!UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherited.data(),inherited.size_bytes(),nullptr,nullptr)) return error.failed();
    }
    if (job && !UpdateProcThreadAttribute(startup.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,
        &job,sizeof(job),nullptr,nullptr)) return error.failed();
    if (attributeCount) flags |= EXTENDED_STARTUPINFO_PRESENT;
    if (!CreateProcessW(application.c_str(),command.data(),nullptr,nullptr,!inherited.empty(),
                          flags,environment,directory,&startup.StartupInfo,&process)) return error.failed();
    return true;
}
} // namespace detail

inline bool launch_process_command(const std::filesystem::path& application, std::wstring command,
                                   PROCESS_INFORMATION& process, DWORD flags, std::span<HANDLE> inherited,
                                   HANDLE job = nullptr) {
    STARTUPINFOEXW startup{};
    return detail::start(application,std::move(command),inherited,startup,flags,process,nullptr,nullptr,job);
}

inline bool launch_process(const std::filesystem::path& application, std::span<const std::wstring> args,
                           PROCESS_INFORMATION& process, DWORD flags = 0, HANDLE inherited = nullptr,
                           HANDLE job = nullptr) {
    return launch_process_command(application,detail::command_line(application,args),process,flags,
                                  {&inherited,inherited ? 1u : 0u},job);
}

inline bool launch(const std::filesystem::path& application, std::span<const std::wstring> args,
                   HANDLE inherited = nullptr, HANDLE* startedProcess = nullptr, DWORD flags = 0,
                   HANDLE job = nullptr) {
    PROCESS_INFORMATION process{};
    if (!launch_process(application,args,process,flags,inherited,job)) return false;
    CloseHandle(process.hThread);
    if (startedProcess) *startedProcess = process.hProcess;
    else CloseHandle(process.hProcess);
    return true;
}

// The caller owns the three inheritable handles. Only those handles cross the process boundary.
// For tools that already provide Windows-encoded command lines, including argv[0].
inline bool launch_cli_command(const std::filesystem::path& application, std::wstring command,
                               HANDLE input, HANDLE output, HANDLE error, PROCESS_INFORMATION& process,
                               DWORD flags, const wchar_t* directory, LPWCH environment = nullptr) {
    STARTUPINFOEXW startup{};
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input;
    startup.StartupInfo.hStdOutput = output;
    startup.StartupInfo.hStdError = error;
    HANDLE handles[]{input,output,error};
    size_t count = 1;
    if (output != input) handles[count++] = output;
    if (error != input && error != output) handles[count++] = error;
    if (environment) flags |= CREATE_UNICODE_ENVIRONMENT;
    return detail::start(application,std::move(command),{handles,count},startup,flags,process,directory,environment);
}

inline bool launch_cli(const std::filesystem::path& application, std::span<const std::wstring> args,
                       HANDLE input, HANDLE output, HANDLE error, PROCESS_INFORMATION& process,
                       DWORD flags, const wchar_t* directory = nullptr) {
    return launch_cli_command(application,detail::command_line(application,args),input,output,error,process,flags,directory);
}

inline bool launch_cli(const std::filesystem::path& application, std::span<const std::wstring> args,
                       HANDLE input, HANDLE output, HANDLE error, HANDLE& process, DWORD flags = CREATE_NO_WINDOW) {
    PROCESS_INFORMATION child{};
    if (!launch_cli(application,args,input,output,error,child,flags)) return false;
    CloseHandle(child.hThread);
    process = child.hProcess;
    return true;
}

// Pass streams directly, including binary pipes. Do not change inheritance on the parent's handles.
inline bool forward_cli(const std::filesystem::path& application, std::span<const std::wstring> args, DWORD& status) {
    detail::LastError failure;
    HANDLE child{};
    {
        using Handle = std::unique_ptr<void,decltype(&CloseHandle)>;
        const auto duplicate = [](DWORD id) -> Handle {
            HANDLE copy{};
            const auto stream = GetStdHandle(id);
            if (stream && stream != INVALID_HANDLE_VALUE) {
                if (!DuplicateHandle(GetCurrentProcess(),stream,GetCurrentProcess(),&copy,0,TRUE,DUPLICATE_SAME_ACCESS))
                    return {nullptr,CloseHandle};
            } else {
                SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
                copy = CreateFileW(L"NUL",id == STD_INPUT_HANDLE ? GENERIC_READ : GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
                if (copy == INVALID_HANDLE_VALUE) copy = nullptr;
            }
            return {copy,CloseHandle};
        };
        auto in = duplicate(STD_INPUT_HANDLE);
        if (!in) return failure.failed();
        auto out = duplicate(STD_OUTPUT_HANDLE);
        if (!out) return failure.failed();
        auto err = duplicate(STD_ERROR_HANDLE);
        if (!err || !launch_cli(application,args,in.get(),out.get(),err.get(),child,
                GetConsoleCP() ? 0 : CREATE_NO_WINDOW)) return failure.failed();
    }
    std::unique_ptr<void,decltype(&CloseHandle)> process(child,CloseHandle);
    return WaitForSingleObject(child,INFINITE) == WAIT_OBJECT_0 && GetExitCodeProcess(child,&status);
}
}
