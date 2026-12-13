#pragma once
#include <filesystem>
#include <string>
#include <string_view>
namespace browser {
inline constexpr std::string_view origin = "chrome-extension://lkoidmmmmdjpinbjckmfcfhcckjkigkh/";
std::filesystem::path database();
std::string dispatch(const std::filesystem::path& path, std::string_view command);
int host();
}
