#pragma once

#include "wifi_direct.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fw3::transfer {

namespace fs = std::filesystem;
inline constexpr unsigned port = 47639;

class Network {
public:
    Network();
    ~Network();
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;
};

struct Peer {
    std::wstring name, address;
    std::string session;
    bool online{true};
    std::string deviceId;
    bool android{};
    std::wstring appVersion;
    bool wifiDirect{};
    bool hasApps{};
    std::uint64_t presenceRevision{};
    bool departed{};
    bool linuxDevice{};
    bool linuxLogin{};
};

struct PeerUpdate {
    bool accepted{}, changed{};
};

class PresenceSessions {
public:
    PeerUpdate merge(std::vector<Peer>& peers, const Peer& event);

private:
    bool retired(const Peer& peer) const;
    void retire(const Peer& peer);
    std::deque<std::pair<std::string, std::string>> retired_;
};

bool same_peer(const Peer& first, const Peer& second);

struct WifiDirectOffer {
    std::string deviceId, session;
    std::wstring deviceName, linkLocal;
    std::uint64_t revision{};
    bool groupMember{};
};

class AdvertisedName {
public:
    explicit AdvertisedName(std::wstring name);
    ~AdvertisedName();
    void set(std::wstring name);
    void announce();
    void set_has_apps(bool available);
    void set_wifi_direct(std::wstring deviceName, std::wstring ssid);
private:
    struct State;
    std::unique_ptr<State> state_;
    friend struct Presence;
};

enum class Action { pause, resume, stop };
enum class TransferState { running, paused, stopped, disconnected };

class Control {
public:
    Control();
    ~Control();
    void request(Action action);
    std::stop_token token() const;
    bool paused() const;
    bool supports_remote() const;
    bool wait() const;
    void* pause_event() const;
    void set_remote_active(bool active) noexcept;
    bool remote_active() const noexcept;
    void pace(std::uint64_t bytes, std::uint64_t rate) const;
    void cancel();
private:
    struct State;
    std::unique_ptr<State> state_;
    friend struct ControlLink;
};

enum class ConnectionPath { lan, externalDirect, relay, wifiDirect, ethernet };
inline constexpr const wchar_t* connection_path_label(ConnectionPath path) {
    switch (path) {
    case ConnectionPath::externalDirect: return L"직접 연결";
    case ConnectionPath::relay: return L"중계";
    case ConnectionPath::lan: return L"LAN";
    case ConnectionPath::wifiDirect: return L"Wi-Fi Direct";
    case ConnectionPath::ethernet: return L"유선 연결";
    }
    return L"";
}

struct Offer {
    std::wstring address, name;
    std::uint64_t size;
    bool directory{};
    std::string deviceId;
    std::wstring sender;
    ConnectionPath path{ConnectionPath::lan};
};
struct BatchOffer {
    struct Item {
        std::wstring name;
        std::uint64_t size;
        bool directory;
    };
    std::wstring address, sender;
    std::string deviceId;
    std::vector<Item> items;
};
struct ProgressInfo {
    std::wstring file;
    std::uint64_t done, total, transferred;
    double currentRate, averageRate, elapsed;
    bool complete{};
};
struct Result {
    fs::path path;
    std::uint64_t bytes;
    std::uint64_t resumed;
    bool fileRenamed{};
};
using Progress = std::function<void(const ProgressInfo&)>;
using ControlUpdate = std::function<void(TransferState, bool remote)>;
struct SendOptions {
    std::shared_ptr<Control> control;
    ControlUpdate changed;
    std::uint64_t bytesPerSecond{};
    fs::path identityFolder;
    std::wstring senderName;
    std::string expectedDevice;
    std::function<void(unsigned)> retrying;
    unsigned reconnectAttempts{};
    bool relayFallback{};
    std::function<void(ConnectionPath)> connected;
    std::wstring lanFallbackAddress;
    std::optional<WifiDirectEndpoint> directEndpoint;
    std::function<void(std::string_view)> peerIdentified;
};
using BatchResult = std::function<void(size_t, const Result&)>;
using BatchStarted = std::function<void(size_t)>;
using ConnectionAlive = std::function<bool()>;
struct RelayInvitation {
    std::string peer;
    std::wstring name, address, server;
    unsigned port{};
    bool hosted{}, android{}, deployment{};
};
using RelayInvitationApproval = std::function<bool(const RelayInvitation&, std::stop_token, const ConnectionAlive&)>;
using RelayInvitationApply = std::function<bool(const RelayInvitation&, std::string_view, std::stop_token)>;
void listen_relay_invitations(const fs::path& identity, std::stop_token stop,
                              const RelayInvitationApproval& approve, const RelayInvitationApply& apply);
