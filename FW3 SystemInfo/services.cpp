#include "inventory.hpp"
#include "service_advice.hpp"

#include <shlobj.h>
#include <shlwapi.h>
#include <winsvc.h>
#include <sfc.h>
#include <winver.h>
#include <algorithm>
#include <array>
#include <map>

namespace sysinfo {
namespace {

class Service {
public:
    explicit Service(SC_HANDLE handle) : handle_(handle) {}
    ~Service() { if (handle_) CloseServiceHandle(handle_); }
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;
    explicit operator bool() const { return handle_ != nullptr; }
    SC_HANDLE get() const { return handle_; }
private:
    SC_HANDLE handle_;
};

Service manager(DWORD access) {
    auto scm = OpenSCManagerW(nullptr, nullptr, access);
    if (!scm) win_fail(L"Open Service Control Manager");
    return Service(scm);
}

std::vector<BYTE> config(SC_HANDLE service) {
    DWORD size = 0;
    if (!QueryServiceConfigW(service, nullptr, 0, &size) && GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        win_fail(L"Read service configuration");
    std::vector<BYTE> data(size);
    if (!QueryServiceConfigW(service, reinterpret_cast<QUERY_SERVICE_CONFIGW*>(data.data()), size, &size))
        win_fail(L"Read service configuration");
    return data;
}

std::vector<BYTE> config2(SC_HANDLE service, DWORD level) {
    DWORD needed = 0;
    if (!QueryServiceConfig2W(service, level, nullptr, 0, &needed) && GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        win_fail(L"Read extended service configuration");
    std::vector<BYTE> buffer(needed);
    if (!QueryServiceConfig2W(service, level, buffer.data(), needed, &needed))
        win_fail(L"Read extended service configuration");
    return buffer;
}

const QUERY_SERVICE_CONFIGW& get_config(const std::vector<BYTE>& buffer) {
    return *reinterpret_cast<const QUERY_SERVICE_CONFIGW*>(buffer.data());
}

bool delayed_start(SC_HANDLE service) {
    const auto bytes = config2(service, SERVICE_CONFIG_DELAYED_AUTO_START_INFO);
    return reinterpret_cast<const SERVICE_DELAYED_AUTO_START_INFO*>(bytes.data())->fDelayedAutostart != FALSE;
}

SERVICE_STATUS_PROCESS status_of(SC_HANDLE service) {
    SERVICE_STATUS_PROCESS status{};
    DWORD size = 0;
    if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE*>(&status), sizeof status, &size))
        win_fail(L"Query service status");
    return status;
}

Text start_name(DWORD start) {
    switch (start) {
    case SERVICE_AUTO_START: return L"automatic";
    case SERVICE_DEMAND_START: return L"manual";
    case SERVICE_DISABLED: return L"disabled";
    case SERVICE_BOOT_START: return L"boot driver";
    case SERVICE_SYSTEM_START: return L"system driver";
    default: return L"unknown";
    }
}

Text state_name(DWORD state) {
    switch (state) {
    case SERVICE_STOPPED: return L"stopped";
    case SERVICE_START_PENDING: return L"starting";
    case SERVICE_STOP_PENDING: return L"stopping";
    case SERVICE_RUNNING: return L"running";
    case SERVICE_CONTINUE_PENDING: return L"resuming";
    case SERVICE_PAUSE_PENDING: return L"pausing";
    case SERVICE_PAUSED: return L"paused";
    default: return L"unknown";
    }
}

Target service_command_target(View command) {
    auto target = check_command(command);
    if (target.health == Health::missing && command.find(L'%') != View::npos)
        target.health = Health::unknown;
    return target;
}

Target hosted_dll(const Id& id, Target executable) {
    static const auto svchost = [] {
        wchar_t path[MAX_PATH]{};
        const auto length = GetSystemDirectoryW(path, static_cast<UINT>(std::size(path)));
        return length && length < std::size(path) ? Text(path, length) + L"\\svchost.exe" : Text{};
    }();
    if (svchost.empty() || !equal(executable.path, svchost) || executable.health != Health::present)
        return executable;
    const Text key = L"SYSTEM\\CurrentControlSet\\Services\\" + id.name + L"\\Parameters";
    wchar_t dll[MAX_PATH]{};
    DWORD bytes = sizeof dll;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"ServiceDll",
                     RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                     nullptr, dll, &bytes) != ERROR_SUCCESS)
        return {std::move(executable.path), Health::unknown};
    auto target = check_path(dll);
    const auto percent = View(dll).find(L'%');
    if (percent != View::npos && target.health == Health::missing) {
        const auto rest = View(dll).substr(percent);
        constexpr View root = L"%SystemRoot%";
        if (!equal(rest.substr(0, root.size()), root) || rest.find(L'%', root.size()) != View::npos)
            target.health = Health::unknown;
    }
    return target;
}

