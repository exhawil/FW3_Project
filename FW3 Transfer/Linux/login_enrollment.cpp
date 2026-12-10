#include "login_enrollment.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <poll.h>
#include <pwd.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

namespace fw3::transfer::linux_host {
namespace {
constexpr auto runtime = "/run/fw3-transfer-login";
constexpr auto socketPath = "/run/fw3-transfer-login/enroll.sock";
constexpr auto commandPath = "/run/fw3-transfer-login/enroll";

sockaddr_un endpoint() {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::ranges::copy(std::string_view(socketPath), address.sun_path);
    return address;
}

std::filesystem::path registry() { return data_directory() / "enrolled-viewers"; }

void save(const std::vector<std::string>& keys) {
    auto path = registry();
    auto staged = path.string() + ".new";
    std::ofstream output(staged, std::ios::trunc);
    for (const auto& key : keys) output << key << '\n';
    output.close();
    if (!output) throw std::runtime_error("Could not save the viewer approval");
    std::filesystem::rename(staged, path);
}
}

LoginEnrollment::LoginEnrollment(std::string hostKey) : hostKey_(std::move(hostKey)) {
    const auto* directory = std::getenv("RUNTIME_DIRECTORY");
    const auto* accounts = std::getenv("FW3_SSH_ENROLL_USERS");
    if (!directory || std::string_view(directory) != runtime) return;
    std::ifstream input(registry());
    for (std::string key; input >> key;)
        if (valid_fingerprint(key)) viewers_.push_back(std::move(key));
    std::istringstream names(accounts ? accounts : "");
    for (std::string name; names >> name;) {
        const auto* account = getpwnam(name.c_str());
        if (!account || !account->pw_uid) throw std::runtime_error("Invalid SSH enrollment account");
        owners_.push_back(account->pw_uid);
    }
    if (owners_.empty()) return;
    Fd listener(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    const auto address = endpoint();
    unlink(socketPath);
    if (listener.get() < 0 || bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 ||
        chmod(socketPath, 0666) < 0 || listen(listener.get(), 8) < 0)
        throw std::runtime_error("Could not start SSH viewer enrollment");
    unlink(commandPath);
    std::filesystem::create_symlink(std::filesystem::canonical("/proc/self/exe"), commandPath);
    socket_.emplace(std::move(listener));
}

LoginEnrollment::~LoginEnrollment() {
    if (fd() >= 0) {
        unlink(commandPath);
        unlink(socketPath);
    }
}

void LoginEnrollment::receive() {
    Fd peer(accept4(fd(), nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC));
    if (peer.get() < 0) return;
    ucred credential{};
    socklen_t length = sizeof(credential);
    if (getsockopt(peer.get(), SOL_SOCKET, SO_PEERCRED, &credential, &length) < 0 ||
        std::ranges::find(owners_, credential.uid) == owners_.end()) return;
    pollfd incoming{peer.get(), POLLIN, 0};
    if (poll(&incoming, 1, 200) != 1 || !(incoming.revents & POLLIN)) return;
    std::array<char, 128> key{};
    const auto count = recv(peer.get(), key.data(), key.size(), MSG_TRUNC);
    const std::string_view id(key.data(), 64);
    if (count != static_cast<ssize_t>(key.size()) || !valid_fingerprint(id) ||
        std::string_view(key.data() + 64, 64) != hostKey_) return;
    if (std::ranges::find(viewers_, id) == viewers_.end()) {
        viewers_.emplace_back(id);
        try { save(viewers_); }
        catch (const std::exception&) { viewers_.pop_back(); return; }
    }
    send(peer.get(), hostKey_.data(), hostKey_.size(), MSG_NOSIGNAL);
}

std::string enroll_login_viewer(std::string_view key, std::string_view hostKey) {
    if (!valid_fingerprint(key) || !valid_fingerprint(hostKey)) throw std::runtime_error("Invalid enrollment key");
    const auto request = std::string(key) + std::string(hostKey);
    Fd socket(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
    const auto address = endpoint();
    if (socket.get() < 0 || connect(socket.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 ||
        send(socket.get(), request.data(), request.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(request.size()))
        throw std::runtime_error("SSH viewer enrollment is unavailable");
    pollfd response{socket.get(), POLLIN, 0};
    std::array<char, 64> fingerprint{};
    if (poll(&response, 1, 5000) != 1 || !(response.revents & POLLIN) ||
        recv(socket.get(), fingerprint.data(), fingerprint.size(), MSG_TRUNC) != static_cast<ssize_t>(fingerprint.size()))
        throw std::runtime_error("Linux has not authorized this SSH account to enroll viewers");
    const std::string result(fingerprint.data(), fingerprint.size());
    if (!valid_fingerprint(result)) throw std::runtime_error("Invalid login host key");
    return result;
}
}
