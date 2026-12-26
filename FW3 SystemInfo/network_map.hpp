#pragma once

#include "inventory.hpp"
#include <map>
#include <span>
#include <stop_token>

namespace sysinfo::network {

struct Range { DWORD first, last; };
enum class Link { unknown, wired, wireless };
enum class DeviceKind { unknown, local_pc, gateway, printer, storage, camera, mobile, access_point };

struct Device {
    DWORD address = 0;
    Text mac, hostname;
    bool local = false;
    std::optional<std::vector<unsigned short>> ports;
    Text vendor;
    bool gateway = false;
    Link link = Link::unknown;
    std::optional<std::vector<unsigned short>> udp_ports;
    ULONGLONG tcp_checked_at = 0, udp_checked_at = 0;
    Text tcp_scope, udp_scope;
};
struct Profile {
    Text range;
    std::map<Text, Text, OrdinalLess> names;
    Text name(const Device& device) const;
};

DWORD address(View input);
Text address_text(DWORD value);
Range parse_range(View input);
Text range_text(Range range);
Profile load_profile();
Profile save_range(Range range);
Profile save_name(View key, View name, std::optional<DWORD> previous_address = {});
std::vector<Device> discover(Range range, std::stop_token stop = {});
Text mac_vendor(View mac);
DeviceKind device_kind(const Device& device);
View kind_label(DeviceKind kind, bool localized);
View link_label(Link link, bool localized);
std::vector<unsigned short> parse_ports(View input);
struct PortPlan { std::vector<unsigned short> tcp, udp; };
struct PortResult {
    DWORD address;
    std::optional<std::vector<unsigned short>> tcp, udp;
    ULONGLONG checked_at;
    Text tcp_scope, udp_scope;
};
struct ScanResults {
    Text range;
    ULONGLONG discovered_at = 0;
    std::vector<Device> devices;
};
ScanResults load_results();
ScanResults save_discovery(Range range, std::vector<Device> devices);
ScanResults save_details(ULONGLONG discovery, std::span<const PortResult> results);
PortPlan detail_ports(View input);
enum class Transport { tcp, udp };
std::vector<unsigned short> scan_ports(DWORD address, const std::vector<unsigned short>& ports,
                                      std::stop_token stop = {}, Transport transport = Transport::tcp);
PortResult scan_detail(DWORD address, const PortPlan& plan, std::stop_token stop = {});
Text port_text(const std::vector<unsigned short>& ports);

} // namespace sysinfo::network