ServiceGroup classify_service(const Target& target) {
    if (target.health != Health::present) return ServiceGroup::other;
    if (SfcIsFileProtected(nullptr, target.path.c_str())) return ServiceGroup::os;
    DWORD unused = 0;
    const auto size = GetFileVersionInfoSizeW(target.path.c_str(), &unused);
    if (!size || size > 1024 * 1024) return ServiceGroup::other;
    std::vector<BYTE> version(size);
    if (!GetFileVersionInfoW(target.path.c_str(), 0, size, version.data())) return ServiceGroup::other;
    struct Translation { WORD language, codepage; };
    Translation* languages = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(version.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&languages), &bytes))
        return ServiceGroup::other;
    for (UINT i = 0; i < bytes / sizeof(Translation); ++i) {
        wchar_t field[64]{};
        swprintf_s(field, L"\\StringFileInfo\\%04x%04x\\CompanyName",
                   static_cast<unsigned>(languages[i].language), static_cast<unsigned>(languages[i].codepage));
        wchar_t* company = nullptr;
        UINT length = 0;
        if (VerQueryValueW(version.data(), field, reinterpret_cast<void**>(&company), &length) && length &&
            (equal(company, L"Microsoft Corporation") || equal(company, L"Microsoft")))
            return ServiceGroup::microsoft;
    }
    return ServiceGroup::other;
}

using ServiceGroups = std::map<Text, ServiceGroup, OrdinalLess>;

Entry service_entry(const Id& id, SC_HANDLE service, const QUERY_SERVICE_CONFIGW& cfg,
                    const SERVICE_STATUS_PROCESS& status, ServiceGroups* groups = nullptr) {
    const auto trigger = cfg.dwStartType == SERVICE_AUTO_START && delayed_start(service)
        ? L"automatic (delayed)" : start_name(cfg.dwStartType);
    const Text command = cfg.lpBinaryPathName;
    auto target = hosted_dll(id, service_command_target(command));
    auto group = ServiceGroup::other;
    if (target.health == Health::present) {
        if (!groups) group = classify_service(target);
        else {
            const auto [cached, inserted] = groups->try_emplace(target.path, ServiceGroup::other);
            if (inserted) cached->second = classify_service(target);
            group = cached->second;
        }
    }
    return {id, cfg.lpDisplayName, command, trigger, state_name(status.dwCurrentState),
            std::move(target), status.dwProcessId, {}, cfg.dwServiceType == SERVICE_WIN32_OWN_PROCESS, group};
}

Text registered_description(SC_HANDLE service) {
    try {
        const auto data = config2(service, SERVICE_CONFIG_DESCRIPTION);
        const auto* description = reinterpret_cast<const SERVICE_DESCRIPTIONW*>(data.data())->lpDescription;
        if (!description) return {};
        const Text text(description);
        if (!text.starts_with(L"@")) return text;

        const auto resource = expand(text);
        const auto comma = resource.rfind(L',');
        if (comma == Text::npos) return {};
        const auto file = resource.substr(1, comma - 1);
        static const Text windows = known_folder(FOLDERID_Windows) + L"\\";
        if (!equal(View(file).substr(0, windows.size()), windows) ||
            local_file_health(fs::path(file)) != Health::present) return {};
        wchar_t buffer[2048]{};
        if (SUCCEEDED(SHLoadIndirectString(resource.c_str(), buffer, static_cast<UINT>(std::size(buffer)), nullptr)))
            return Text(buffer);
    } catch (const Failure&) {}
    return {};
}

