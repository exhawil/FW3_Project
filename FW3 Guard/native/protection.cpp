#include "protection.hpp"
#include "filter_policy.hpp"
#include "inspection_identity.hpp"
#include "https_inspection.hpp"
#include "loopback_proxy.hpp"
#include "proxy_journal.hpp"

#include <sddl.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <powrprof.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace fw3::guard {
namespace {

using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr DWORD actionTimeout = 12000;

// Network/power callbacks only signal an event. Rebuild pools on the proxy
// thread, keeping existing sessions alive until their requests finish.
class NetworkEvents {
    HANDLE ip{};
    HPOWERNOTIFY power{};
    static void CALLBACK address_changed(void* context, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE) {
        network_changed();
        SetEvent(context);
    }
    static ULONG CALLBACK resumed(void* context, ULONG event, void*) {
        if (event==PBT_APMRESUMEAUTOMATIC || event==PBT_APMRESUMESUSPEND) { network_changed(); SetEvent(context); }
        return ERROR_SUCCESS;
    }
public:
    explicit NetworkEvents(HANDLE refresh) {
        NotifyUnicastIpAddressChange(AF_UNSPEC,address_changed,refresh,FALSE,&ip);
        DEVICE_NOTIFY_SUBSCRIBE_PARAMETERS callback{resumed,refresh};
        PowerRegisterSuspendResumeNotification(DEVICE_NOTIFY_CALLBACK,&callback,&power);
    }
    ~NetworkEvents() {
        if (power) PowerUnregisterSuspendResumeNotification(power);
        if (ip) CancelMibChangeNotify2(ip);
    }
};

bool listener_alive(INTERNET_PORT port) {
    using Http=std::unique_ptr<void,decltype(&WinHttpCloseHandle)>;
    Http session(WinHttpOpen(nullptr,WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0),WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(),1000,1500,1500,1500)) return false;
    Http connection(WinHttpConnect(session.get(),L"127.0.0.1",port,0),WinHttpCloseHandle);
    if (!connection) return false;
    Http request(WinHttpOpenRequest(connection.get(),L"GET",L"/fw3guard.health",nullptr,nullptr,nullptr,
                                    WINHTTP_FLAG_REFRESH),WinHttpCloseHandle);
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    DWORD code{}, size=sizeof(code);
    return request && WinHttpSetOption(request.get(),WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)) &&
        WinHttpSendRequest(request.get(),nullptr,0,nullptr,0,0,0) && WinHttpReceiveResponse(request.get(),nullptr) &&
        WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&code,&size,nullptr) &&
        code==204;
}

struct Objects {
    std::wstring prefix;
    Handle makeMutex(std::wstring_view name) const {
        return Handle(CreateMutexW(nullptr, FALSE, (prefix + std::wstring(name)).c_str()), CloseHandle);
    }
    Handle makeEvent(std::wstring_view name) const {
        return Handle(CreateEventW(nullptr, TRUE, FALSE, (prefix + std::wstring(name)).c_str()), CloseHandle);
    }
    Handle openEvent(std::wstring_view name) const {
        return Handle(OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, (prefix + std::wstring(name)).c_str()),
                      CloseHandle);
    }
};

class MutexLock {
public:
    MutexLock(HANDLE mutex, DWORD timeout) : mutex_(mutex) {
        if (!mutex) return;
        const auto result = WaitForSingleObject(mutex, timeout);
        locked_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~MutexLock() { if (locked_) ReleaseMutex(mutex_); }
    MutexLock(const MutexLock&) = delete;
    MutexLock& operator=(const MutexLock&) = delete;
    explicit operator bool() const { return locked_; }
private:
    HANDLE mutex_;
    bool locked_ = false;
};

std::optional<Objects> process_objects() {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) return std::nullopt;
    const Handle token(rawToken, CloseHandle);
    DWORD bytes = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &bytes);
    if (!bytes) return std::nullopt;
    std::vector<std::byte> storage(bytes);
    if (!GetTokenInformation(token.get(), TokenUser, storage.data(), bytes, &bytes)) return std::nullopt;
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(storage.data())->User.Sid, &sid)) {
        return std::nullopt;
    }
    Objects objects{std::wstring(L"Global\\FW3.Guard.") + sid + L"."};
    LocalFree(sid);
    return objects;
}