bool invite_relay_peer(const fs::path& identity, const RelayInvitation& offer, std::stop_token stop,
                       const std::function<std::string()>& issueKey);
struct Receiver {
    std::function<void()> ready;
    Progress progress;
    std::function<void(const Result&)> completed;
    std::function<void(std::wstring_view)> failed;
    AdvertisedName* name{};
    std::function<void(const Peer&)> peerChanged;
    std::function<void(std::shared_ptr<Control>, bool)> active;
    ControlUpdate changed;
    // The sender event is valid during the callback and signals closure or data sent before approval.
    std::function<std::vector<bool>(const std::shared_ptr<const BatchOffer>&, std::stop_token, void* senderEnded)> acceptBatch;
    std::function<void(const Offer&)> started;
    fs::path identityFolder;
    std::function<void(std::wstring_view)> discoveryFailed;
    std::function<void()> updatePublished;
    std::function<void(const WifiDirectOffer&)> wifiDirectChanged;
    std::function<void()> listening;
};

struct Error {
    std::wstring message;
    bool unavailable{}, interrupted{};
    std::optional<size_t> item;
};

fs::path data_folder();
fs::path extended_path(const fs::path& path);
std::string utf8(std::wstring_view value);
std::wstring wide(std::string_view value);
void write_durable_setting(const fs::path& path, std::string_view contents, bool replaceWhileRead = false);
void write_durable_setting(const fs::path& path, std::initializer_list<std::string_view> parts,
                           bool replaceWhileRead = false);
std::array<char, 32> file_sha256(const fs::path& file, std::uint64_t size, std::stop_token stop);
std::array<char, 32> file_sha256_handle(void* handle, std::uint64_t size, std::stop_token stop);

// The filename view is valid only during the visitor call.
void visit_directory(const fs::path& folder,
                     const std::function<void(std::wstring_view, std::uint32_t, std::uint64_t)>& visit);
inline constexpr size_t maximumPcName = 48;
bool valid_pc_name(std::wstring_view name);
std::wstring default_pc_name();
std::wstring read_pc_name(const fs::path& folder);
inline constexpr wchar_t pc_name_changed_message[] = L"FW3Transfer.PcNameChanged";
void save_pc_name(const fs::path& folder, std::wstring_view name);
std::wstring format_progress_bytes(double bytes);
std::optional<unsigned> parse_rate_limit(std::wstring_view value) noexcept;
std::vector<Peer> discover(std::stop_token stop = {}, std::span<const Peer> known = {},
                           std::vector<WifiDirectOffer>* offers = nullptr, const fs::path& identityFolder = {});
std::optional<WifiDirectOffer> query_wifi_direct_offer(std::wstring_view address, std::string_view expectedId,
                                                        std::stop_token stop, std::string_view expectedSession = {});
std::wstring scoped_wifi_direct_address(std::wstring_view linkLocal);
Result send(std::wstring_view address, const fs::path& source,
            std::stop_token stop = {}, const Progress& progress = {}, const SendOptions& options = {});
void send_batch(std::wstring_view address, const std::vector<fs::path>& paths, std::stop_token stop,
                const Progress& progress, const SendOptions& options, const BatchStarted& started,
                const BatchResult& completed);
void allow_image_job(const fs::path& identity, std::string_view peer, bool allow);
size_t run_image_job(std::wstring_view address, std::string_view peer, const fs::path& identity,
                     const fs::path& archive, const fs::path& destination, std::wstring_view format, std::stop_token stop);
void receive(const fs::path& folder, std::stop_token stop, const Receiver& callbacks);

} // namespace fw3::transfer
