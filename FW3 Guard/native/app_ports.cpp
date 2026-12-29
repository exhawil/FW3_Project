#include "app_ports.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include "process_image.hpp"
#include <netfw.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <tuple>

namespace fw3::guard {
namespace {

using Microsoft::WRL::ComPtr;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr wchar_t ruleGroup[] = L"FW3 Guard App Ports {E0F35E5C-2F1A-4288-9A1E-0B8556D748A9}";
constexpr wchar_t rulePrefix[] = L"FW3 Guard App Port ";
constexpr std::size_t maxPath = 32768;

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool ready() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};

struct Text {
    BSTR value{};
    Text() = default;
    explicit Text(std::wstring_view text) : value(SysAllocStringLen(text.data(), static_cast<UINT>(text.size()))) {}
    ~Text() { SysFreeString(value); }
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
    std::wstring_view view() const { return value ? std::wstring_view(value, SysStringLen(value)) : std::wstring_view{}; }
};

std::wstring folded(std::wstring_view value) {
    if (value.empty()) return {};
    const int length = static_cast<int>(value.size());
    const int size = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.data(), length, nullptr, 0, nullptr, nullptr, 0);
    if (!size) return std::wstring(value);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.data(), length, result.data(), size, nullptr, nullptr, 0))
        return std::wstring(value);
    return result;
}

bool valid_path(std::wstring_view value) {
    if (value.size() > maxPath || !folded(value).ends_with(L".exe") || value.find_first_of(L"\"%*?\r\n\t") != value.npos)
        return false;
    const std::filesystem::path path(value);
    return path.is_absolute() && path.lexically_normal().native() == value;
}

std::wstring rule_name(std::wstring_view path, PortProtocol protocol, std::uint16_t port) {
    const auto key = folded(path) + L"|" + port_protocol_name(protocol) + L"|" + std::to_wstring(port);
    std::array<unsigned char, 32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(key.data())),
                   static_cast<ULONG>(key.size() * sizeof(wchar_t)), digest.data(), static_cast<ULONG>(digest.size())) < 0)
        return {};
    std::wstring name(rulePrefix);
    constexpr std::wstring_view hex = L"0123456789abcdef";
    for (auto byte : digest) {
        name += hex[byte >> 4];
        name += hex[byte & 15];
    }
    return name;
}

struct Rule {
    std::wstring name, path;
    PortProtocol protocol{};
    std::uint16_t port{};
    bool blocked{};
};

std::optional<Rule> own_rule(INetFwRule& rule) {
    Text group, name, path, port;
    if (FAILED(rule.get_Grouping(&group.value)) || group.view() != ruleGroup ||
        FAILED(rule.get_Name(&name.value)) || !name.view().starts_with(rulePrefix) ||
        FAILED(rule.get_ApplicationName(&path.value)) || !valid_path(path.view()) ||
        FAILED(rule.get_LocalPorts(&port.value)) || port.view().empty() || port.view().size() > 5)
        return {};
    unsigned number = 0;
    for (auto c : port.view()) {
        if (c < L'0' || c > L'9') return {};
        number = number * 10 + static_cast<unsigned>(c - L'0');
    }
    long protocol{};
    VARIANT_BOOL enabled{};
    NET_FW_RULE_DIRECTION direction{};
    NET_FW_ACTION action{};
    if (!number || number > 65535 || FAILED(rule.get_Protocol(&protocol)) ||
        (protocol != NET_FW_IP_PROTOCOL_TCP && protocol != NET_FW_IP_PROTOCOL_UDP) ||
        FAILED(rule.get_Enabled(&enabled)) || FAILED(rule.get_Direction(&direction)) ||
        FAILED(rule.get_Action(&action)))
        return {};
    const auto kind = static_cast<PortProtocol>(protocol);
    const auto local = static_cast<std::uint16_t>(number);
    if (rule_name(path.view(), kind, local) != name.view()) return {};
    return Rule{std::wstring(name.view()), std::wstring(path.view()), kind, local,
                enabled == VARIANT_TRUE && direction == NET_FW_RULE_DIR_IN && action == NET_FW_ACTION_BLOCK};
}

