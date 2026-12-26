#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windns.h>

#include "network_map.hpp"
#include "Fw3Data.hpp"

#include <algorithm>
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
constexpr DWORD profile_limit = 1024 * 1024;
constexpr DWORD max_addresses = 4096;
constexpr View common_ports = L"21,22,23,25,53,80,110,111,135,139,143,443,445,465,515,548,554,587,631,853,873,"
                              L"993,995,1433,1883,2049,3306,3389,5000,5001,5432,5900,6379,8000,8080,8443,8883,9100";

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

} // namespace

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
    const auto folder = fw3::data::directory(group);
    if (folder.empty()) fail(L"문서 폴더를 찾을 수 없습니다.", ERROR_PATH_NOT_FOUND);
    const Handle file(CreateFileW((folder / L"NetworkMap.bin").c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) {
        const auto error = GetLastError();
        if (absent(error)) return result;
        win_fail(L"네트워크 맵 설정 읽기", error);
    }
    LARGE_INTEGER size{};
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    if (!GetFileInformationByHandleEx(file.get(), FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 || size.QuadPart > profile_limit ||
        size.QuadPart % sizeof(wchar_t))
        fail(L"네트워크 맵 설정 파일을 읽을 수 없습니다.", ERROR_INVALID_DATA);
    Text data(static_cast<size_t>(size.QuadPart) / sizeof(wchar_t), L'\0');
    DWORD count{};
    if (!ReadFile(file.get(), data.data(), static_cast<DWORD>(size.QuadPart), &count, nullptr) || count != size.QuadPart)
        fail(L"네트워크 맵 설정 파일을 읽을 수 없습니다.", ERROR_READ_FAULT);
    std::wistringstream input(std::move(data));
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
            if (GetIfEntry2(&adapter) == NO_ERROR)
                device.mac = mac_text(adapter.PhysicalAddress, adapter.PhysicalAddressLength);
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

std::vector<unsigned short> scan_ports(DWORD ip, const std::vector<unsigned short>& ports, std::stop_token stop) {
    if (!private_address(ip)) fail(L"내부망 IPv4 주소를 입력하세요.", ERROR_BAD_ARGUMENTS);
    const Winsock winsock;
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
        fd_set writable{}, errors{};
        const size_t count = std::min<size_t>(FD_SETSIZE, ports.size() - offset);
        for (size_t i = 0; i < count; ++i) {
            auto& socket = sockets[i].value;
            socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (socket == INVALID_SOCKET) win_fail(L"TCP 소켓 열기", WSAGetLastError());
            u_long nonblocking = 1;
            if (ioctlsocket(socket, FIONBIO, &nonblocking) == SOCKET_ERROR)
                win_fail(L"TCP 소켓 설정", WSAGetLastError());
            destination.sin_port = htons(ports[offset + i]);
            if (connect(socket, reinterpret_cast<sockaddr*>(&destination), sizeof(destination)) == 0) {
                open.push_back(ports[offset + i]);
            } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
                FD_SET(socket, &writable);
                FD_SET(socket, &errors);
            }
        }
        const auto deadline = GetTickCount64() + 600;
        while (writable.fd_count && !stop.stop_requested()) {
            const auto now = GetTickCount64();
            if (now >= deadline) break;
            const auto wait = static_cast<long>(std::min<ULONGLONG>(deadline - now, 100));
            timeval timeout{0, wait * 1000};
            auto ready = writable;
            auto failed = errors;
            const auto status = select(0, nullptr, &ready, &failed, &timeout);
            if (status == SOCKET_ERROR) win_fail(L"TCP 연결 확인", WSAGetLastError());
            if (status == 0) continue;
            for (size_t i = 0; i < count; ++i) {
                const auto socket = sockets[i].value;
                if (FD_ISSET(socket, &ready)) {
                    int error = 0, size = sizeof(error);
                    if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 && !error)
                        open.push_back(ports[offset + i]);
                } else if (!FD_ISSET(socket, &failed)) continue;
                FD_CLR(socket, &writable);
                FD_CLR(socket, &errors);
            }
        }
    }
    if (stop.stop_requested()) return {};
    std::ranges::sort(open);
    return open;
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