ServiceDetails describe_service(View name, SC_HANDLE service, const SERVICE_STATUS_PROCESS& status) {
    return {service ? registered_description(service) : Text{}, service_advice(name, status.dwServiceType),
            (status.dwControlsAccepted & SERVICE_ACCEPT_STOP) != 0, {}, false};
}

std::optional<DWORD> active_dependents(SC_HANDLE service) {
    if (!service) return {};
    DWORD bytes = 0, count = 0;
    if (EnumDependentServicesW(service, SERVICE_ACTIVE, nullptr, 0, &bytes, &count)) return count;
    if (GetLastError() != ERROR_MORE_DATA || !bytes) return {};
    std::vector<BYTE> buffer(bytes);
    if (!EnumDependentServicesW(service, SERVICE_ACTIVE, reinterpret_cast<ENUM_SERVICE_STATUSW*>(buffer.data()),
                                 static_cast<DWORD>(buffer.size()), &bytes, &count)) return {};
    return count;
}

Entry inspect_service(const Id& id) {
    auto scm = manager(SC_MANAGER_CONNECT);
    Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
    if (!service) win_fail(L"Open service " + id.name);
    const auto data = config(service.get());
    return service_entry(id, service.get(), get_config(data), status_of(service.get()));
}

template<class Visit>
void visit_services(SC_HANDLE scm, DWORD types, const Visit& visit) {
    std::vector<BYTE> buffer(64 * 1024);
    DWORD cursor = 0;
    for (;;) {
        DWORD needed = 0, count = 0;
        const BOOL done = EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, types, SERVICE_STATE_ALL,
            buffer.data(), static_cast<DWORD>(buffer.size()), &needed, &count, &cursor, nullptr);
        const DWORD error = done ? ERROR_SUCCESS : GetLastError();
        if (!done && error != ERROR_MORE_DATA) win_fail(L"Enumerate Windows services", error);
        const auto services = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
        for (DWORD index = 0; index < count; ++index) visit(services[index]);
        if (done) break;
        if (!count) {
            if (needed <= buffer.size() || needed > 256 * 1024) fail(L"Service enumeration did not advance.");
            buffer.resize(needed);
        }
    }
}

void enumerate_services(Inventory& inventory, bool include_all, bool include_details) {
    auto scm = manager(SC_MANAGER_ENUMERATE_SERVICE | SC_MANAGER_CONNECT);
    ServiceGroups groups;
    std::map<Text, DWORD, OrdinalLess> dependents;
    bool complete = true;
    visit_services(scm.get(), SERVICE_WIN32, [&](const auto& item) {
        Id id{Source::service, item.lpServiceName};
        const auto& status = item.ServiceStatusProcess;
        try {
            Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_QUERY_CONFIG));
            if (!service) win_fail(L"Open service");
            const auto data = config(service.get());
            const auto& cfg = get_config(data);
            if (include_details && status.dwCurrentState != SERVICE_STOPPED && cfg.lpDependencies) {
                for (const wchar_t* name = cfg.lpDependencies; *name; name += wcslen(name) + 1)
                    if (*name != SC_GROUP_IDENTIFIERW) ++dependents[name];
            }
            if (include_all || cfg.dwStartType == SERVICE_AUTO_START) {
                auto entry = service_entry(id, service.get(), cfg, status, &groups);
                if (include_details) entry.service_details = describe_service(id.name, service.get(), status);
                inventory.entries.push_back(std::move(entry));
            }
        } catch (const Failure& problem) {
            if (status.dwCurrentState != SERVICE_STOPPED) complete = false;
            inventory.warnings.push_back(id_text(id) + L": " + problem.message);
            if (include_all) {
                Entry entry{id, item.lpDisplayName, {}, L"unknown", state_name(status.dwCurrentState), {},
                            status.dwProcessId, {}, false};
                if (include_details) entry.service_details = describe_service(id.name, nullptr, status);
                inventory.entries.push_back(std::move(entry));
            }
        }
    });
    if (include_details) {
        for (auto& entry : inventory.entries) {
            if (!entry.service_details) continue;
            const auto known = dependents.find(entry.id.name);
            entry.service_details->active_dependents = known != dependents.end() ? known->second : 0;
            entry.service_details->dependent_count_complete = complete;
        }
    }
}