bool open_firewall(ComPtr<INetFwPolicy2>& policy, ComPtr<INetFwRules>& rules) {
    return SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&policy))) &&
        SUCCEEDED(policy->get_Rules(&rules));
}

bool read_rules(INetFwRules& rules, std::vector<Rule>& result) {
    ComPtr<IUnknown> unknown;
    ComPtr<IEnumVARIANT> enumerator;
    if (FAILED(rules.get__NewEnum(&unknown)) || FAILED(unknown.As(&enumerator))) return false;
    for (;;) {
        VARIANT item;
        VariantInit(&item);
        const auto status = enumerator->Next(1, &item, nullptr);
        auto* object = item.vt == VT_DISPATCH ? static_cast<IUnknown*>(item.pdispVal) : item.vt == VT_UNKNOWN ? item.punkVal : nullptr;
        if (status == S_OK && object) {
            ComPtr<INetFwRule> rule;
            if (SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&rule)))) {
                if (auto own = own_rule(*rule.Get())) result.push_back(std::move(*own));
            }
        }
        VariantClear(&item);
        if (status != S_OK) return status == S_FALSE;
    }
}

bool firewall_applies(INetFwPolicy2& policy) {
    NET_FW_MODIFY_STATE state{};
    long profiles{};
    if (FAILED(policy.get_LocalPolicyModifyState(&state)) || state != NET_FW_MODIFY_STATE_OK ||
        FAILED(policy.get_CurrentProfileTypes(&profiles)) || profiles == 0)
        return false;
    for (const auto profile : {NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_PUBLIC}) {
        VARIANT_BOOL enabled{};
        if ((profiles & profile) && (FAILED(policy.get_FirewallEnabled(profile, &enabled)) || enabled != VARIANT_TRUE))
            return false;
    }
    return true;
}

bool elevated() {
    HANDLE raw{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return false;
    const Handle token(raw, CloseHandle);
    TOKEN_ELEVATION info{};
    DWORD size{};
    return GetTokenInformation(token.get(), TokenElevation, &info, sizeof(info), &size) && info.TokenIsElevated;
}

struct ImageInfo {
    std::wstring name, description;
    bool microsoft{};
};

ImageInfo describe_image(const std::wstring& path) {
    ImageInfo result;
    result.name = std::filesystem::path(path).filename().native();
    result.description = result.name;
    std::array<wchar_t, MAX_PATH> windows{};
    const auto length = GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
    if (length && length < windows.size() &&
        folded(path).starts_with(folded(std::wstring_view(windows.data(), length)) + L"\\"))
        result.microsoft = true;
    DWORD ignored{};
    const auto size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size || size > 1024 * 1024) return result;
    std::vector<std::byte> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return result;
    struct Translation { WORD language, codePage; };
    void* translations{};
    UINT bytes{};
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", &translations, &bytes)) return result;
    const auto* values = static_cast<const Translation*>(translations);
    for (std::size_t i = 0; i < bytes / sizeof(Translation); ++i) {
        wchar_t query[80]{};
        void* value{};
        UINT lengthChars{};
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\CompanyName", static_cast<unsigned>(values[i].language),
                   static_cast<unsigned>(values[i].codePage));
        if (VerQueryValueW(data.data(), query, &value, &lengthChars) && lengthChars > 1 &&
            folded(static_cast<const wchar_t*>(value)).starts_with(L"microsoft corporation"))
            result.microsoft = true;
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileDescription", static_cast<unsigned>(values[i].language),
                   static_cast<unsigned>(values[i].codePage));
        if (result.description == result.name && VerQueryValueW(data.data(), query, &value, &lengthChars) && lengthChars > 1)
            result.description = static_cast<const wchar_t*>(value);
    }
    return result;
}

std::map<DWORD, std::wstring> process_names() {
    const HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (raw == INVALID_HANDLE_VALUE) return {};
    const Handle snapshot(raw, CloseHandle);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    std::map<DWORD, std::wstring> names;
    if (Process32FirstW(snapshot.get(), &entry)) {
        do { names.emplace(entry.th32ProcessID, entry.szExeFile); }
        while (Process32NextW(snapshot.get(), &entry));
    }
    return names;
}

