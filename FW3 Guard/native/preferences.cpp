#include "preferences.hpp"
#include "proxy_journal.hpp"

#include <windows.h>

#include <algorithm>
#include <fstream>

namespace fw3::guard {
namespace {

bool valid_setting(std::string_view value) {
    return value.size() <= 4096 && std::ranges::all_of(value, [](unsigned char c) { return c >= 32 && c < 127; });
}

} // namespace

Preferences read_preferences() {
    Preferences result;
    const auto directory = guard_data_path();
    if (directory.empty()) return result;
    const auto file = directory / L"preferences.txt";
    std::error_code error;
    if (std::filesystem::file_size(file, error) > 20000 || error) return result;
    std::ifstream input(file);
    std::string line;
    while (std::getline(input, line)) {
        const auto equals = line.find('=');
        if (equals == line.npos) continue;
        const std::string_view key(line.data(), equals);
        const std::string value(line.substr(equals + 1));
        if (!valid_setting(value)) continue;
        if (key == "allow") result.protection.allowedHosts = value;
        else if (key == "inspect-host") result.protection.inspectHost = value;
        else if (key == "inspect-path") result.protection.pathPrefix = value;
        else if (key == "certificate") result.protection.certificate = value;
        else if (key == "theme" && value == "light") result.theme = ThemePreference::light;
        else if (key == "theme" && value == "dark") result.theme = ThemePreference::dark;
    }
    return result;
}

bool save_preferences(const Preferences& prefs) {
    const auto& p = prefs.protection;
    for (const auto* value : {&p.allowedHosts, &p.inspectHost, &p.pathPrefix, &p.certificate}) {
        if (!valid_setting(*value)) return false;
    }
    const auto directory = guard_data_path();
    if (directory.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return false;
    const auto file = directory / L"preferences.txt";
    const auto pending = directory / (L"preferences." + std::to_wstring(GetCurrentProcessId()) + L".pending");
    std::ofstream output(pending);
    output << "theme=" << (prefs.theme == ThemePreference::light ? "light" :
                           prefs.theme == ThemePreference::dark ? "dark" : "system")
           << "\nallow=" << p.allowedHosts << "\ninspect-host=" << p.inspectHost
           << "\ninspect-path=" << p.pathPrefix << "\ncertificate=" << p.certificate << '\n';
    output.close();
    if (output && MoveFileExW(pending.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(pending, error);
    return false;
}

} // namespace fw3::guard
