#pragma once

#include "host.hpp"

namespace fw3::transfer::linux_host {

class Presence {
public:
    Presence(EVP_PKEY* identity, std::string address, std::string name, bool login = false);
    ~Presence();
    void start();
    int socket() const;
    int network_changes() const;
    void receive();
    void network_changed();
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::linux_host
