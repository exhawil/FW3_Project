#pragma once
#include "inventory.hpp"

namespace sysinfo::wifi {
struct Radio {
    wchar_t ssid[133]{}, mac[18]{};
    int mhz{}, center{}, width{}, rssi{}, quality{}, phy{}, beacon{}, security{}, connected{};
    DWORD gateway{};
    int channel() const;
    int band() const { return mhz < 2500 ? 0 : mhz < 5925 ? 1 : 2; }
    int span() const { return width ? width : 20; }
};
struct SharedBand {
    int low{}, high{};
    int width() const { return high-low; }
    explicit operator bool() const { return high>low; }
};
SharedBand shared(const Radio& a, const Radio& b);
struct ChannelLabel {
    Text text;
    bool center, shared;
};
struct Item {
    Radio radio;
    Text vendor;
    int overlaps{};
    Text summary{};
    unsigned shared_channels{};
    std::vector<ChannelLabel> channels{};
    Text cell(int col) const;
    Text details() const;
};
struct Snapshot {
    ULONGLONG time{};
    std::vector<Item> items;
    Text details(size_t index) const;
};
Snapshot load();
Snapshot scan();
}
