#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windns.h>

#include "network_map.hpp"
#include "Fw3Data.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <iomanip>
#include <span>
#include <sstream>
#include <thread>

namespace sysinfo::network {
namespace {

constexpr wchar_t group[] = L"FW3 SystemInfo";
constexpr wchar_t profile_file[] = L"NetworkMap";
constexpr wchar_t results_file[] = L"NetworkResults";
constexpr DWORD results_limit = 32 * 1024 * 1024;
constexpr View results_header = L"FW3 Network Results 1";
constexpr DWORD profile_limit = 1024 * 1024;
constexpr DWORD max_addresses = 4096;
constexpr View common_ports = L"21,22,23,25,53,80,110,111,135,139,143,443,445,465,515,548,554,587,631,853,873,"
                              L"993,995,1433,1883,2049,3306,3389,5000,5001,5432,5900,6379,8000,8080,8443,8883,9100";
constexpr View udp_common_ports = L"53,123,1900";
constexpr int vendor_resource = 114;

View trim(View text) {
    const auto first = text.find_first_not_of(L" \t");
    if (first == View::npos) return {};
    return text.substr(first, text.find_last_not_of(L" \t") - first + 1);
}

bool private_address(DWORD ip) {
    return ip >> 24 == 10 || ip >> 20 == 0xAC1 || ip >> 16 == 0xC0A8 || ip >> 16 == 0xA9FE ||
        ip >> 22 == 0x191;
}

unsigned decimal(View input, unsigned maximum) {
    if (input.empty() || input.size() > 5 || input.find_first_not_of(L"0123456789") != View::npos)
        fail(L"숫자 형식을 확인하세요.", ERROR_BAD_ARGUMENTS);
    const auto value = to_number(input);
    if (value > maximum) fail(L"숫자 범위를 확인하세요.", ERROR_BAD_ARGUMENTS);
    return value;
}

Text mac_text(const UCHAR* value, ULONG size) {
    if (size != 6 || std::ranges::all_of(std::span(value, size), [](UCHAR byte) { return byte == 0; })) return {};
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    Text result;
    result.reserve(17);
    for (ULONG i = 0; i < size; ++i) {
        if (i) result += L':';
        result += hex[value[i] >> 4];
        result += hex[value[i] & 15];
    }
    return result;
}

Text name_key(View key) {
    key = trim(key);
    if (key.size() == 17) {
        Text mac(key);
        for (size_t i = 0; i < mac.size(); ++i) {
            auto& ch = mac[i];
            if (i % 3 == 2 && (ch == L':' || ch == L'-')) { ch = L':'; continue; }
            if (i % 3 != 2 && View(L"0123456789ABCDEFabcdef").find(ch) != View::npos) {
                if (ch >= L'a') ch -= L'a' - L'A';
                continue;
            }
            fail(L"MAC 주소 형식을 확인하세요.", ERROR_BAD_ARGUMENTS);
        }
        return mac;
    }
    return address_text(address(key));
}

template<class Change>
Profile update_profile(Change change) {
    const auto folder = fw3::data::directory(group);
    if (folder.empty()) fail(L"문서 폴더를 찾을 수 없습니다.", ERROR_PATH_NOT_FOUND);
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) fail(L"네트워크 맵 설정 폴더를 열 수 없습니다.", error.value());
    const Handle lock(CreateFileW((folder / L"NetworkMap.lock").c_str(), GENERIC_WRITE, 0,
                                 nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!lock) win_fail(L"네트워크 맵 설정 잠금");
    auto profile = load_profile();
    change(profile);
    std::wostringstream output;
    output << std::quoted(profile.range) << L'\n';
    for (const auto& [key, value] : profile.names)
        output << std::quoted(key) << L' ' << std::quoted(value) << L'\n';
    const auto data = std::move(output).str();
    const auto bytes = data.size() * sizeof(wchar_t);
    if (bytes > profile_limit) fail(L"네트워크 맵 설정 용량을 초과했습니다.", ERROR_FILE_TOO_LARGE);
    if (!fw3::data::write(group, profile_file, data.data(), static_cast<DWORD>(bytes)))
        fail(L"네트워크 맵 설정을 저장할 수 없습니다.", ERROR_WRITE_FAULT);
    return profile;
}

std::optional<Text> read_network_file(View name, DWORD limit) {
    const auto folder = fw3::data::directory(group);
    if (folder.empty()) fail(L"문서 폴더를 찾을 수 없습니다.", ERROR_PATH_NOT_FOUND);
    const Handle file(CreateFileW((folder / (Text(name) + L".bin")).c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) {
        const auto error = GetLastError();
        if (absent(error)) return {};
        win_fail(L"네트워크 맵 데이터 읽기", error);
    }
    LARGE_INTEGER size{};
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    if (!GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 || size.QuadPart > limit ||
        size.QuadPart % sizeof(wchar_t))
        fail(L"네트워크 맵 데이터 파일을 읽을 수 없습니다.", ERROR_INVALID_DATA);
    Text data(static_cast<size_t>(size.QuadPart) / sizeof(wchar_t), L'\0');
    DWORD count{};
    if (!ReadFile(file.get(), data.data(), static_cast<DWORD>(size.QuadPart), &count, nullptr) || count != size.QuadPart)
        fail(L"네트워크 맵 데이터 파일을 읽을 수 없습니다.", ERROR_READ_FAULT);
    return data;
}

Handle lock_results() {
    const auto folder = fw3::data::directory(group);
    if (folder.empty()) fail(L"문서 폴더를 찾을 수 없습니다.", ERROR_PATH_NOT_FOUND);
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) fail(L"네트워크 맵 저장 폴더를 열 수 없습니다.", error.value());
    Handle file(CreateFileW((folder / L"NetworkResults.lock").c_str(), GENERIC_WRITE, FILE_SHARE_WRITE,
                            nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    OVERLAPPED offset{};
    if (!file || !LockFileEx(file.get(), LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &offset))
        win_fail(L"네트워크 스캔 결과 잠금");
    return file;
}

ULONGLONG scan_time() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return filetime_value(now);
}

[[noreturn]] void invalid_results() {
    fail(L"저장된 네트워크 스캔 결과의 형식이 올바르지 않습니다.", ERROR_INVALID_DATA);
}

void read_port_result(std::wistream& input, ULONGLONG& checked_at, Text& scope,
                      std::optional<std::vector<unsigned short>>& ports) {
    unsigned count{};
    if (!(input >> checked_at >> std::quoted(scope) >> count) || count > 65535 ||
        scope.empty() != (checked_at == 0) || (!checked_at && count)) invalid_results();
    if (!checked_at) return;
    ports.emplace();
    ports->reserve(count);
    unsigned previous = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned port{};
        if (!(input >> port) || port <= previous || port > 65535) invalid_results();
        ports->push_back(static_cast<unsigned short>(port));
        previous = port;
    }
}

void write_results(const ScanResults& results) {
    std::wostringstream output;
    output << results_header << L'\n' << std::quoted(results.range) << L' ' << results.discovered_at << L'\n';
    const auto write_ports = [&](ULONGLONG time, View scope, const std::optional<std::vector<unsigned short>>& ports) {
        output << L' ' << time << L' ' << std::quoted(Text(scope)) << L' ' << (ports ? ports->size() : 0);
        if (ports) for (const auto port : *ports) output << L' ' << port;
    };
    for (const auto& device : results.devices) {
        output << device.address << L' ' << std::quoted(device.mac) << L' ' << std::quoted(device.hostname) << L' '
               << std::quoted(device.vendor) << L' ' << device.local << L' ' << device.gateway << L' '
               << static_cast<unsigned>(device.link);
        write_ports(device.tcp_checked_at, device.tcp_scope, device.ports);
        write_ports(device.udp_checked_at, device.udp_scope, device.udp_ports);
        output << L'\n';
        if (output.tellp() > results_limit / sizeof(wchar_t))
            fail(L"네트워크 스캔 결과 용량을 초과했습니다.", ERROR_FILE_TOO_LARGE);
    }
    const auto data = std::move(output).str();
    if (!fw3::data::write(group, results_file, data.data(), static_cast<DWORD>(data.size() * sizeof(wchar_t))))
        fail(L"네트워크 스캔 결과를 저장할 수 없습니다.", ERROR_WRITE_FAULT);
}

Text cached_hostname(DWORD ip) {
    const Text reverse = number(ip & 255) + L"." + number(ip >> 8 & 255) + L"." +
        number(ip >> 16 & 255) + L"." + number(ip >> 24) + L".in-addr.arpa.";
    PDNS_RECORDW records{};
    if (DnsQuery_W(reverse.c_str(), DNS_TYPE_PTR, DNS_QUERY_NO_WIRE_QUERY, nullptr, &records, nullptr) != ERROR_SUCCESS)
        return {};
    const auto free = [](PDNS_RECORDW ptr) { DnsRecordListFree(ptr, DnsFreeRecordList); };
    const std::unique_ptr<DNS_RECORDW, decltype(free)> result(records, free);
    for (auto* record = records; record; record = record->pNext)
        if (record->wType == DNS_TYPE_PTR && record->Data.PTR.pNameHost) return record->Data.PTR.pNameHost;
    return {};
}

struct Winsock {
    Winsock() {
        WSADATA data{};
        if (const int status = WSAStartup(MAKEWORD(2, 2), &data)) win_fail(L"Winsock 초기화", status);
    }
    ~Winsock() { WSACleanup(); }
};

template<class Char>
std::optional<uint64_t> hex_address(std::basic_string_view<Char> text) {
    uint64_t value = 0;
    unsigned digits = 0;
    for (const auto character : text) {
        if (character == ':') continue;
        unsigned digit;
        if (character >= '0' && character <= '9') digit = character - '0';
        else if (character >= 'A' && character <= 'F') digit = character - 'A' + 10;
        else if (character >= 'a' && character <= 'f') digit = character - 'a' + 10;
        else return {};
        if (++digits > 12) return {};
        value = (value << 4) | digit;
    }
    return digits ? std::optional(value) : std::nullopt;
}

using Vendor = std::pair<uint64_t, std::string_view>;

std::vector<Vendor> load_vendors() {
    std::vector<Vendor> vendors;
    const auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(vendor_resource), RT_RCDATA);
    if (!resource) return vendors;
    const auto data = static_cast<const char*>(LockResource(LoadResource(nullptr, resource)));
    if (!data) return vendors;
    std::string_view contents(data, SizeofResource(nullptr, resource));
    vendors.reserve(60'000);
    while (!contents.empty()) {
        const auto newline = contents.find('\n');
        const auto line = contents.substr(0, newline);
        contents.remove_prefix(newline == std::string_view::npos ? contents.size() : newline + 1);
        const auto tab = line.find('\t');
        if (tab == std::string_view::npos || line.starts_with('#')) continue;
        const auto prefix = line.substr(0, tab);
        const auto slash = prefix.find('/');
        const unsigned bits = prefix.ends_with("/36") ? 36 : prefix.ends_with("/28") ? 28 : 24;
        const auto mac = hex_address(prefix.substr(0, slash));
        const auto name = line.substr(tab + 1);
        if (mac && !name.empty() && name != "Private")
            vendors.emplace_back((uint64_t{bits} << 40) | (*mac >> ((8 - bits % 8) % 8)), name);
    }
    std::ranges::sort(vendors, {}, &Vendor::first);
    return vendors;
}

std::string_view udp_probe(unsigned short port, std::array<char, 48>& request) {
    if (port == 53) {
        // Non-recursive DNS SOA query for the root label.
        request[0] = 'F';
        request[1] = 'W';
        request[5] = 1;
        request[14] = 6;
        request[16] = 1;
        return {request.data(), 17};
    }
    if (port == 123) {
        request[0] = 0x23;
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        const auto ticks = filetime_value(now);
        const auto seconds = htonl(static_cast<ULONG>(ticks / 10'000'000 - 9'435'484'800ull));
        const auto fraction = htonl(static_cast<ULONG>(((ticks % 10'000'000) << 32) / 10'000'000));
        memcpy(request.data() + 40, &seconds, sizeof(seconds));
        memcpy(request.data() + 44, &fraction, sizeof(fraction));
        return {request.data(), request.size()};
    }
    if (port == 1900) {
        return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\n"
               "MX: 1\r\nST: upnp:rootdevice\r\n\r\n";
    }
    return {request.data(), 0};
}

} // namespace

Text mac_vendor(View mac) {
    if (mac.size() != 17) return {};
    const auto value = hex_address(mac);
    if (!value || !*value || (*value & (uint64_t{3} << 40))) return {};
    static const auto vendors = load_vendors();
    for (const unsigned bits : {36u, 28u, 24u}) {
        const auto key = (uint64_t{bits} << 40) | (*value >> (48 - bits));
        const auto found = std::ranges::lower_bound(vendors, key, {}, &Vendor::first);
        if (found == vendors.end() || found->first != key) continue;
        const auto name = found->second;
        const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), nullptr, 0);
        if (!length) return {};
        Text result(length, L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), static_cast<int>(name.size()), result.data(), length);
        return result;
    }
    return {};
}

