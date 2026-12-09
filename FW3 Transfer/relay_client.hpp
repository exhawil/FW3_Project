#pragma once

#include <winsock2.h>

#include "Relay/relay_wire.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace fw3::transfer::tunnel {

struct Settings {
    std::wstring host;
    unsigned port{};
    relay::Key key{};
    bool operator==(const Settings&) const = default;
};

bool valid_endpoint(std::wstring_view host, unsigned endpointPort) noexcept;
std::optional<Settings> read_settings(const std::filesystem::path& directory);
std::optional<Settings> read_client_settings(const std::filesystem::path& directory);
void save_settings(const std::filesystem::path& directory, const Settings& settings);
void save_hosted_settings(const std::filesystem::path& directory, const Settings& settings);
void clear_hosted_settings(const std::filesystem::path& directory);
void clear_settings(const std::filesystem::path& directory);

struct Connection {
    Connection() = default;
    Connection(Connection&& other) noexcept;
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection();

    SOCKET socket{INVALID_SOCKET};
    std::string peer;
    relay::Reply status{relay::Reply::unavailable};
    bool direct{};
    SOCKET release() noexcept;
};

Connection open(const Settings& settings, std::string_view identity, relay::Role role, relay::Service service,
                std::string_view peer, std::stop_token stop,
                std::chrono::milliseconds wait = std::chrono::seconds(55));

using Accepted = std::function<void(Connection&, const Settings&)>;
void listen(const std::filesystem::path& directory, std::string_view identity, relay::Service service,
            std::stop_token stop, const Accepted& accepted);
using PresenceChanged = std::function<void(std::string_view, std::optional<bool>)>;
void watch_presence(const Settings& settings, std::string_view identity, const std::vector<std::string>& contacts,
                    std::stop_token stop, const PresenceChanged& changed);

} // namespace fw3::transfer::tunnel