std::filesystem::path journal_path() {
    const auto folder = guard_data_path();
    return folder.empty() ? std::filesystem::path{} : folder / L"proxy-recovery.bin";
}

bool recover(const std::filesystem::path& path) {
    if (path.empty()) return false;
    std::error_code error;
    const bool present = std::filesystem::exists(path, error);
    if (error) return false;
    if (!present) return true;
    const auto journal = read_proxy_journal(path);
    const auto current = read_windows_proxy();
    if (!journal || !current) return false;
    if (const auto restored = restore_guard_pac(*current, journal->installed, journal->previous)) {
        if (!write_windows_proxy(*restored)) return false;
        const auto after = read_windows_proxy();
        if (!after || is_guard_pac_revision(after->autoConfigUrl, journal->installed.autoConfigUrl)) return false;
    }
    std::filesystem::remove(path, error);
    return !error;
}

std::wstring quote_argument(std::wstring_view argument) {
    std::wstring quoted = L"\"";
    std::size_t slashes = 0;
    for (const auto c : argument) {
        if (c == L'\\') {
            ++slashes;
        } else {
            quoted.append(c == L'\"' ? slashes * 2 + 1 : slashes, L'\\');
            quoted.push_back(c);
            slashes = 0;
        }
    }
    quoted.append(slashes * 2, L'\\');
    quoted += L'\"';
    return quoted;
}

Handle start_child(std::wstring arguments) {
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) return Handle(nullptr, CloseHandle);
    path.resize(size);
    path = (std::filesystem::path(path).parent_path() / L"fw3guard.exe").wstring();
    auto command = quote_argument(path) + L" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &process)) return Handle(nullptr, CloseHandle);
    CloseHandle(process.hThread);
    return Handle(process.hProcess, CloseHandle);
}

FilterPolicy make_policy(const ProtectionSettings& settings) {
    std::vector<std::string> allowed;
    std::string_view hosts(settings.allowedHosts);
    while (!hosts.empty()) {
        const auto separator = hosts.find(',');
        auto host = hosts.substr(0, separator);
        const auto first = host.find_first_not_of(' ');
        if (first == host.npos) throw std::invalid_argument("Empty exception host");
        allowed.emplace_back(host.substr(first, host.find_last_not_of(' ') - first + 1));
        if (separator == hosts.npos) break;
        hosts.remove_prefix(separator + 1);
    }
    std::vector<PathRule> paths;
    if (!settings.inspectHost.empty() || !settings.pathPrefix.empty() || !settings.certificate.empty()) {
        if (settings.inspectHost.empty() || settings.certificate.size() != 40 ||
            !std::ranges::all_of(settings.certificate, [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            })) throw std::invalid_argument("Incomplete HTTPS inspection settings");
        if (settings.inspectHost == "*") {
            if (!settings.pathPrefix.empty()) throw std::invalid_argument("A path requires an exact HTTPS host");
        } else {
            paths.push_back({settings.inspectHost, settings.pathPrefix});
        }
    }
    return FilterPolicy(std::move(allowed), std::move(paths), true, {}, settings.inspectHost == "*");
}

std::wstring worker_arguments(const ProtectionSettings& settings) {
    std::wstring command = L"--worker";
    for (const auto* item : {&settings.allowedHosts, &settings.inspectHost, &settings.pathPrefix, &settings.certificate}) {
        if (item->size() > 4096 || !std::ranges::all_of(*item, [](unsigned char c) { return c >= 32 && c < 127; })) {
            throw std::invalid_argument("Invalid protection settings");
        }
        command += L" ";
        command += quote_argument(std::wstring(item->begin(), item->end()));
    }
    return command;
}