DeviceKind device_kind(const Device& device) {
    if (device.local) return DeviceKind::local_pc;
    if (device.gateway) return DeviceKind::gateway;
    auto host = View(device.hostname).substr(0, device.hostname.find(L'.'));
    constexpr std::pair<View, DeviceKind> hints[]{
        {L"printer", DeviceKind::printer}, {L"nas", DeviceKind::storage}, {L"camera", DeviceKind::camera},
        {L"ipcam", DeviceKind::camera}, {L"iphone", DeviceKind::mobile}, {L"ipad", DeviceKind::mobile},
        {L"android", DeviceKind::mobile}, {L"accesspoint", DeviceKind::access_point}};
    for (const auto& [token, kind] : hints) {
        const auto suffix = host.substr(std::min(token.size(), host.size()));
        if (host.size() >= token.size() && equal(host.substr(0, token.size()), token) &&
            (suffix.empty() || suffix[0] == L'-' || (suffix[0] >= L'0' && suffix[0] <= L'9'))) return kind;
    }
    if (device.ports) {
        const auto& ports = *device.ports;
        const auto confirmed = [&](unsigned short port) { return std::ranges::find(ports, port) != ports.end(); };
        if (confirmed(9100) && (confirmed(631) || confirmed(515))) return DeviceKind::printer;
    }
    return DeviceKind::unknown;
}

