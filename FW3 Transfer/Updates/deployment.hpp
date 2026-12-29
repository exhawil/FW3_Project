#pragma once
#include <filesystem>
#include <string>
#include <vector>
#include <stop_token>

namespace fw3::deploy {
namespace fs=std::filesystem;
struct Row {
    std::wstring app, local, server, status;
};
struct Report {
    std::vector<Row> rows;
    std::wstring message;
    bool ok{};
};
enum class Action { inspect, publish, importFolder, compare, dashboard, revoke, cancel, pilot, automatic };
Report run(const fs::path& data, Action action, const fs::path& source={});
bool has_key(const fs::path& data);
std::string issue_key(const fs::path& data,const std::string& peer);
bool watching(const fs::path&);
void watch(const fs::path&,bool);
void monitor(const fs::path&);
void activity(bool);
bool accept_key(const fs::path& data, std::string_view key);
}