struct Endpoint {
    DWORD pid{};
    PortProtocol protocol{};
    std::uint16_t port{};
    std::wstring address;
    bool external{};
};

std::pair<std::wstring, bool> address_v4(DWORD value) {
    IN_ADDR ip{};
    ip.S_un.S_addr = value;
    wchar_t text[INET_ADDRSTRLEN]{};
    InetNtopW(AF_INET, &ip, text, static_cast<DWORD>(std::size(text)));
    return {text, ip.S_un.S_un_b.s_b1 != 127};
}

std::pair<std::wstring, bool> address_v6(const UCHAR (&value)[16], DWORD scope) {
    IN6_ADDR ip{};
    std::copy(std::begin(value), std::end(value), ip.u.Byte);
    wchar_t text[INET6_ADDRSTRLEN]{};
    InetNtopW(AF_INET6, &ip, text, static_cast<DWORD>(std::size(text)));
    std::wstring address(text);
    if (scope) address += L"%" + std::to_wstring(scope);
    const bool loopback = IN6_IS_ADDR_LOOPBACK(&ip) || (IN6_IS_ADDR_V4MAPPED(&ip) && value[12] == 127);
    return {std::move(address), !loopback};
}

template<class Table, class Read, class Address>
bool collect(std::vector<Endpoint>& result, PortProtocol protocol, Read read, Address address) {
    DWORD size{};
    if (read(nullptr, &size) != ERROR_INSUFFICIENT_BUFFER || size == 0) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (size > 32 * 1024 * 1024) return false;
        std::vector<std::byte> memory(size);
        const auto status = read(memory.data(), &size);
        if (status == ERROR_INSUFFICIENT_BUFFER) continue;
        if (status != NO_ERROR) return false;
        const auto& table = *reinterpret_cast<const Table*>(memory.data());
        using Row = std::remove_cvref_t<decltype(table.table[0])>;
        const auto offset = offsetof(Table, table);
        if (size < offset || table.dwNumEntries > (size - offset) / sizeof(Row)) return false;
        const auto* rows = reinterpret_cast<const Row*>(memory.data() + offset);
        for (DWORD i = 0; i < table.dwNumEntries; ++i) {
            const auto& row = rows[i];
            const auto port = ntohs(static_cast<unsigned short>(row.dwLocalPort));
            if (!port || !row.dwOwningPid) continue;
            auto [ip, external] = address(row);
            if (!ip.empty()) result.push_back({row.dwOwningPid, protocol, port, std::move(ip), external});
        }
        return true;
    }
    return false;
}

std::vector<Endpoint> endpoints(bool& complete) {
    std::vector<Endpoint> result;
    const auto tcp4 = collect<MIB_TCPTABLE_OWNER_PID>(result, PortProtocol::tcp,
        [](void* data, DWORD* size) { return GetExtendedTcpTable(data, size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0); },
        [](const auto& row) { return address_v4(row.dwLocalAddr); });
    const auto tcp6 = collect<MIB_TCP6TABLE_OWNER_PID>(result, PortProtocol::tcp,
        [](void* data, DWORD* size) { return GetExtendedTcpTable(data, size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_LISTENER, 0); },
        [](const auto& row) { return address_v6(row.ucLocalAddr, row.dwLocalScopeId); });
    const auto udp4 = collect<MIB_UDPTABLE_OWNER_PID>(result, PortProtocol::udp,
        [](void* data, DWORD* size) { return GetExtendedUdpTable(data, size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0); },
        [](const auto& row) { return address_v4(row.dwLocalAddr); });
    const auto udp6 = collect<MIB_UDP6TABLE_OWNER_PID>(result, PortProtocol::udp,
        [](void* data, DWORD* size) { return GetExtendedUdpTable(data, size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0); },
        [](const auto& row) { return address_v6(row.ucLocalAddr, row.dwLocalScopeId); });
    complete = tcp4 && tcp6 && udp4 && udp6;
    return result;
}
} // namespace

const wchar_t* port_protocol_name(PortProtocol protocol) {
    return protocol == PortProtocol::tcp ? L"TCP" : L"UDP";
}