View kind_label(DeviceKind kind, bool localized) {
    constexpr View labels[][2]{{L"unknown", L"미확인"}, {L"local_pc", L"이 PC"}, {L"gateway", L"게이트웨이"},
        {L"printer_estimate", L"프린터 (추정)"}, {L"storage_estimate", L"NAS (추정)"},
        {L"camera_estimate", L"카메라 (추정)"}, {L"mobile_estimate", L"모바일 장치 (추정)"},
        {L"access_point_estimate", L"액세스 포인트 (추정)"}};
    return labels[static_cast<size_t>(kind)][localized];
}

View link_label(Link link, bool localized) {
    constexpr View labels[][2]{{L"unknown", L"미확인"}, {L"wired", L"유선"}, {L"wireless", L"무선"}};
    return labels[static_cast<size_t>(link)][localized];
}

DWORD address(View input) {
    const Text value(trim(input));
    IN_ADDR raw{};
    if (InetPtonW(AF_INET, value.c_str(), &raw) != 1 || !private_address(ntohl(raw.s_addr)))
        fail(L"내부망 IPv4 주소를 입력하세요.", ERROR_BAD_ARGUMENTS);
    return ntohl(raw.s_addr);
}

Text address_text(DWORD ip) {
    return number(ip >> 24) + L"." + number(ip >> 16 & 255) + L"." + number(ip >> 8 & 255) + L"." + number(ip & 255);
}