void run_filter_updates(HANDLE stop, HANDLE refresh, std::chrono::milliseconds wait) noexcept {
    using namespace std::chrono;
    try {
        while (WaitForSingleObject(stop, static_cast<DWORD>(wait.count())) == WAIT_TIMEOUT) {
            const auto freshFor = read_filter_cache().freshFor;
            if (freshFor > milliseconds::zero()) {
                wait = std::max(freshFor, milliseconds(1000));
            } else if (update_filter_cache(stop)) {
                SetEvent(refresh);
                wait = duration_cast<milliseconds>(hours(24));
            } else {
                wait = duration_cast<milliseconds>(hours(1));
            }
        }
    } catch (const std::exception&) {
        // A failed subscription update must not stop the existing protection.
    }
}

} // namespace

void notify_filter_cache() {
    if (const auto objects = process_objects()) {
        if (const auto refresh = objects->openEvent(L"filters-refresh")) SetEvent(refresh.get());
    }
}

ProtectionStatus protection_status() {
    const auto objects = process_objects();
    if (!objects) return ProtectionStatus::unavailable;
    const auto owner = objects->makeMutex(L"worker");
    if (!owner) return ProtectionStatus::unavailable;
    const MutexLock lock(owner.get(), 0);
    const auto path = journal_path();
    if (!lock) {
        const auto stop = objects->openEvent(L"stop");
        if (stop && WaitForSingleObject(stop.get(), 0) == WAIT_OBJECT_0) {
            std::error_code error;
            const bool pending = std::filesystem::exists(path, error);
            if (path.empty() || error) return ProtectionStatus::unavailable;
            return pending ? ProtectionStatus::recoveryRequired : ProtectionStatus::inactive;
        }
        const auto ready = objects->openEvent(L"ready");
        if (!ready || WaitForSingleObject(ready.get(), 0) != WAIT_OBJECT_0) return ProtectionStatus::unavailable;
        const auto journal = read_proxy_journal(path);
        const auto current = read_windows_proxy();
        if (!current) return ProtectionStatus::unavailable;
        if (!journal || !current->has_auto_config() || current->has_manual_proxy() ||
            !is_guard_pac_revision(current->autoConfigUrl, journal->installed.autoConfigUrl)) {
            return ProtectionStatus::recoveryRequired;
        }
        return ProtectionStatus::active;
    }
    std::error_code error;
    if (path.empty()) return ProtectionStatus::unavailable;
    const bool present = std::filesystem::exists(path, error);
    if (error) return ProtectionStatus::unavailable;
    return present ? ProtectionStatus::recoveryRequired : ProtectionStatus::inactive;
}

bool protection_certificate_is_trusted(const ProtectionSettings& settings) {
    if (settings.inspectHost == "*") {
        const InspectionCertificate root(settings.certificate);
        return inspection_authority_is_trusted(root.get());
    }
    return inspection_certificate_is_trusted(settings.certificate, settings.inspectHost);
}

ProtectionResult start_protection(const ProtectionSettings& settings) {
    const auto objects = process_objects();
    if (!objects) return ProtectionResult::startupFailed;
    const auto actions = objects->makeMutex(L"actions");
    const MutexLock action(actions.get(), actionTimeout);
    if (!action) return ProtectionResult::startupFailed;
    std::wstring arguments;
    try {
        (void)make_policy(settings);
        arguments = worker_arguments(settings);
    } catch (const std::invalid_argument&) {
        return ProtectionResult::invalidSettings;
    }
    const auto owner = objects->makeMutex(L"worker");
    if (!owner) return ProtectionResult::startupFailed;
    {
        const auto stopping = objects->openEvent(L"stop");
        const bool draining = stopping && WaitForSingleObject(stopping.get(), 0) == WAIT_OBJECT_0;
        const MutexLock lock(owner.get(), draining ? actionTimeout : 0);
        if (!lock) return draining ? ProtectionResult::startupFailed : ProtectionResult::active;
        const auto proxy = objects->makeMutex(L"proxy");
        const MutexLock settingsLock(proxy.get(), actionTimeout);
        if (!settingsLock) return ProtectionResult::recoveryFailed;
        if (!recover(journal_path())) return ProtectionResult::recoveryFailed;
        const auto current = read_windows_proxy();
        if (!current) return ProtectionResult::startupFailed;
        if (current->has_manual_proxy() || current->has_auto_config()) return ProtectionResult::proxyConflict;
    }
    if (!settings.certificate.empty() && !protection_certificate_is_trusted(settings)) return ProtectionResult::untrustedCertificate;
    const auto ready = objects->makeEvent(L"ready");
    const auto stop = objects->makeEvent(L"stop");
    if (!ready || !stop || !ResetEvent(ready.get()) || !ResetEvent(stop.get())) return ProtectionResult::startupFailed;
    const auto child = start_child(std::move(arguments));
    if (!child) return ProtectionResult::startupFailed;
    const HANDLE signals[]{ready.get(), child.get()};
    if (WaitForMultipleObjects(2, signals, FALSE, actionTimeout) == WAIT_OBJECT_0) return ProtectionResult::ok;
    SetEvent(stop.get());
    return ProtectionResult::startupFailed;
}

