#pragma once

#include <windows.h>
#include <stop_token>
#include <string>
#include <string_view>

namespace fw3::transfer {

enum class AndroidDisplay { usbMirror, usbVirtual, wifiVirtual };

bool android_tools_available();
bool managed_android_tools_available();
bool android_pairing_available();
HANDLE install_android_tools();

struct AndroidPairingResult {
    bool paired{};
    std::wstring serial;
    std::wstring error;
};

AndroidPairingResult pair_android_wifi(std::wstring_view address, std::wstring_view code,
                                       std::wstring_view connection, std::stop_token stop = {});

// The caller owns the process handle.
HANDLE launch_android_display(bool console, AndroidDisplay display, HWND owner = nullptr, unsigned dpi = 240,
                             std::wstring_view serial = {});

}