Range parse_range(View input) {
    const auto separator = input.find_first_of(L"/-");
    const DWORD first = address(input.substr(0, separator));
    Range range{first, first};
    if (separator != View::npos && input[separator] == L'/') {
        const unsigned prefix = decimal(trim(input.substr(separator + 1)), 32);
        if (prefix < 20) fail(L"한 번에 최대 4,096개 IP를 지정할 수 있습니다.", ERROR_BAD_ARGUMENTS);
        const DWORD hosts = (1ul << (32 - prefix)) - 1;
        range = {first & ~hosts, first | hosts};
        if (prefix < 31) { ++range.first; --range.last; }
    } else if (separator != View::npos) {
        range.last = address(input.substr(separator + 1));
    }
    if (range.last < range.first || range.last - range.first >= max_addresses)
        fail(L"시작 IP부터 끝 IP까지 최대 4,096개 IP를 지정하세요.", ERROR_BAD_ARGUMENTS);
    if (!private_address(range.first) || !private_address(range.last))
        fail(L"범위 전체가 내부망 IPv4 주소여야 합니다.", ERROR_BAD_ARGUMENTS);
    return range;
}

Text range_text(Range range) {
    auto value = address_text(range.first);
    if (range.first != range.last) value += L" - " + address_text(range.last);
    return value;
}