AppPorts read_app_ports(bool includeMicrosoft) {
    AppPorts result;
    const auto current = endpoints(result.endpointsReadable);
    std::map<DWORD, std::wstring> paths;
    std::optional<std::map<DWORD, std::wstring>> names;
    std::map<std::wstring, ImageInfo> images;
    std::map<std::tuple<std::wstring, PortProtocol, std::uint16_t>, AppPort> ports;
    for (const auto& endpoint : current) {
        if (!includeMicrosoft && endpoint.pid <= 4) continue;
        const auto [path, first] = paths.try_emplace(endpoint.pid);
        if (first) path->second = process_image_path(endpoint.pid);
        const auto& file = path->second;
        auto key = file.empty() ? L"PID:" + std::to_wstring(endpoint.pid) : folded(file);
        const auto [info, newImage] = images.try_emplace(key);
        if (newImage && !file.empty()) info->second = describe_image(file);
        if (!includeMicrosoft && info->second.microsoft) continue;
        if (newImage && file.empty()) {
            if (!names) names = process_names();
            if (const auto name = names->find(endpoint.pid); name != names->end()) info->second.name = name->second;
            info->second.description = info->second.name;
        }
        auto& row = ports[{std::move(key), endpoint.protocol, endpoint.port}];
        row.path = file;
        row.appName = info->second.description;
        row.processName = info->second.name;
        row.protocol = endpoint.protocol;
        row.port = endpoint.port;
        row.external |= endpoint.external;
        if (std::ranges::find(row.addresses, endpoint.address) == row.addresses.end()) row.addresses.push_back(endpoint.address);
        if (std::ranges::find(row.pids, endpoint.pid) == row.pids.end()) row.pids.push_back(endpoint.pid);
    }

    const Apartment com;
    ComPtr<INetFwPolicy2> policy;
    ComPtr<INetFwRules> rules;
    std::vector<Rule> managed;
    if (com.ready() && open_firewall(policy, rules)) {
        result.rulesReadable = read_rules(*rules.Get(), managed);
        result.policyApplies = result.rulesReadable && firewall_applies(*policy.Get());
    }
    if (result.rulesReadable) {
        for (const auto& rule : managed) {
            if (!rule.blocked) continue;
            auto& row = ports[{folded(rule.path), rule.protocol, rule.port}];
            if (row.path.empty()) {
                const auto info = describe_image(rule.path);
                row.path = rule.path;
                row.appName = info.description;
                row.processName = info.name;
                row.protocol = rule.protocol;
                row.port = rule.port;
            }
            row.blocked = true;
        }
    }
    for (auto& [key, row] : ports) {
        std::ranges::sort(row.addresses);
        std::ranges::sort(row.pids);
        result.entries.push_back(std::move(row));
    }
    std::ranges::sort(result.entries, [](const AppPort& a, const AppPort& b) {
        return std::tie(a.appName, a.processName, a.port, a.protocol, a.path, a.pids) <
               std::tie(b.appName, b.processName, b.port, b.protocol, b.path, b.pids);
    });
    return result;
}

