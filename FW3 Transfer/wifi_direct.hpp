#pragma once

#include <chrono>
#include <functional>
#include <stop_token>
#include <string_view>

namespace fw3::transfer {

inline constexpr unsigned long wifi_direct_host_copydata = 0x46573357;
struct WifiDirectHostNotice {
    unsigned long process{};
    wchar_t deviceName[49]{}, ssid[33]{};
};

struct WifiDirectHostCallbacks {
    std::function<void(std::wstring_view name, std::wstring_view key, std::wstring_view ssid)> started;
    std::function<void(std::wstring_view address)> connected;
    std::function<void(std::wstring_view message)> connectionError;
    std::function<void()> peerChanged;
};

void run_wifi_direct_host(std::stop_token stop, const WifiDirectHostCallbacks& callbacks);
enum class WifiDirectClientResult { retry, refused };
WifiDirectClientResult run_wifi_direct_client(std::stop_token stop, std::wstring_view deviceName,
    const std::function<void(std::wstring_view)>& connected,
    const std::function<void(std::wstring_view, std::chrono::milliseconds)>& timing = {});

}