Text Profile::name(const Device& device) const {
    if (!device.mac.empty()) {
        if (const auto found = names.find(device.mac); found != names.end()) return found->second;
    }
    if (const auto found = names.find(address_text(device.address)); found != names.end()) return found->second;
    return device.hostname;
}

Profile load_profile() {
    Profile result;
    auto data = read_network_file(profile_file, profile_limit);
    if (!data) return result;
    std::wistringstream input(std::move(*data));
    if (!(input >> std::quoted(result.range))) fail(L"네트워크 맵 설정 형식이 잘못되었습니다.", ERROR_INVALID_DATA);
    while (input >> std::ws && !input.eof()) {
        Text key, value;
        if (!(input >> std::quoted(key) >> std::quoted(value)))
            fail(L"장비 이름 설정 형식이 잘못되었습니다.", ERROR_INVALID_DATA);
        result.names.insert_or_assign(std::move(key), std::move(value));
    }
    return result;
}

Profile save_range(Range range) {
    return update_profile([&](Profile& profile) { profile.range = range_text(range); });
}

Profile save_name(View key, View name, std::optional<DWORD> previous_address) {
    const auto id = name_key(key);
    name = trim(name);
    if (name.size() > 128 || std::ranges::any_of(name, [](wchar_t ch) { return ch < L' '; }))
        fail(L"장비 이름은 줄바꿈 없이 최대 128자까지 입력할 수 있습니다.", ERROR_BAD_ARGUMENTS);
    return update_profile([&](Profile& profile) {
        if (previous_address) profile.names.erase(address_text(*previous_address));
        if (name.empty()) profile.names.erase(id);
        else profile.names.insert_or_assign(id, name);
    });
}

ScanResults load_results() {
    ScanResults results;
    auto data = read_network_file(results_file, results_limit);
    if (!data) return results;
    std::wistringstream input(std::move(*data));
    Text header;
    if (!std::getline(input, header) || header != results_header ||
        !(input >> std::quoted(results.range) >> results.discovered_at) ||
        results.range.empty() != (results.discovered_at == 0)) invalid_results();
    DWORD previous = 0;
    while (input >> std::ws && !input.eof()) {
        Device device;
        unsigned link{};
        if (!(input >> device.address >> std::quoted(device.mac) >> std::quoted(device.hostname) >>
              std::quoted(device.vendor) >> device.local >> device.gateway >> link) ||
            !private_address(device.address) || device.address <= previous || link > static_cast<unsigned>(Link::wireless) ||
            results.devices.size() >= max_addresses) invalid_results();
        device.link = static_cast<Link>(link);
        read_port_result(input, device.tcp_checked_at, device.tcp_scope, device.ports);
        read_port_result(input, device.udp_checked_at, device.udp_scope, device.udp_ports);
        previous = device.address;
        results.devices.push_back(std::move(device));
    }
    return results;
}

ScanResults save_discovery(Range range, std::vector<Device> devices) {
    const auto lock = lock_results();
    ScanResults previous;
    try { previous = load_results(); }
    catch (const Failure& error) {
        if (error.code != ERROR_INVALID_DATA) throw;
    }
    for (auto& device : devices) {
        if (device.mac.empty()) continue;
        const auto match = std::ranges::lower_bound(previous.devices, device.address, {}, &Device::address);
        if (match == previous.devices.end() || match->address != device.address || match->mac != device.mac) continue;
        device.ports = std::move(match->ports);
        device.udp_ports = std::move(match->udp_ports);
        device.tcp_checked_at = match->tcp_checked_at;
        device.udp_checked_at = match->udp_checked_at;
        device.tcp_scope = std::move(match->tcp_scope);
        device.udp_scope = std::move(match->udp_scope);
    }
    ScanResults results{range_text(range), scan_time(), std::move(devices)};
    write_results(results);
    return results;
}