PortResult set_app_port_block(std::wstring_view path, PortProtocol protocol, std::uint16_t port, bool block) {
    if (!valid_path(path) || !port || (protocol != PortProtocol::tcp && protocol != PortProtocol::udp)) return PortResult::invalid;
    if (!elevated()) return PortResult::adminRequired;
    const Apartment com;
    ComPtr<INetFwPolicy2> policy;
    ComPtr<INetFwRules> rules;
    if (!com.ready() || !open_firewall(policy, rules)) return PortResult::unavailable;
    const auto id = rule_name(path, protocol, port);
    if (id.empty()) return PortResult::unavailable;
    const Text name(id);
    if (!name.value) return PortResult::unavailable;
    ComPtr<INetFwRule> rule;
    const auto found = rules->Item(name.value, &rule);
    if (SUCCEEDED(found)) {
        const auto own = own_rule(*rule.Get());
        if (!own) return PortResult::conflict;
        if (!block) return SUCCEEDED(rules->Remove(name.value)) ? PortResult::ok : PortResult::unavailable;
        if (!firewall_applies(*policy.Get())) return PortResult::policyOverride;
        if (own->blocked) return PortResult::ok;
        return PortResult::conflict;
    }
    if (found != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && found != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
        return PortResult::unavailable;
    if (!block) return PortResult::ok;
    if (!firewall_applies(*policy.Get())) return PortResult::policyOverride;

    bool complete{};
    const auto key = folded(path);
    bool listening = false;
    for (const auto& current : endpoints(complete)) {
        if (current.protocol == protocol && current.port == port && current.external &&
            folded(process_image_path(current.pid)) == key) {
            listening = true;
            break;
        }
    }
    if (!listening) return complete ? PortResult::stale : PortResult::unavailable;
    const Text application(path), group(ruleGroup), local(std::to_wstring(port));
    if (!application.value || !group.value || !local.value ||
        FAILED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rule))) ||
        FAILED(rule->put_Name(name.value)) || FAILED(rule->put_Grouping(group.value)) ||
        FAILED(rule->put_ApplicationName(application.value)) || FAILED(rule->put_Protocol(static_cast<long>(protocol))) ||
        FAILED(rule->put_LocalPorts(local.value)) || FAILED(rule->put_Profiles(NET_FW_PROFILE2_ALL)) ||
        FAILED(rule->put_Direction(NET_FW_RULE_DIR_IN)) || FAILED(rule->put_Action(NET_FW_ACTION_BLOCK)) ||
        FAILED(rule->put_Enabled(VARIANT_TRUE)) || FAILED(rules->Add(rule.Get())))
        return PortResult::unavailable;
    return PortResult::ok;
}

PortResult clear_app_port_blocks(bool includeApps) {
    const Apartment com;
    ComPtr<INetFwPolicy2> policy;
    ComPtr<INetFwRules> rules;
    std::vector<Rule> managed;
    if (!com.ready() || !open_firewall(policy, rules) || !read_rules(*rules.Get(), managed)) return PortResult::unavailable;
    if (includeApps) for (const auto& app:read_network_settings().apps) {
        if (app.mode!=AppMode::blocked) continue;
        const auto result=app_firewall(app.executable,false);
        if (result!=PortResult::ok) return result;
    }
    if (managed.empty()) return PortResult::ok;
    if (!elevated()) return PortResult::adminRequired;
    bool removed = true;
    for (const auto& rule : managed) {
        const Text name(rule.name);
        if (!name.value || FAILED(rules->Remove(name.value))) removed = false;
    }
    return removed ? PortResult::ok : PortResult::unavailable;
}

static PortResult prompt_firewall(void* owner,const std::wstring& arguments) {
    const Apartment com;
    if (!com.ready()) return PortResult::unavailable;
    std::wstring module(maxPath, L'\0');
    const auto characters = GetModuleFileNameW(nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (!characters || characters >= module.size()) return PortResult::unavailable;
    module.resize(characters);
    const auto cli = std::filesystem::path(module).parent_path() / L"fw3guard.exe";
    SHELLEXECUTEINFOW request{};
    request.cbSize = sizeof(request);
    request.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    request.hwnd = static_cast<HWND>(owner);
    request.lpVerb = L"runas";
    request.lpFile = cli.c_str();
    request.lpParameters = arguments.c_str();
    request.nShow = SW_HIDE;
    if (!ShellExecuteExW(&request)) return GetLastError() == ERROR_CANCELLED ? PortResult::cancelled : PortResult::unavailable;
    const Handle process(request.hProcess, CloseHandle);
    DWORD code{};
    if (!process || WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.get(), &code) || code > static_cast<DWORD>(PortResult::stale))
        return PortResult::unavailable;
    return static_cast<PortResult>(code);
}

PortResult prompt_app_port_block(void* owner, const AppPort& port, bool block) {
    if (!valid_path(port.path)) return PortResult::invalid;
    if (elevated()) return set_app_port_block(port.path, port.protocol, port.port, block);
    return prompt_firewall(owner,std::wstring(block ? L"ports block " : L"ports unblock ") +
        port_protocol_name(port.protocol)+L" "+std::to_wstring(port.port)+L" \""+port.path+L"\"");
}