ProtectionResult stop_protection() {
    const auto objects = process_objects();
    if (!objects) return ProtectionResult::startupFailed;
    const auto actions = objects->makeMutex(L"actions");
    const MutexLock action(actions.get(), actionTimeout);
    if (!action) return ProtectionResult::startupFailed;
    if (const auto stop = objects->openEvent(L"stop"); stop && !SetEvent(stop.get())) return ProtectionResult::startupFailed;
    // PAC updates and recovery are serialized independently of draining client connections.
    const auto proxy = objects->makeMutex(L"proxy");
    const MutexLock lock(proxy.get(), actionTimeout);
    if (!lock || !recover(journal_path())) return ProtectionResult::recoveryFailed;
    return ProtectionResult::ok;
}

ProtectionResult run_protection_worker(const ProtectionSettings& settings) {
    const auto objects = process_objects();
    if (!objects) return ProtectionResult::startupFailed;
    const auto owner = objects->makeMutex(L"worker");
    const MutexLock lock(owner.get(), 0);
    if (!lock) return ProtectionResult::active;
    const auto ready = objects->openEvent(L"ready");
    const auto stop = objects->openEvent(L"stop");
    const auto monitorReady = objects->makeEvent(L"watch-ready");
    const auto refresh = objects->makeEvent(L"filters-refresh");
    const auto proxy = objects->makeMutex(L"proxy");
    const auto path = journal_path();
    if (!ready || !stop || !monitorReady || !refresh || !proxy || !ResetEvent(monitorReady.get()) || path.empty()) {
        return ProtectionResult::startupFailed;
    }
    const auto monitor = start_child(L"--watch " + std::to_wstring(GetCurrentProcessId()));
    if (!monitor) return ProtectionResult::startupFailed;
    const HANDLE signals[]{monitorReady.get(), monitor.get()};
    if (WaitForMultipleObjects(2, signals, FALSE, actionTimeout) != WAIT_OBJECT_0) {
        return ProtectionResult::startupFailed;
    }
    auto saved = read_filter_cache();
    const BlockHistorySession history;
    NetworkEvents networkEvents(refresh.get());
    std::optional<WindowsProxy> base;
    std::jthread updater;
    const auto signalStop = [handle = stop.get()](void*) { SetEvent(handle); };
    const std::unique_ptr<void, decltype(signalStop)> stopOnExit(stop.get(), signalStop);
    const bool ran = run_loopback_proxy(stop.get(), 0, make_policy(settings).with_downloaded(std::move(saved.rules)),
                                      settings.certificate, [&](auto port) {
        const MutexLock settingsLock(proxy.get(), actionTimeout);
        if (!settingsLock || WaitForSingleObject(stop.get(), 0) != WAIT_TIMEOUT) return false;
        const auto previous = read_windows_proxy();
        if (!previous || previous->has_manual_proxy() || previous->has_auto_config()) return false;
        const auto installed = with_guard_pac(*previous, L"http://127.0.0.1:" + std::to_wstring(port) + L"/fw3guard.pac");
        if (!save_proxy_journal(path, {*previous, installed}) || !write_windows_proxy(installed)) return false;
        base = installed;
        const auto current = read_windows_proxy();
        if (!current || current->autoConfigUrl != installed.autoConfigUrl || !current->has_auto_config()) return false;
        try {
            updater = std::jthread(run_filter_updates, stop.get(), refresh.get(), saved.freshFor);
        } catch (const std::system_error&) {
            return false;
        }
        return SetEvent(ready.get()) != FALSE;
    }, refresh.get(), [&] {
        const MutexLock settingsLock(proxy.get(), actionTimeout);
        if (!settingsLock || WaitForSingleObject(stop.get(), 0) != WAIT_TIMEOUT) return false;
        auto current = read_windows_proxy();
        if (!base || !current || !current->has_auto_config() || current->has_manual_proxy() ||
            !is_guard_pac_revision(current->autoConfigUrl, base->autoConfigUrl)) return false;
        current->autoConfigUrl = base->autoConfigUrl + L"?v=" + std::to_wstring(GetTickCount64());
        return write_windows_proxy(*current);
    });
    SetEvent(stop.get());
    {
        const MutexLock settingsLock(proxy.get(), actionTimeout);
        if (!settingsLock || !recover(path)) return ProtectionResult::recoveryFailed;
    }
    return ran ? ProtectionResult::ok : ProtectionResult::startupFailed;
}

