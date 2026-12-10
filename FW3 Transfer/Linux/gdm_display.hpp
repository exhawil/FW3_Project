#pragma once

#include "host.hpp"

#include <gio/gio.h>
#include <sys/types.h>

namespace fw3::transfer::linux_host {

struct GdmSession {
    std::string id;
    uid_t user{};
    bool greeter{};
};

class GdmDisplay {
public:
    explicit GdmDisplay(std::string_view peerAddress);
    ~GdmDisplay();
    GdmDisplay(const GdmDisplay&) = delete;
    GdmDisplay& operator=(const GdmDisplay&) = delete;

    // Once GDM exposes a user session, a greeter with an earlier ID is ignored.
    std::optional<GdmSession> session();
    bool changed();

private:
    std::vector<std::string> sessions();
    std::optional<GdmSession> describe(std::string_view id);

    Handle<GDBusConnection, g_object_unref> bus_;
    std::string remoteId_;
    std::string userSession_;
    std::array<guint, 3> subscriptions_{};
    bool pending_{true};
};

} // namespace fw3::transfer::linux_host