PortResult app_firewall(std::wstring_view path,bool block) {
    if (!valid_path(path) || path.size()>512) return PortResult::invalid;
    if (!elevated()) return PortResult::adminRequired;
    const Apartment com;
    ComPtr<INetFwPolicy2> policy;
    ComPtr<INetFwRules> rules;
    if (!com.ready() || !open_firewall(policy,rules)) return PortResult::unavailable;
    if (block && !firewall_applies(*policy.Get())) return PortResult::policyOverride;
    const Text app(path), group(ruleGroup);
    auto id=rule_name(path,PortProtocol::tcp,0);
    if (id.empty() || !app.value || !group.value) return PortResult::unavailable;
    const Text names[]{Text(id+L" In"),Text(id+L" Out")};
    constexpr NET_FW_RULE_DIRECTION directions[]{NET_FW_RULE_DIR_IN,NET_FW_RULE_DIR_OUT};
    ComPtr<INetFwRule> rule[2];
    bool exists[2]{};
    for (int i=0;i<2;++i) {
        if (!names[i].value) return PortResult::unavailable;
        auto status=rules->Item(names[i].value,&rule[i]);
        if (FAILED(status)) {
            if (status!=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && status!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                return PortResult::unavailable;
            if (!block) continue;
            if (FAILED(CoCreateInstance(__uuidof(NetFwRule),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&rule[i]))) ||
                FAILED(rule[i]->put_Name(names[i].value)) || FAILED(rule[i]->put_Grouping(group.value)) ||
                FAILED(rule[i]->put_ApplicationName(app.value)) || FAILED(rule[i]->put_Protocol(NET_FW_IP_PROTOCOL_ANY)) ||
                FAILED(rule[i]->put_Profiles(NET_FW_PROFILE2_ALL)) || FAILED(rule[i]->put_Direction(directions[i])) ||
                FAILED(rule[i]->put_Action(NET_FW_ACTION_BLOCK)) || FAILED(rule[i]->put_Enabled(VARIANT_TRUE)))
                return PortResult::unavailable;
        } else {
            Text owner,file;
            NET_FW_RULE_DIRECTION direction{};
            NET_FW_ACTION action{};
            VARIANT_BOOL enabled{};
            long protocol{},profiles{};
            if (FAILED(rule[i]->get_Grouping(&owner.value)) || owner.view()!=ruleGroup ||
                FAILED(rule[i]->get_ApplicationName(&file.value)) || folded(file.view())!=folded(path) ||
                FAILED(rule[i]->get_Direction(&direction)) || direction!=directions[i] ||
                FAILED(rule[i]->get_Action(&action)) || action!=NET_FW_ACTION_BLOCK ||
                FAILED(rule[i]->get_Protocol(&protocol)) || protocol!=NET_FW_IP_PROTOCOL_ANY ||
                (block && (FAILED(rule[i]->get_Enabled(&enabled)) || enabled!=VARIANT_TRUE ||
                 FAILED(rule[i]->get_Profiles(&profiles)) || profiles!=NET_FW_PROFILE2_ALL))) return PortResult::conflict;
            exists[i]=true;
        }
    }
    for (int i=0;i<2;++i) {
        if (block==exists[i]) continue;
        if (FAILED(block?rules->Add(rule[i].Get()):rules->Remove(names[i].value))) {
            if (i && block!=exists[0]) {
                if (block) rules->Remove(names[0].value);
                else rules->Add(rule[0].Get());
            }
            return PortResult::unavailable;
        }
    }
    return PortResult::ok;
}

PortResult apply_app_mode(void* owner,std::wstring_view path,AppMode mode) {
    if (!valid_path(path) || path.size()>512) return PortResult::invalid;
    const auto previous=app_mode(read_network_settings().apps,path);
    const bool block=mode==AppMode::blocked;
    const auto change=[&](bool on){
        if (!owner || elevated()) return app_firewall(path,on);
        return prompt_firewall(owner,std::wstring(on?L"apps firewall-on \"":L"apps firewall-off \"")+
                               std::wstring(path)+L"\"");
    };
    const bool transition=(previous==AppMode::blocked)!=block;
    if (transition || block) {
        const auto status=change(block);
        if (status!=PortResult::ok) return status;
    }
    if (save_app_mode(path,mode)!=NetworkResult::ok) {
        if (transition) (void)change(!block);
        return PortResult::unavailable;
    }
    return PortResult::ok;
}
} // namespace fw3::guard