ProtectionResult watch_protection(unsigned long workerPid) {
    const auto objects = process_objects();
    if (!objects) return ProtectionResult::startupFailed;
    const Handle worker(OpenProcess(SYNCHRONIZE, FALSE, workerPid), CloseHandle);
    const auto ready = objects->openEvent(L"watch-ready");
    const auto stop=objects->openEvent(L"stop");
    const auto started=objects->openEvent(L"ready");
    if (!worker || !ready || !stop || !started || !SetEvent(ready.get())) return ProtectionResult::startupFailed;
    unsigned failures=0;
    INTERNET_PORT port{};
    for (;;) {
        const auto signal=WaitForSingleObject(worker.get(),failures?5000:30000);
        if (signal==WAIT_OBJECT_0) break;
        if (signal!=WAIT_TIMEOUT) return ProtectionResult::startupFailed;
        if (WaitForSingleObject(stop.get(),0)!=WAIT_TIMEOUT || WaitForSingleObject(started.get(),0)!=WAIT_OBJECT_0)
            continue;
        if (!port) {
            const auto journal=read_proxy_journal(journal_path());
            if (!journal) continue;
            URL_COMPONENTS url{sizeof(URL_COMPONENTS)};
            url.dwHostNameLength=DWORD(-1);
            if (!WinHttpCrackUrl(journal->installed.autoConfigUrl.c_str(),0,0,&url) || !url.nPort ||
                !url.lpszHostName || std::wstring_view(url.lpszHostName,url.dwHostNameLength)!=L"127.0.0.1") continue;
            port=url.nPort;
        }
        if (listener_alive(port)) { failures=0; continue; }
        if (++failures<3) continue;
        const auto proxy=objects->makeMutex(L"proxy");
        const MutexLock settingsLock(proxy.get(),actionTimeout);
        if (!settingsLock) continue;
        if (WaitForSingleObject(worker.get(),0)==WAIT_OBJECT_0) break;
        if (WaitForSingleObject(stop.get(),0)!=WAIT_TIMEOUT) continue;
        SetEvent(stop.get());
        if (!recover(journal_path())) return ProtectionResult::recoveryFailed;
        return ProtectionResult::ok;
    }
    const auto owner = objects->makeMutex(L"worker");
    const MutexLock lock(owner.get(), 0);
    if (lock) {
        const auto proxy = objects->makeMutex(L"proxy");
        const MutexLock settingsLock(proxy.get(), actionTimeout);
        if (!settingsLock || !recover(journal_path())) return ProtectionResult::recoveryFailed;
    }
    return ProtectionResult::ok;
}

} // namespace fw3::guard
