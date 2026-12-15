#pragma once
#include <memory>
#include <string>
#include <string_view>

namespace nexus {
struct Connection {
    std::wstring endpoint{L"127.0.0.1"};
    std::wstring port{L"18022"};
    std::wstring identity;
    std::wstring knownHosts;
    std::wstring hostKeyAlias;
};
struct Result { unsigned exitCode{}; std::wstring text; };
class ReadChannel {
public:
    ReadChannel();
    ~ReadChannel();
    Result run(const Connection& connection,std::wstring_view action,std::string_view input = {});
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
bool operation(std::wstring_view action) noexcept;
bool privileged(std::wstring_view action) noexcept;
Result run(const Connection& connection, std::wstring_view action, std::string_view input = {});
Result upload_logo(const Connection&,std::wstring_view file,std::string_view admin);
Result stage_release(const Connection& connection,std::wstring_view archive);
Result activate_release(const Connection& connection,std::wstring_view release);
std::wstring from_utf8(std::string_view value);
std::string to_utf8(std::wstring_view value);
std::string json_string(std::wstring_view value);
}
