#pragma once

#include <winsock2.h>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>

namespace fw3::transfer::web_relay {

inline constexpr unsigned originPort = 47643;
inline constexpr std::wstring_view endpointPrefix = L"wss://";

bool valid_host(std::wstring_view host);
void save_cloudflare_configuration(const std::filesystem::path& directory, std::wstring_view contents,
                                   bool enableOnStartup = true);
SOCKET connect(std::wstring_view host, std::stop_token stop = {});
void serve(unsigned relayPort, std::stop_token stop, const std::function<void()>& ready = {});
void run_cloudflare(const std::filesystem::path& directory, std::stop_token stop,
                    const std::function<void(std::wstring)>& ready);

}
