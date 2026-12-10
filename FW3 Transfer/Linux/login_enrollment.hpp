#pragma once

#include "host.hpp"

namespace fw3::transfer::linux_host {

class LoginEnrollment {
public:
    explicit LoginEnrollment(std::string hostKey);
    ~LoginEnrollment();
    int fd() const { return socket_ ? socket_->get() : -1; }
    void receive();
    const std::vector<std::string>& viewers() const { return viewers_; }
private:
    std::optional<Fd> socket_;
    std::vector<uid_t> owners_;
    std::vector<std::string> viewers_;
    std::string hostKey_;
};

std::string enroll_login_viewer(std::string_view key, std::string_view hostKey);
}
