#pragma once

#include "inventory.hpp"
#include <map>
#include <stop_token>

namespace sysinfo::network {

struct Range { DWORD first, last; };
struct Device {
    DWORD address = 0;
    Text mac, hostname;
    bool local = false;
    std::optional<std::vector<unsigned short>> ports;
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
std::vector<unsigned short> parse_ports(View input);
std::vector<unsigned short> scan_ports(DWORD address, const std::vector<unsigned short>& ports,
                                      std::stop_token stop = {});
Text port_text(const std::vector<unsigned short>& ports);

} // namespace sysinfo::network