ScanResults save_details(ULONGLONG discovery, std::span<const PortResult> details) {
    const auto lock = lock_results();
    auto results = load_results();
    if (results.discovered_at != discovery)
        fail(L"스캔 중 장비 목록이 갱신됐습니다. 목록을 다시 연 뒤 상세 스캔을 실행하세요.", ERROR_REVISION_MISMATCH);
    for (const auto& detail : details) {
        auto device = std::ranges::lower_bound(results.devices, detail.address, {}, &Device::address);
        if (device == results.devices.end() || device->address != detail.address) {
            if (results.devices.size() >= max_addresses)
                fail(L"최대 4,096개 장비의 스캔 결과를 저장할 수 있습니다.", ERROR_FILE_TOO_LARGE);
            Device added;
            added.address = detail.address;
            device = results.devices.insert(device, std::move(added));
        }
        if (detail.tcp && detail.checked_at >= device->tcp_checked_at) {
            device->ports = detail.tcp;
            device->tcp_checked_at = detail.checked_at;
            device->tcp_scope = detail.tcp_scope;
        }
        if (detail.udp && detail.checked_at >= device->udp_checked_at) {
            device->udp_ports = detail.udp;
            device->udp_checked_at = detail.checked_at;
            device->udp_scope = detail.udp_scope;
        }
    }
    write_results(results);
    return results;
}

std::vector<Device> discover(Range range, std::stop_token stop) {
    const DWORD count = range.last - range.first + 1;
    if (range.first > range.last || count > max_addresses ||
        !private_address(range.first) || !private_address(range.last))
        fail(L"내부망 IPv4 범위를 확인하세요.", ERROR_BAD_ARGUMENTS);
    std::vector<unsigned char> responded(count);
    std::atomic<DWORD> next{0};
    std::atomic<unsigned> workers_ready{0};
    {
        std::vector<std::jthread> workers;
        for (DWORD i = 0; i < std::min<DWORD>(32, count); ++i) {
            workers.emplace_back([&] {
                const HANDLE echo = IcmpCreateFile();
                if (echo == INVALID_HANDLE_VALUE) return;
                ++workers_ready;
                alignas(ICMP_ECHO_REPLY) unsigned char reply[sizeof(ICMP_ECHO_REPLY) + 16]{};
                const auto* response = reinterpret_cast<const ICMP_ECHO_REPLY*>(reply);
                while (!stop.stop_requested()) {
                    const auto index = next.fetch_add(1, std::memory_order_relaxed);
                    if (index >= count) break;
                    const auto ip = htonl(range.first + index);
                    if (IcmpSendEcho(echo, ip, nullptr, 0, nullptr, reply, sizeof(reply), 250) &&
                        response->Status == IP_SUCCESS && response->Address == ip)
                        responded[index] = 1;
                }
                IcmpCloseHandle(echo);
            });
        }
    }
    if (stop.stop_requested()) return {};
    if (!workers_ready) fail(L"IPv4 탐색을 시작할 수 없습니다.", ERROR_NETWORK_UNREACHABLE);

    std::map<DWORD, Device> devices;
    for (DWORD i = 0; i < count; ++i)
        if (responded[i]) devices[range.first + i].address = range.first + i;
    PMIB_IPNET_TABLE2 neighbors{};
    if (GetIpNetTable2(AF_INET, &neighbors) == NO_ERROR) {
        const std::unique_ptr<MIB_IPNET_TABLE2, decltype(&FreeMibTable)> owner(neighbors, FreeMibTable);
        for (ULONG i = 0; i < neighbors->NumEntries; ++i) {
            const auto& row = neighbors->Table[i];
            const auto ip = ntohl(row.Address.Ipv4.sin_addr.s_addr);
            if (ip < range.first || ip > range.last || row.IsUnreachable) continue;
            const auto mac = mac_text(row.PhysicalAddress, row.PhysicalAddressLength);
            if (mac.empty() || (row.State != NlnsReachable && !devices.contains(ip))) continue;
            auto& device = devices[ip];
            device.address = ip;
            if (device.mac.empty() || row.State == NlnsReachable) device.mac = mac;
        }
    }
    PMIB_UNICASTIPADDRESS_TABLE locals{};
    if (GetUnicastIpAddressTable(AF_INET, &locals) == NO_ERROR) {
        const std::unique_ptr<MIB_UNICASTIPADDRESS_TABLE, decltype(&FreeMibTable)> owner(locals, FreeMibTable);
        for (ULONG i = 0; i < locals->NumEntries; ++i) {
            const auto& row = locals->Table[i];
            const auto ip = ntohl(row.Address.Ipv4.sin_addr.s_addr);
            if (ip < range.first || ip > range.last || row.DadState != IpDadStatePreferred) continue;
            auto& device = devices[ip];
            device.address = ip;
            device.local = true;
            MIB_IF_ROW2 adapter{};
            adapter.InterfaceLuid = row.InterfaceLuid;
            if (GetIfEntry2(&adapter) == NO_ERROR) {
                device.mac = mac_text(adapter.PhysicalAddress, adapter.PhysicalAddressLength);
                if (adapter.InterfaceAndOperStatusFlags.HardwareInterface) {
                    if (adapter.Type == IF_TYPE_IEEE80211) device.link = Link::wireless;
                    if (adapter.Type == IF_TYPE_ETHERNET_CSMACD) device.link = Link::wired;
                }
            }
        }
    }
    PMIB_IPFORWARD_TABLE2 routes{};
    if (GetIpForwardTable2(AF_INET, &routes) == NO_ERROR) {
        const std::unique_ptr<MIB_IPFORWARD_TABLE2, decltype(&FreeMibTable)> owner(routes, FreeMibTable);
        for (ULONG i = 0; i < routes->NumEntries; ++i) {
            const auto& route = routes->Table[i];
            if (route.DestinationPrefix.PrefixLength != 0) continue;
            const auto ip = ntohl(route.NextHop.Ipv4.sin_addr.s_addr);
            if (const auto device = devices.find(ip); device != devices.end()) device->second.gateway = true;
        }
    }
    std::vector<Device> result;
    result.reserve(devices.size());
    wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = static_cast<DWORD>(std::size(computer));
    GetComputerNameW(computer, &length);
    for (auto& [ip, device] : devices) {
        if (stop.stop_requested()) return {};
        device.hostname = device.local ? Text(computer) : cached_hostname(ip);
        device.vendor = mac_vendor(device.mac);
        result.push_back(std::move(device));
    }
    return result;
}