void list_services(Source, Inventory& inventory) { enumerate_services(inventory, false, false); }

constexpr SECURITY_INFORMATION security_parts =
    OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;

void verify_removable_layout(const Text& name) {
    const Text path = L"SYSTEM\\CurrentControlSet\\Services\\" + name;
    HKEY raw = nullptr;
    auto err = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, &raw);
    if (err != ERROR_SUCCESS) win_fail(L"Check service restoration support", err);
    struct KeyGuard { HKEY key; ~KeyGuard() { RegCloseKey(key); } } key{raw};
    constexpr std::array allowed{L"Type", L"Start", L"ErrorControl", L"ImagePath", L"DisplayName",
                                 L"ObjectName", L"Description", L"DelayedAutoStart"};
    for (DWORD index = 0;; ++index) {
        wchar_t field[128]{};
        DWORD length = static_cast<DWORD>(std::size(field));
        err = RegEnumValueW(key.key, index, field, &length, nullptr, nullptr, nullptr, nullptr);
        if (err == ERROR_NO_MORE_ITEMS) break;
        if (err != ERROR_SUCCESS) win_fail(L"Check restorable service values", err);
        if (std::ranges::none_of(allowed, [&](const wchar_t* item) { return equal(field, item); }))
            fail(L"Service has additional settings that cannot be recreated: " + Text(field), ERROR_NOT_SUPPORTED);
    }
    for (DWORD index = 0;; ++index) {
        wchar_t field[128]{};
        DWORD length = static_cast<DWORD>(std::size(field));
        err = RegEnumKeyExW(key.key, index, field, &length, nullptr, nullptr, nullptr, nullptr);
        if (err == ERROR_NO_MORE_ITEMS) break;
        if (err != ERROR_SUCCESS) win_fail(L"Check restorable service subkeys", err);
        if (!equal(field, L"Security"))
            fail(L"Service has additional settings that cannot be recreated: " + Text(field), ERROR_NOT_SUPPORTED);
        HKEY security = nullptr;
        err = RegOpenKeyExW(key.key, L"Security", 0, KEY_READ, &security);
        if (err != ERROR_SUCCESS) win_fail(L"Inspect persisted service security", err);
        const KeyGuard security_key{security};
        DWORD subkeys = 0, values = 0;
        err = RegQueryInfoKeyW(security, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values,
                              nullptr, nullptr, nullptr, nullptr);
        if (err != ERROR_SUCCESS) win_fail(L"Inspect persisted service security", err);
        if (subkeys || values != 1) fail(L"Unsupported service security layout.", ERROR_NOT_SUPPORTED);
        DWORD bytes = 0;
        err = RegGetValueW(security, nullptr, L"Security", RRF_RT_REG_BINARY, nullptr, nullptr, &bytes);
        if (err != ERROR_SUCCESS || bytes < SECURITY_DESCRIPTOR_MIN_LENGTH || bytes > 65536)
            fail(L"Unsupported service security descriptor.", ERROR_NOT_SUPPORTED);
        std::vector<BYTE> descriptor(bytes);
        err = RegGetValueW(security, nullptr, L"Security", RRF_RT_REG_BINARY, nullptr, descriptor.data(), &bytes);
        SECURITY_DESCRIPTOR_CONTROL control{};
        DWORD revision = 0;
        if (err != ERROR_SUCCESS || !IsValidSecurityDescriptor(descriptor.data()) ||
            !GetSecurityDescriptorControl(descriptor.data(), &control, &revision) || (control & SE_SACL_PRESENT))
            fail(L"Service audit settings cannot be recreated.", ERROR_NOT_SUPPORTED);
    }
}

