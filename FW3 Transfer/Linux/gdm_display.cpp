#include "gdm_display.hpp"

#include <arpa/inet.h>
#include <openssl/rand.h>

namespace fw3::transfer::linux_host {
namespace {

using Variant = Handle<GVariant, g_variant_unref>;
constexpr auto gdm = "org.gnome.DisplayManager";
constexpr auto factoryPath = "/org/gnome/DisplayManager/RemoteDisplayFactory";
constexpr auto factory = "org.gnome.DisplayManager.RemoteDisplayFactory";
constexpr auto displays = "/org/gnome/DisplayManager/Displays";
constexpr auto remoteDisplay = "org.gnome.DisplayManager.RemoteDisplay";
constexpr auto logind = "org.freedesktop.login1";
constexpr auto logindPath = "/org/freedesktop/login1";

Variant request(GDBusConnection* bus, const char* service, const char* path, const char* interface,
                const char* method, GVariant* args, const GVariantType* type = nullptr) {
    GError* error{};
    Variant result(g_dbus_connection_call_sync(bus, service, path, interface, method, args, type,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, nullptr, &error));
    Handle<GError, g_error_free> reason(error);
    if (!result) throw std::runtime_error(std::string(method) + ": " + (reason ? reason->message : "no reply"));
    return result;
}

std::string random_remote_id() {
    std::array<unsigned char, 16> bytes{};
    if (RAND_bytes(bytes.data(), bytes.size()) != 1) throw std::runtime_error("Cannot create remote display ID");
    constexpr std::string_view alphabet = "0123456789abcdef";
    std::string id = "/org/fw3/Transfer/RemoteDisplay/";
    for (auto byte : bytes) {
        id += alphabet[byte >> 4];
        id += alphabet[byte & 15];
    }
    return id;
}
} // namespace

GdmDisplay::GdmDisplay(std::string_view peerAddress) : remoteId_(random_remote_id()) {
    in_addr ipv4{};
    const std::string address(peerAddress);
    if (inet_pton(AF_INET, address.c_str(), &ipv4) != 1)
        throw std::runtime_error("A valid IPv4 peer is required for remote login");
    GError* error{};
    bus_.reset(g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error));
    Handle<GError, g_error_free> reason(error);
    if (!bus_) throw std::runtime_error(reason ? reason->message : "System bus unavailable");
    const auto notify = [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*,
                           gpointer user) { *static_cast<bool*>(user) = true; };
    subscriptions_[0] = g_dbus_connection_signal_subscribe(bus_.get(), gdm, "org.freedesktop.DBus.ObjectManager",
        nullptr, displays, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, notify, &pending_, nullptr);
    subscriptions_[1] = g_dbus_connection_signal_subscribe(bus_.get(), gdm, "org.freedesktop.DBus.Properties",
        "PropertiesChanged", nullptr, remoteDisplay, G_DBUS_SIGNAL_FLAGS_NONE, notify, &pending_, nullptr);
    subscriptions_[2] = g_dbus_connection_signal_subscribe(bus_.get(), logind, "org.freedesktop.login1.Manager",
        nullptr, logindPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE, notify, &pending_, nullptr);
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "remote-id", g_variant_new_object_path(remoteId_.c_str()));
    g_variant_builder_add(&options, "{sv}", "hostname", g_variant_new_string(address.c_str()));
    request(bus_.get(), gdm, factoryPath, factory, "CreateRemoteDisplay", g_variant_new("(a{sv})", &options));
}

GdmDisplay::~GdmDisplay() {
    for (const auto subscription : subscriptions_) g_dbus_connection_signal_unsubscribe(bus_.get(), subscription);
    try {
        for (const auto& id : sessions()) {
            const auto active = describe(id);
            if (active && active->greeter)
                request(bus_.get(), logind, logindPath, "org.freedesktop.login1.Manager", "TerminateSession",
                        g_variant_new("(s)", id.c_str()));
        }
    } catch (const std::exception&) {
    }
}

bool GdmDisplay::changed() {
    while (g_main_context_iteration(nullptr, false)) {}
    return std::exchange(pending_, false);
}

std::vector<std::string> GdmDisplay::sessions() {
    const auto result = request(bus_.get(), gdm, displays, "org.freedesktop.DBus.ObjectManager",
        "GetManagedObjects", nullptr, G_VARIANT_TYPE("(a{oa{sa{sv}}})"));
    Variant objects(g_variant_get_child_value(result.get(), 0));
    std::vector<std::string> matching;
    GVariantIter iter;
    g_variant_iter_init(&iter, objects.get());
    const char* path{};
    GVariant* interfaces{};
    while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        Variant displayInterfaces(interfaces);
        Variant properties(g_variant_lookup_value(interfaces, remoteDisplay, G_VARIANT_TYPE_VARDICT));
        const char *id{}, *sessionId{};
        if (properties && g_variant_lookup(properties.get(), "RemoteId", "&o", &id) && remoteId_ == id &&
            g_variant_lookup(properties.get(), "SessionId", "&s", &sessionId) && *sessionId)
            matching.emplace_back(sessionId);
    }
    return matching;
}

std::optional<GdmSession> GdmDisplay::describe(std::string_view id) {
    const std::string value(id);
    // The display may disappear while GDM replaces the greeter.
    GError* error{};
    Variant session(g_dbus_connection_call_sync(bus_.get(), logind, logindPath,
        "org.freedesktop.login1.Manager", "GetSession", g_variant_new("(s)", value.c_str()),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, nullptr, &error));
    Handle<GError, g_error_free> reason(error);
    if (!session) return {};
    const char* path{};
    g_variant_get(session.get(), "(&o)", &path);
    error = nullptr;
    Variant result(g_dbus_connection_call_sync(bus_.get(), logind, path, "org.freedesktop.DBus.Properties",
        "GetAll", g_variant_new("(s)", "org.freedesktop.login1.Session"), G_VARIANT_TYPE("(a{sv})"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, nullptr, &error));
    reason.reset(error);
    if (!result) return {};
    Variant properties(g_variant_get_child_value(result.get(), 0));
    const char *type{}, *sessionClass{}, *service{}, *seatPath{}, *seatName{}, *userPath{};
    gboolean remote{};
    guint32 user{};
    if (!g_variant_lookup(properties.get(), "Remote", "b", &remote) || !remote ||
        !g_variant_lookup(properties.get(), "Type", "&s", &type) || std::string_view(type) != "wayland" ||
        !g_variant_lookup(properties.get(), "Class", "&s", &sessionClass) ||
        !g_variant_lookup(properties.get(), "Service", "&s", &service) ||
        !g_variant_lookup(properties.get(), "Seat", "(&s&o)", &seatName, &seatPath) || *seatName ||
        !g_variant_lookup(properties.get(), "User", "(u&o)", &user, &userPath) || !user) return {};
    const bool greeter = std::string_view(sessionClass) == "greeter" &&
                         std::string_view(service) == "gdm-launch-environment";
    if (!greeter && (std::string_view(sessionClass) != "user" || std::string_view(service) != "gdm-password"))
        return {};
    return GdmSession{value, static_cast<uid_t>(user), greeter};
}

std::optional<GdmSession> GdmDisplay::session() {
    std::optional<GdmSession> greeter;
    for (const auto& id : sessions()) {
        auto current = describe(id);
        if (!current) continue;
        if (!current->greeter) {
            userSession_ = id;
            return current;
        }
        greeter = std::move(current);
    }
    return userSession_.empty() ? greeter : std::nullopt;
}

} // namespace fw3::transfer::linux_host