std::vector<unsigned short> parse_ports(View input) {
    if (trim(input) == L"common") input = common_ports;
    std::bitset<65536> requested;
    for (;;) {
        const auto comma = input.find(L',');
        const auto segment = trim(input.substr(0, comma));
        const auto hyphen = segment.find(L'-');
        const auto first = decimal(trim(segment.substr(0, hyphen)), 65535);
        const auto last = hyphen == View::npos ? first : decimal(trim(segment.substr(hyphen + 1)), 65535);
        if (!first || first > last) fail(L"TCP 포트는 1–65535 범위에서 지정하세요.", ERROR_BAD_ARGUMENTS);
        for (auto port = first; port <= last; ++port) requested.set(port);
        if (comma == View::npos) break;
        input.remove_prefix(comma + 1);
    }
    std::vector<unsigned short> ports;
    ports.reserve(requested.count());
    for (unsigned port = 1; port < requested.size(); ++port)
        if (requested[port]) ports.push_back(static_cast<unsigned short>(port));
    return ports;
}

PortPlan detail_ports(View input) {
    input = trim(input);
    if (input == L"common") return {parse_ports(common_ports), parse_ports(udp_common_ports)};
    if (input.find(L':') == View::npos) return {parse_ports(input), {}};
    PortPlan plan;
    for (;;) {
        const auto separator = input.find(L';');
        const auto section = trim(input.substr(0, separator));
        const bool udp = section.starts_with(L"udp:");
        if (!udp && !section.starts_with(L"tcp:"))
            fail(L"tcp:80,443;udp:53처럼 프로토콜과 포트를 지정하세요.", ERROR_BAD_ARGUMENTS);
        auto& ports = udp ? plan.udp : plan.tcp;
        if (!ports.empty()) fail(L"TCP와 UDP 범위는 각각 한 번만 지정하세요.", ERROR_BAD_ARGUMENTS);
        auto spec = trim(section.substr(4));
        if (udp && spec == L"common") spec = udp_common_ports;
        ports = parse_ports(spec);
        if (separator == View::npos) return plan;
        input.remove_prefix(separator + 1);
    }
}