Text service_security(SC_HANDLE service) {
    DWORD bytes = 0;
    if (!QueryServiceObjectSecurity(service, security_parts, nullptr, 0, &bytes) &&
        GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        win_fail(L"Read service security");
    std::vector<BYTE> security(bytes);
    if (!QueryServiceObjectSecurity(service, security_parts, security.data(), bytes, &bytes))
        win_fail(L"Read service security");
    return pack_bytes(security.data(), security.size());
}

std::optional<Snapshot> read_service(const Id& id, Action action) {
    const auto scm = manager(SC_MANAGER_CONNECT);
    const DWORD rights = SERVICE_QUERY_CONFIG | (action == Action::remove ? READ_CONTROL : 0);
    const Service service(OpenServiceW(scm.get(), id.name.c_str(), rights));
    if (!service) {
        const auto error = GetLastError();
        if (error == ERROR_SERVICE_DOES_NOT_EXIST || error == ERROR_SERVICE_MARKED_FOR_DELETE) return {};
        win_fail(L"Open service " + id.name, error);
    }
    const auto data = config(service.get());
    const auto& cfg = get_config(data);
    Snapshot value{{cfg.lpBinaryPathName, number(cfg.dwStartType), number(cfg.dwServiceType),
                    number(cfg.dwErrorControl), cfg.lpDisplayName, cfg.lpServiceStartName}};
    if (action == Action::stop || action == Action::start_type)
        value.fields.push_back(number(cfg.dwStartType == SERVICE_AUTO_START && delayed_start(service.get())));
    if (action == Action::remove) {
        if (cfg.dwServiceType != SERVICE_WIN32_OWN_PROCESS ||
            !(equal(cfg.lpServiceStartName, L"LocalSystem") || equal(cfg.lpServiceStartName, L"NT AUTHORITY\\LocalService") ||
              equal(cfg.lpServiceStartName, L"NT AUTHORITY\\NetworkService")) ||
            (cfg.lpDependencies && *cfg.lpDependencies) || (cfg.lpLoadOrderGroup && *cfg.lpLoadOrderGroup) ||
            cfg.dwTagId)
            fail(L"Service account, type or dependencies prevent faithful recreation.", ERROR_NOT_SUPPORTED);
        verify_removable_layout(id.name);
        const auto desc = config2(service.get(), SERVICE_CONFIG_DESCRIPTION);
        const auto message = reinterpret_cast<const SERVICE_DESCRIPTIONW*>(desc.data())->lpDescription;
        value.fields.emplace_back(message ? message : L"");
        value.fields.push_back(number(delayed_start(service.get())));
        value.fields.push_back(service_security(service.get()));
    }
    return value;
}

void verify_stopped(SC_HANDLE service) {
    if (status_of(service).dwCurrentState != SERVICE_STOPPED)
        fail(L"Only stopped services can be removed.", ERROR_SERVICE_CANNOT_ACCEPT_CTRL);
    DWORD bytes = 0, count = 0;
    if (!EnumDependentServicesW(service, SERVICE_STATE_ALL, nullptr, 0, &bytes, &count)) {
        if (GetLastError() == ERROR_MORE_DATA)
            fail(L"Other services depend on this service.", ERROR_DEPENDENT_SERVICES_RUNNING);
        win_fail(L"Check service dependents");
    }
}

std::optional<Snapshot> prepare_service(const Id&, Action action, View value, const Snapshot& before,
                                        const fs::path&) {
    const auto mode = to_number(before.fields.at(1));
    if (!(to_number(before.fields.at(2)) & SERVICE_WIN32) ||
        (mode != SERVICE_AUTO_START && mode != SERVICE_DEMAND_START && mode != SERVICE_DISABLED))
        fail(L"This entry is not a supported Windows service.", ERROR_INVALID_PARAMETER);
    if (action == Action::remove) return {};
    if (action == Action::start_type) {
        Snapshot updated = before;
        DWORD requested;
        if (value == L"automatic" || value == L"delayed") requested = SERVICE_AUTO_START;
        else if (value == L"manual") requested = SERVICE_DEMAND_START;
        else if (value == L"disabled") requested = SERVICE_DISABLED;
        else fail(L"Use --start with automatic, delayed, manual or disabled.", ERROR_INVALID_PARAMETER);
        updated.fields[1] = number(requested);
        updated.fields[6] = value == L"delayed" ? L"1" : L"0";
        return updated;
    }
    if (action == Action::stop) {
        Snapshot disabled = before;
        disabled.fields[1] = number(SERVICE_DISABLED);
        disabled.fields[6] = L"0";
        return disabled;
    }
    if (action != Action::command || value.find_first_not_of(L" \t") == View::npos || value.size() > 32767 ||
        value.find(L'\0') != View::npos || to_number(before.fields.at(2)) != SERVICE_WIN32_OWN_PROCESS)
        fail(L"Use --command with a dedicated Windows service and a valid executable command.",
             ERROR_INVALID_PARAMETER);
    Snapshot updated = before;
    updated.fields[0] = value;
    return updated;
}

void set_service_start(SC_HANDLE service, DWORD mode) {
    if (!ChangeServiceConfigW(service, SERVICE_NO_CHANGE, mode, SERVICE_NO_CHANGE,
                              nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr))
        win_fail(L"Change service startup type");
}

void set_delayed_start(SC_HANDLE service, bool delayed) {
    if (delayed_start(service) == delayed) return;
    SERVICE_DELAYED_AUTO_START_INFO value{delayed ? TRUE : FALSE};
    if (!ChangeServiceConfig2W(service, SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &value))
        win_fail(L"Change delayed service startup");
}

void apply_start_type(SC_HANDLE service, DWORD mode, bool delayed) {
    const auto data = config(service);
    const DWORD previous = get_config(data).dwStartType;
    if (previous != mode) set_service_start(service, mode);
    if (mode != SERVICE_AUTO_START) return;
    try {
        set_delayed_start(service, delayed);
    } catch (const Failure&) {
        if (previous != mode) set_service_start(service, previous);
        throw;
    }
}

bool service_running(const Id& id) {
    const auto scm = manager(SC_MANAGER_CONNECT);
    const Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_QUERY_STATUS));
    if (!service) win_fail(L"Check service runtime state");
    const auto state = status_of(service.get()).dwCurrentState;
    return state != SERVICE_STOPPED && state != SERVICE_STOP_PENDING;
}

