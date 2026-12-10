#include "android_usb.hpp"
#include "transfer.hpp"
#include "wait_stop.hpp"

#include <shlobj.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <array>
#include <cwchar>
#include <memory>
#include <sstream>
#include <string_view>
#include <vector>

namespace fw3::transfer {
namespace {

fs::path local_app_data() {
    PWSTR path{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
    return path;
}

bool file_exists(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}

fs::path managed_android_tools() {
    return data_folder() / L"Android Tools/scrcpy-win64-v5.0.1";
}

bool managed_tools_complete(const fs::path& folder) {
    for (const auto file : {L"scrcpy.exe", L"scrcpy-server", L"adb.exe", L"AdbWinApi.dll", L"AdbWinUsbApi.dll",
                            L"SDL3.dll", L"avcodec-63.dll", L"avformat-63.dll", L"avutil-61.dll",
                            L"swresample-7.dll", L"libusb-1.0.dll"})
        if (!file_exists(folder / file)) return false;
    return true;
}

fs::path scrcpy_executable(const fs::path& local) {
    std::error_code error;
    const auto tools = local / L"Programs/FW3/Tools";
    const auto fixed = tools / L"scrcpy/scrcpy.exe";
    if (!local.empty() && file_exists(fixed)) return fixed;
    if (!local.empty()) {
        for (fs::directory_iterator next(tools, error), end; !error && next != end; next.increment(error)) {
            const auto folder = next->path();
            const auto candidate = folder / L"scrcpy.exe";
            if (folder.filename().native().starts_with(L"scrcpy-win") && file_exists(candidate)) return candidate;
        }
    }
    std::wstring directories(32768, L'\0');
    const auto length = GetEnvironmentVariableW(L"PATH", directories.data(), static_cast<DWORD>(directories.size()));
    if (!length || length >= directories.size()) return {};
    std::wstring_view remaining(directories.data(), length);
    while (!remaining.empty()) {
        const auto separator = remaining.find(L';');
        auto entry = remaining.substr(0, separator);
        if (entry.size() >= 2 && entry.front() == L'"' && entry.back() == L'"')
            entry = entry.substr(1, entry.size() - 2);
        const fs::path folder(entry);
        const auto candidate = folder / L"scrcpy.exe";
        if (folder.is_absolute() && file_exists(candidate)) return candidate;
        if (separator == remaining.npos) break;
        remaining.remove_prefix(separator + 1);
    }
    return {};
}

fs::path adb_executable(const fs::path& local, const fs::path& scrcpy, bool managed) {
    if (managed) return scrcpy.parent_path() / L"adb.exe";
    const auto sdk = local / L"Android/Sdk/platform-tools/adb.exe";
    if (!local.empty() && file_exists(sdk)) return sdk;
    const auto bundled = scrcpy.parent_path() / L"adb.exe";
    if (!scrcpy.empty() && file_exists(bundled)) return bundled;
    return {};
}

std::wstring endpoint(std::wstring_view value) {
    const auto first = value.find_first_not_of(L" \t\r\n");
    if (first == value.npos) return {};
    value = value.substr(first, value.find_last_not_of(L" \t\r\n") - first + 1);
    const auto split = value.rfind(L':');
    if (split == value.npos || !split) return {};
    const auto portText = value.substr(split + 1);
    if (portText.empty() || portText.size() > 5 || portText.find_first_not_of(L"0123456789") != value.npos) return {};
    const auto portNumber = std::wcstoul(std::wstring(portText).c_str(), nullptr, 10);
    if (!portNumber || portNumber > 65535) return {};
    auto host = value.substr(0, split);
    const bool ipv6 = host.size() > 2 && host.front() == L'[' && host.back() == L']';
    if (ipv6) host = host.substr(1, host.size() - 2);
    const int family = ipv6 ? AF_INET6 : AF_INET;
    IN6_ADDR address{};
    if (InetPtonW(family, std::wstring(host).c_str(), &address) != 1) return {};
    std::array<wchar_t, INET6_ADDRSTRLEN> normalized{};
    if (!InetNtopW(family, &address, normalized.data(), normalized.size())) return {};
    const auto ip = std::wstring(normalized.data());
    return (ipv6 ? L"[" + ip + L"]" : ip) + L":" + std::to_wstring(portNumber);
}

struct HandleCloser { void operator()(HANDLE handle) const noexcept { CloseHandle(handle); } };
using Handle = std::unique_ptr<void, HandleCloser>;

std::string adb_command(const fs::path& adb, const std::wstring& args, std::stop_token stop,
                        std::wstring_view code = {}) {
    const StopEvent cancelled(stop);
    if (!cancelled) throw Error{L"ADB 취소 이벤트를 만들 수 없습니다."};
    if (stop.stop_requested()) throw Error{L"ADB 연결을 취소했습니다."};
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read{}, write{};
    if (!CreatePipe(&read, &write, &inherit, 0)) throw Error{L"ADB 출력을 열 수 없습니다."};
    Handle output(read), childOutput(write);
    if (!CreatePipe(&read, &write, &inherit, 0)) throw Error{L"ADB 입력을 열 수 없습니다."};
    Handle childInput(read), input(write);
    if (!SetHandleInformation(output.get(), HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(input.get(), HANDLE_FLAG_INHERIT, 0))
        throw Error{L"ADB 입출력 핸들을 설정할 수 없습니다."};
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> storage(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) throw Error{L"ADB 실행을 준비할 수 없습니다."};
    struct Attributes {
        LPPROC_THREAD_ATTRIBUTE_LIST value;
        ~Attributes() { DeleteProcThreadAttributeList(value); }
    } release{attributes};
    HANDLE inherited[]{childInput.get(), childOutput.get()};
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                   sizeof(inherited), nullptr, nullptr))
        throw Error{L"ADB 실행을 준비할 수 없습니다."};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childInput.get();
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = childOutput.get();
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    auto command = L"\"" + adb.native() + L"\" " + args;
    const auto working = adb.parent_path();
    if (!CreateProcessW(adb.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                        nullptr, working.c_str(), &startup.StartupInfo, &process))
        throw Error{L"ADB를 실행할 수 없습니다."};
    Handle running(process.hProcess);
    CloseHandle(process.hThread);
    struct ReapCommand {
        HANDLE process;
        ~ReapCommand() {
            if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT && TerminateProcess(process, ERROR_CANCELLED))
                WaitForSingleObject(process, 1000);
        }
    } reap{running.get()};
    childInput.reset();
    childOutput.reset();
    if (!code.empty()) {
        std::array<char, 7> line;
        std::ranges::transform(code, line.begin(), [](wchar_t digit) { return static_cast<char>(digit); });
        line.back() = '\n';
        DWORD written{};
        const auto length = static_cast<DWORD>(line.size());
        const bool sent = WriteFile(input.get(), line.data(), length, &written, nullptr) && written == length;
        SecureZeroMemory(line.data(), line.size());
        if (!sent) throw Error{L"ADB에 페어링 코드를 전달하지 못했습니다."};
    }
    input.reset();
    const auto deadline = GetTickCount64() + (code.empty() ? 5000 : 20000);
    std::string result;
    std::array<char, 2048> buffer{};
    const HANDLE events[]{cancelled.get(), running.get()};
    const auto checkActive = [&](bool exited) {
        if (stop.stop_requested()) throw Error{L"ADB 연결을 취소했습니다."};
        if (!exited && GetTickCount64() >= deadline)
            throw Error{L"ADB 응답 시간이 초과됐습니다. 폰의 무선 디버깅 상태와 주소를 확인하세요."};
    };
    for (;;) {
        const DWORD status = WaitForMultipleObjects(2, events, FALSE, 20);
        if (status == WAIT_FAILED)
            throw Error{L"ADB 명령의 종료 상태를 확인할 수 없습니다."};
        const bool exited = status == WAIT_OBJECT_0 + 1;
        checkActive(exited);
        DWORD available{}, count{};
        while (PeekNamedPipe(output.get(), nullptr, 0, nullptr, &available, nullptr) && available) {
            checkActive(exited);
            if (!ReadFile(output.get(), buffer.data(), std::min(available, static_cast<DWORD>(buffer.size())), &count, nullptr) || !count)
                break;
            if (count > 65536 - result.size()) throw Error{L"ADB 응답이 너무 깁니다."};
            result.append(buffer.data(), count);
        }
        if (exited) break;
    }
    DWORD exitCode{};
    if (!GetExitCodeProcess(running.get(), &exitCode) || exitCode != 0)
        throw Error{L"ADB 명령에 실패했습니다. 무선 디버깅 상태와 주소를 확인하세요."};
    return result;
}

std::vector<wchar_t> child_environment(const fs::path& sdkAdb) {
    if (!file_exists(sdkAdb)) return {};
    const std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> environment(
        GetEnvironmentStringsW(), FreeEnvironmentStringsW);
    if (!environment) return {};
    const std::wstring override = L"ADB=" + sdkAdb.native();
    std::vector<std::wstring_view> entries{override};
    for (auto value = environment.get(); *value; value += std::wcslen(value) + 1) {
        if (_wcsnicmp(value, L"ADB=", 4) != 0) entries.emplace_back(value);
    }
    std::ranges::sort(entries, [](auto first, auto second) {
        return CompareStringOrdinal(first.data(), static_cast<int>(first.size()), second.data(),
            static_cast<int>(second.size()), TRUE) == CSTR_LESS_THAN;
    });
    std::vector<wchar_t> block;
    for (const auto entry : entries) {
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

}

bool managed_android_tools_available() {
    return managed_tools_complete(managed_android_tools());
}

bool android_tools_available() {
    return managed_android_tools_available() || !scrcpy_executable(local_app_data()).empty();
}

bool android_pairing_available() {
    if (managed_android_tools_available()) return true;
    const auto local = local_app_data();
    const auto scrcpy = scrcpy_executable(local);
    return !scrcpy.empty() && !adb_executable(local, scrcpy, false).empty();
}

AndroidPairingResult pair_android_wifi(std::wstring_view address, std::wstring_view code,
                                       std::wstring_view connection, std::stop_token stop) {
    AndroidPairingResult result{code.empty()};
    try {
        const auto pairedAddress = endpoint(address);
        auto target = endpoint(connection);
        if ((!code.empty() && pairedAddress.empty()) || (!connection.empty() && target.empty()))
            throw Error{L"폰에 표시된 IP 주소와 포트를 입력하세요."};
        if (code.empty() && target.empty()) throw Error{L"무선 디버깅 화면의 연결 주소를 입력하세요."};
        if (!code.empty() && (code.size() != 6 || code.find_first_not_of(L"0123456789") != code.npos))
            throw Error{L"페어링 코드 6자리를 입력하세요."};
        if (!target.empty() && target == pairedAddress)
            throw Error{L"연결 주소에는 페어링 팝업이 아닌 무선 디버깅 메인 화면의 포트를 입력하세요."};
        const auto local = local_app_data();
        const bool managed = managed_android_tools_available();
        const auto scrcpy = managed ? managed_android_tools() / L"scrcpy.exe" : scrcpy_executable(local);
        const auto adb = adb_executable(local, scrcpy, managed);
        if (adb.empty()) throw Error{L"먼저 안드로이드 연결 도구를 설치하세요."};

        std::string guid;
        if (!code.empty()) {
            const auto output = adb_command(adb, L"pair " + pairedAddress, stop, code);
            if (output.find("Successfully paired to ") == output.npos)
                throw Error{L"페어링에 실패했습니다. 폰에서 새 페어링 코드를 열고 주소와 코드를 확인하세요."};
            result.paired = true;
            if (const auto start = output.find("[guid="); start != output.npos) {
                const auto end = output.find(']', start + 6);
                if (end != output.npos) guid = output.substr(start + 6, end - start - 6);
            }
        }
        const StopEvent cancelled(stop);
        if (!cancelled) throw Error{L"ADB 취소 이벤트를 만들 수 없습니다."};
        const auto wait = [&](DWORD milliseconds) {
            if (WaitForSingleObject(cancelled.get(), milliseconds) == WAIT_OBJECT_0)
                throw Error{L"ADB 연결을 취소했습니다."};
        };
        const auto pairHost = pairedAddress.substr(0, pairedAddress.rfind(L':'));
        const auto connectTarget = [&](const std::wstring& candidate) {
            const auto output = adb_command(adb, L"connect " + candidate, stop);
            const auto name = utf8(candidate);
            if (output.find("connected to " + name) == output.npos) return false;
            for (int attempt = 0; attempt < 4 && !stop.stop_requested(); ++attempt) {
                std::istringstream devices(adb_command(adb, L"devices", stop));
                for (std::string line; std::getline(devices, line);) {
                    std::istringstream fields(line);
                    std::string serial, state;
                    if (fields >> serial >> state && serial == name && state == "device") return true;
                }
                if (attempt != 3) wait(150);
            }
            return false;
        };
        if (!target.empty()) {
            if (connectTarget(target)) result.serial = std::move(target);
            else result.error = L"ADB에 연결하지 못했습니다. 무선 디버깅 메인 화면의 주소를 확인하세요.";
            return result;
        }
        for (int attempt = 0; attempt < 9 && !stop.stop_requested(); ++attempt) {
            std::istringstream services(adb_command(adb, L"mdns services", stop));
            std::wstring found;
            for (std::string line; std::getline(services, line);) {
                std::istringstream fields(line);
                std::string instance, type, location;
                if (!(fields >> instance >> type >> location) || (type != "_adb-tls-connect._tcp" && type != "_adb-tls-connect._tcp.")) continue;
                auto candidate = endpoint(wide(location));
                if (candidate.empty() || candidate.substr(0, candidate.rfind(L':')) != pairHost ||
                    (!guid.empty() && instance != guid)) continue;
                if (!found.empty() && found != candidate) { found.clear(); break; }
                found = std::move(candidate);
            }
            if (!found.empty() && connectTarget(found)) {
                result.serial = std::move(found);
                return result;
            }
            if (attempt != 8) wait(350);
        }
        result.error = L"페어링했습니다. 무선 디버깅 메인 화면의 연결 주소를 입력해 주세요.";
    } catch (const Error& failure) {
        result.error = failure.message;
    }
    return result;
}

HANDLE install_android_tools() {
    std::wstring module(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!length || length >= module.size()) throw Error{L"FW3 Transfer 설치 폴더를 찾을 수 없습니다."};
    module.resize(length);
    const auto script = fs::path(module).parent_path() / L"Install-AndroidTools.ps1";
    if (!file_exists(script)) throw Error{L"Android 도구 설치 스크립트가 없습니다. FW3 Transfer를 업데이트하세요."};

    std::array<wchar_t, MAX_PATH> system{};
    const auto systemLength = GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
    if (!systemLength || systemLength >= system.size()) throw Error{L"Windows PowerShell을 찾을 수 없습니다."};
    const auto powershell = fs::path(system.data()) / L"WindowsPowerShell/v1.0/powershell.exe";
    auto command = L"\"" + powershell.native() +
        L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File \"" + script.native() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const auto working = script.parent_path();
    if (!CreateProcessW(powershell.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, working.c_str(), &startup, &process))
        throw Error{L"Android 도구 설치를 시작할 수 없습니다. (" + std::to_wstring(GetLastError()) + L")"};
    CloseHandle(process.hThread);
    return process.hProcess;
}

HANDLE launch_android_display(bool console, AndroidDisplay display, HWND owner, unsigned dpi, std::wstring_view serial) {
    const auto local = local_app_data();
    const auto managed = managed_android_tools();
    const bool useManaged = managed_tools_complete(managed);
    const auto executable = useManaged ? managed / L"scrcpy.exe" : scrcpy_executable(local);
    if (executable.empty())
        throw Error{L"안드로이드 화면 연결 도구가 없습니다. FW3 Transfer 설치 폴더의 Install-AndroidTools.ps1을 PowerShell에서 실행하세요."};
    const auto adb = adb_executable(local, executable, useManaged);
    auto environment = child_environment(adb);
    auto command = L"\"" + executable.native() + L"\" --video-codec=h264 --max-fps=60 --no-audio"
        L" --keyboard=uhid --shortcut-mod=lalt --no-clipboard-autosync";
    const bool wireless = display == AndroidDisplay::wifiVirtual;
    if (wireless && !serial.empty()) {
        const auto selected = endpoint(serial);
        if (selected.empty()) throw Error{L"올바른 무선 ADB 연결 주소가 아닙니다."};
        command += L" --serial=" + selected;
    } else command += wireless ? L" --select-tcpip" : L" --select-usb";
    if (display != AndroidDisplay::usbMirror) {
        POINT cursor{};
        GetCursorPos(&cursor);
        const auto monitor = owner && IsWindowVisible(owner) ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
            : MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (!GetMonitorInfoW(monitor, &info) || !EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) ||
            !mode.dmPelsWidth || !mode.dmPelsHeight)
            throw Error{L"PC 모니터의 해상도를 확인할 수 없습니다."};
        command += L" --new-display=" + std::to_wstring(mode.dmPelsWidth) + L"x" + std::to_wstring(mode.dmPelsHeight) +
            L"/" + std::to_wstring(dpi) + L" --display-ime-policy=local --keep-active --start-app=com.android.settings";
        command += wireless ? L" --window-title=\"FW3 Transfer - Android Wi-Fi Virtual Display\""
                            : L" --window-title=\"FW3 Transfer - Android USB Virtual Display\"";
    } else {
        command += L" --window-title=\"FW3 Transfer - Android USB\"";
    }
    // Inherit the caller's console only for the CLI. SDL opens the viewer in either mode.
    DWORD flags = console ? 0 : CREATE_NO_WINDOW;
    if (!environment.empty()) flags |= CREATE_UNICODE_ENVIRONMENT;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const auto working = executable.parent_path();
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, flags,
                        environment.empty() ? nullptr : environment.data(), working.c_str(), &startup, &process)) {
        const auto error = GetLastError();
        throw Error{L"USB 화면 창을 열 수 없습니다. (" + std::to_wstring(error) + L")"};
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

void stop_android_displays(std::span<const HANDLE> processes) noexcept {
    for (const auto process : processes) {
        if (!process || WaitForSingleObject(process, 0) != WAIT_TIMEOUT) continue;
        const auto pid = GetProcessId(process);
        if (!pid) continue;
        EnumWindows([](HWND candidate, LPARAM target) -> BOOL {
            DWORD owner{};
            GetWindowThreadProcessId(candidate, &owner);
            if (owner == static_cast<DWORD>(target)) PostMessageW(candidate, WM_CLOSE, 0, 0);
            return TRUE;
        }, pid);
    }
    const auto wait = [processes](DWORD timeout) {
        const auto deadline = GetTickCount64() + timeout;
        for (const auto process : processes) {
            if (!process) continue;
            const auto now = GetTickCount64();
            if (now >= deadline) break;
            WaitForSingleObject(process, static_cast<DWORD>(deadline - now));
        }
    };
    wait(1500);
    for (const auto process : processes)
        if (process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT) TerminateProcess(process, ERROR_CANCELLED);
    wait(1000);
}

}