std::vector<unsigned short> scan_ports(DWORD ip, const std::vector<unsigned short>& ports, std::stop_token stop,
                                      Transport transport) {
    if (!private_address(ip)) fail(L"내부망 IPv4 주소를 입력하세요.", ERROR_BAD_ARGUMENTS);
    if (ports.empty() || stop.stop_requested()) return {};
    const Winsock winsock;
    const bool udp = transport == Transport::udp;
    std::vector<unsigned short> open;
    struct Socket {
        SOCKET value = INVALID_SOCKET;
        ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    };
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_addr.s_addr = htonl(ip);
    for (size_t offset = 0; offset < ports.size() && !stop.stop_requested(); offset += FD_SETSIZE) {
        Socket sockets[FD_SETSIZE];
        fd_set pending{}, errors{};
        const size_t count = std::min<size_t>(FD_SETSIZE, ports.size() - offset);
        for (size_t i = 0; i < count; ++i) {
            auto& socket = sockets[i].value;
            socket = ::socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, udp ? IPPROTO_UDP : IPPROTO_TCP);
            if (socket == INVALID_SOCKET) win_fail(L"포트 검사 소켓 열기", WSAGetLastError());
            u_long nonblocking = 1;
            if (ioctlsocket(socket, FIONBIO, &nonblocking) == SOCKET_ERROR)
                win_fail(L"포트 검사 소켓 설정", WSAGetLastError());
            destination.sin_port = htons(ports[offset + i]);
            if (connect(socket, reinterpret_cast<sockaddr*>(&destination), sizeof(destination)) == 0) {
                if (!udp) {
                    open.push_back(ports[offset + i]);
                    continue;
                }
                std::array<char, 48> request{};
                const auto probe = udp_probe(ports[offset + i], request);
                if (send(socket, probe.data(), static_cast<int>(probe.size()), 0) == SOCKET_ERROR) continue;
                FD_SET(socket, &pending);
                FD_SET(socket, &errors);
            } else if (!udp && WSAGetLastError() == WSAEWOULDBLOCK) {
                FD_SET(socket, &pending);
                FD_SET(socket, &errors);
            }
        }
        const auto deadline = GetTickCount64() + (udp ? 1100 : 600);
        while (pending.fd_count && !stop.stop_requested()) {
            const auto now = GetTickCount64();
            if (now >= deadline) break;
            const auto wait = static_cast<long>(std::min<ULONGLONG>(deadline - now, 100));
            timeval timeout{0, wait * 1000};
            auto ready = pending;
            auto failed = errors;
            const auto status = select(0, udp ? &ready : nullptr, udp ? nullptr : &ready, &failed, &timeout);
            if (status == SOCKET_ERROR) win_fail(L"포트 응답 확인", WSAGetLastError());
            if (status == 0) continue;
            for (size_t i = 0; i < count; ++i) {
                const auto socket = sockets[i].value;
                if (FD_ISSET(socket, &ready)) {
                    if (udp) {
                        char response[1500];
                        if (recv(socket, response, sizeof(response), 0) != SOCKET_ERROR || WSAGetLastError() == WSAEMSGSIZE)
                            open.push_back(ports[offset + i]);
                    } else {
                        int error = 0, size = sizeof(error);
                        if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 && !error)
                            open.push_back(ports[offset + i]);
                    }
                } else if (!FD_ISSET(socket, &failed)) continue;
                FD_CLR(socket, &pending);
                FD_CLR(socket, &errors);
            }
        }
    }
    if (stop.stop_requested()) return {};
    std::ranges::sort(open);
    return open;
}

PortResult scan_detail(DWORD ip, const PortPlan& plan, std::stop_token stop) {
    const auto scope = [](const std::vector<unsigned short>& ports) {
        Text text;
        for (size_t i = 0; i < ports.size(); ++i) {
            if (!text.empty()) text += L',';
            const auto first = ports[i];
            text += number(first);
            while (i + 1 < ports.size() && ports[i] + 1 == ports[i + 1]) ++i;
            if (ports[i] != first) text += L"-" + number(ports[i]);
        }
        return text;
    };
    PortResult result{ip, {}, {}, 0, {}, {}};
    if (!plan.tcp.empty()) {
        result.tcp = scan_ports(ip, plan.tcp, stop);
        result.tcp_scope = scope(plan.tcp);
    }
    if (!plan.udp.empty() && !stop.stop_requested()) {
        result.udp = scan_ports(ip, plan.udp, stop, Transport::udp);
        result.udp_scope = scope(plan.udp);
    }
    result.checked_at = scan_time();
    return result;
}

Text port_text(const std::vector<unsigned short>& ports) {
    Text value;
    for (const auto port : ports) {
        if (!value.empty()) value += L", ";
        value += number(port);
    }
    return value;
}

} // namespace sysinfo::network
