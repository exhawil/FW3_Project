#pragma once

#include "transfer.hpp"
#include <array>

namespace fw3::transfer::folder_sync {

inline constexpr unsigned short port = 47647;

struct Settings {
    fs::path folder;
    std::string peer;
    std::string generation;
    bool enabled{};
};

Settings load(const fs::path& data);
void save(const fs::path& data, const Settings& settings);
Settings configure(const fs::path& data, const fs::path& folder, std::string peer);

enum class Status { progress, error, stopped };

class Engine {
public:
    Engine(fs::path data, Settings settings, std::function<void(std::wstring, Status)> status,
           std::function<void()> listening = {}, bool initiallyBusy = false);
    ~Engine();
    void set_address(std::wstring address, std::string presenceSession = {});
    void peer_announced();
    void set_busy(bool busy);
    void refresh();
    void stop();
private:
    struct State;
    std::unique_ptr<State> state_;
};

namespace detail {
using Digest = std::array<char, 32>;
struct Wire {
    std::function<void(std::span<const char>)> write;
    std::function<void(std::span<char>)> read;
};
using Session = std::function<void(Wire&, std::stop_token)>;
using Admit = std::function<void(Wire&, const std::function<void(std::stop_token)>&)>;
void listen(const fs::path& data, std::string_view peer, std::stop_token stop, const Admit& admit,
            const std::function<void()>& listening);
bool connect(const fs::path& data, std::wstring_view address, std::string_view peer, std::stop_token stop,
             const Session& session);
fs::path relative(std::string_view path);
void validate_component(std::wstring_view name);
std::string digest_hex(const Digest& digest);
std::string manifest_key(std::string_view first, std::string_view second = {});
std::string nonce();
}

} // namespace fw3::transfer::folder_sync