void apply_service_stop(const Id& id, const Snapshot& value, bool restoring) {
    const auto scm = manager(SC_MANAGER_CONNECT);
    const Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_CHANGE_CONFIG | SERVICE_QUERY_CONFIG |
        (restoring ? 0 : SERVICE_QUERY_STATUS | SERVICE_STOP)));
    if (!service) win_fail(L"Open service for startup control");
    if (restoring) {
        apply_start_type(service.get(), to_number(value.fields.at(1)), to_number(value.fields.at(6)) != 0);
        return;
    }

    const auto original = config(service.get());
    const auto previous = get_config(original).dwStartType;
    const bool delayed = previous == SERVICE_AUTO_START && delayed_start(service.get());
    const auto state = status_of(service.get()).dwCurrentState;
    set_service_start(service.get(), SERVICE_DISABLED);
    if (state != SERVICE_STOPPED && state != SERVICE_STOP_PENDING) {
        SERVICE_STATUS reported{};
        if (!ControlService(service.get(), SERVICE_CONTROL_STOP, &reported)) {
            const auto error = GetLastError();
            if (error == ERROR_SERVICE_NOT_ACTIVE) return;
            apply_start_type(service.get(), previous, delayed);
            win_fail(L"Stop service", error);
        }
    }
}

void apply_service(const Id& id, Action action, const std::optional<Snapshot>& value,
                   const fs::path&, bool restoring) {
    if (action == Action::stop) {
        apply_service_stop(id, *value, restoring);
        return;
    }
    if (action == Action::start_type) {
        const auto scm = manager(SC_MANAGER_CONNECT);
        const Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_CHANGE_CONFIG | SERVICE_QUERY_CONFIG));
        if (!service) win_fail(L"Open service for startup control");
        apply_start_type(service.get(), to_number(value->fields.at(1)), to_number(value->fields.at(6)) != 0);
        return;
    }
    if (action == Action::command) {
        const auto scm = manager(SC_MANAGER_CONNECT);
        const Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_CHANGE_CONFIG));
        if (!service) win_fail(L"Open service for modification");
        if (!ChangeServiceConfigW(service.get(), SERVICE_NO_CHANGE, SERVICE_NO_CHANGE, SERVICE_NO_CHANGE,
                                  value->fields.at(0).c_str(), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr))
            win_fail(L"Update service command");
        return;
    }
    if (!restoring) {
        const auto scm = manager(SC_MANAGER_CONNECT);
        const Service service(OpenServiceW(scm.get(), id.name.c_str(),
                                          DELETE | SERVICE_QUERY_STATUS | SERVICE_ENUMERATE_DEPENDENTS));
        if (!service) win_fail(L"Open service for removal");
        verify_stopped(service.get());
        if (!DeleteService(service.get())) win_fail(L"Delete service registration");
        return;
    }
    const auto& fields = value->fields;
    const auto security = unpack_bytes(fields.at(8));
    if (security.size() < SECURITY_DESCRIPTOR_MIN_LENGTH ||
        !IsValidSecurityDescriptor(const_cast<BYTE*>(security.data())))
        fail(L"Invalid backed-up service security descriptor.");
    const auto scm = manager(SC_MANAGER_CREATE_SERVICE);
    const Service service(CreateServiceW(scm.get(), id.name.c_str(), fields.at(4).c_str(),
        SERVICE_CHANGE_CONFIG | DELETE | READ_CONTROL | WRITE_DAC | WRITE_OWNER, SERVICE_WIN32_OWN_PROCESS,
        SERVICE_DISABLED, to_number(fields.at(3)), fields.at(0).c_str(), nullptr, nullptr, nullptr,
        fields.at(5).c_str(), nullptr));
    if (!service) win_fail(L"Recreate service registration");
    try {
        if (!fields.at(6).empty()) {
            SERVICE_DESCRIPTIONW description{const_cast<LPWSTR>(fields.at(6).c_str())};
            if (!ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_DESCRIPTION, &description))
                win_fail(L"Restore service description");
        }
        // Set delayed startup after setting automatic. SCM does not start the service here.
        if (!ChangeServiceConfigW(service.get(), SERVICE_NO_CHANGE, to_number(fields.at(1)), SERVICE_NO_CHANGE,
                                  nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr))
            win_fail(L"Restore service startup type");
        if (to_number(fields.at(1)) == SERVICE_AUTO_START && to_number(fields.at(7))) {
            SERVICE_DELAYED_AUTO_START_INFO delayed{TRUE};
            if (!ChangeServiceConfig2W(service.get(), SERVICE_CONFIG_DELAYED_AUTO_START_INFO, &delayed))
                win_fail(L"Restore delayed service startup");
        }
        if (service_security(service.get()) != fields.at(8) &&
            !SetServiceObjectSecurity(service.get(), security_parts, const_cast<BYTE*>(security.data())))
            win_fail(L"Restore service permissions");
    } catch (const Failure& error) {
        if (!DeleteService(service.get()))
            win_fail(error.message + L". The partially recreated service could not be removed");
        throw;
    }
}

} // namespace

const Provider service_provider{list_services, inspect_service, read_service, prepare_service, apply_service, service_running};

void list_services_with_details(Inventory& inventory, bool include_all) {
    enumerate_services(inventory, include_all, true);
}

Entry inspect_service_details(const Id& id) {
    auto scm = manager(SC_MANAGER_CONNECT);
    const Service service(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS));
    if (!service) win_fail(L"Open service " + id.name);
    const auto data = config(service.get());
    const auto status = status_of(service.get());
    auto entry = service_entry(id, service.get(), get_config(data), status);
    auto details = describe_service(id.name, service.get(), status);
    const Service linked(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_ENUMERATE_DEPENDENTS));
    details.active_dependents = active_dependents(linked.get());
    details.dependent_count_complete = details.active_dependents.has_value();
    entry.service_details = std::move(details);
    return entry;
}

ServiceLinks inspect_service_links(const Id& id) {
    if (id.source != Source::service) fail(L"Service ID required.", ERROR_INVALID_PARAMETER);
    const auto scm = manager(SC_MANAGER_CONNECT);
    ServiceLinks result;
    const Service own_config(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_QUERY_CONFIG));
    if (!own_config) {
        const auto error = GetLastError();
        if (error != ERROR_ACCESS_DENIED) win_fail(L"Open service " + id.name, error);
        result.warnings.emplace_back(L"Service configuration is not accessible.");
    } else {
        try {
            const auto data = config(own_config.get());
            const auto& details = get_config(data);
            for (const wchar_t* name = details.lpDependencies; name && *name; name += wcslen(name) + 1) {
                if (*name == SC_GROUP_IDENTIFIERW) {
                    result.entries.push_back({ServiceLinkKind::required_group, name + 1, {}, {}});
                    continue;
                }
                ServiceLink link{ServiceLinkKind::required_service, name, {}, L"unknown"};
                DWORD chars = 0;
                GetServiceDisplayNameW(scm.get(), name, nullptr, &chars);
                if (chars && chars < 1024) {
                    Text display(chars + 1, L'\0');
                    DWORD length = static_cast<DWORD>(display.size());
                    if (GetServiceDisplayNameW(scm.get(), name, display.data(), &length)) {
                        display.resize(length);
                        link.display_name = std::move(display);
                    }
                }
                const Service related(OpenServiceW(scm.get(), name, SERVICE_QUERY_STATUS));
                if (related) {
                    try { link.state = state_name(status_of(related.get()).dwCurrentState); }
                    catch (const Failure&) {}
                } else if (GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) link.state = L"unregistered";
                result.entries.push_back(std::move(link));
            }
        } catch (const Failure& error) {
            result.warnings.push_back(error.message);
        }
    }
    const Service own_links(OpenServiceW(scm.get(), id.name.c_str(), SERVICE_ENUMERATE_DEPENDENTS));
    if (!own_links) {
        result.warnings.emplace_back(L"Direct SCM dependent enumeration is unavailable. Results use readable service configurations.");
        try {
            const auto scanner = manager(SC_MANAGER_ENUMERATE_SERVICE | SC_MANAGER_CONNECT);
            size_t inaccessible = 0;
            visit_services(scanner.get(), SERVICE_WIN32 | SERVICE_DRIVER, [&](const auto& item) {
                try {
                    const Service other(OpenServiceW(scanner.get(), item.lpServiceName, SERVICE_QUERY_CONFIG));
                    if (!other) win_fail(L"Open dependency configuration");
                    const auto data = config(other.get());
                    for (const wchar_t* name = get_config(data).lpDependencies; name && *name; name += wcslen(name) + 1) {
                        if (!equal(name, id.name)) continue;
                        result.entries.push_back({ServiceLinkKind::dependent_service, item.lpServiceName,
                            item.lpDisplayName, state_name(item.ServiceStatusProcess.dwCurrentState)});
                        break;
                    }
                } catch (const Failure&) { ++inaccessible; }
            });
            if (inaccessible) result.warnings.push_back(L"Configurations unavailable: " + std::to_wstring(inaccessible));
        } catch (const Failure& error) {
            result.warnings.push_back(error.message);
        }
        return result;
    }
    DWORD bytes = 0, count = 0;
    std::vector<BYTE> buffer;
    for (;;) {
        auto* items = reinterpret_cast<ENUM_SERVICE_STATUSW*>(buffer.data());
        if (EnumDependentServicesW(own_links.get(), SERVICE_STATE_ALL, items,
                                   static_cast<DWORD>(buffer.size()), &bytes, &count)) {
            for (DWORD i = 0; i < count; ++i)
                result.entries.push_back({ServiceLinkKind::dependent_service, items[i].lpServiceName,
                    items[i].lpDisplayName, state_name(items[i].ServiceStatus.dwCurrentState)});
            break;
        }
        if (GetLastError() != ERROR_MORE_DATA || bytes <= buffer.size() || bytes > 1024 * 1024) {
            result.warnings.emplace_back(L"Dependent services could not be enumerated.");
            break;
        }
        buffer.resize(bytes);
    }
    return result;
}

View service_link_kind(ServiceLinkKind kind) {
    switch (kind) {
    case ServiceLinkKind::required_service: return L"requires-service";
    case ServiceLinkKind::required_group: return L"requires-group";
    case ServiceLinkKind::dependent_service: return L"depended-on-by";
    }
    return {};
}

} // namespace sysinfo

