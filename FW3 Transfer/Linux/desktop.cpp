#include "host.hpp"

#include <cerrno>
#include <atomic>
#include <cmath>
#include <fcntl.h>
#include <iostream>
#include <mutex>
#include <set>

#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <linux/input-event-codes.h>
#include <pipewire/pipewire.h>
#include <spa/param/buffers.h>
#include <spa/param/tag-utils.h>
#include <spa/param/video/format-utils.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/stat.h>

namespace fw3::transfer::linux_host {
namespace {

constexpr auto portal = "org.freedesktop.portal.Desktop";
constexpr auto portalPath = "/org/freedesktop/portal/desktop";
constexpr auto remoteDesktop = "org.freedesktop.portal.RemoteDesktop";
constexpr auto screenCast = "org.freedesktop.portal.ScreenCast";
constexpr auto requestInterface = "org.freedesktop.portal.Request";
constexpr auto sessionInterface = "org.freedesktop.portal.Session";
constexpr auto mutterRemote = "org.gnome.Mutter.RemoteDesktop";
constexpr auto mutterRemotePath = "/org/gnome/Mutter/RemoteDesktop";
constexpr auto mutterSession = "org.gnome.Mutter.RemoteDesktop.Session";
constexpr auto mutterScreen = "org.gnome.Mutter.ScreenCast";
constexpr auto mutterScreenPath = "/org/gnome/Mutter/ScreenCast";
constexpr auto mutterScreenSession = "org.gnome.Mutter.ScreenCast.Session";
constexpr auto mutterStream = "org.gnome.Mutter.ScreenCast.Stream";
constexpr auto mutterDisplay = "org.gnome.Mutter.DisplayConfig";
constexpr auto mutterDisplayPath = "/org/gnome/Mutter/DisplayConfig";
constexpr auto screenSaver = "org.gnome.ScreenSaver";
constexpr auto screenSaverPath = "/org/gnome/ScreenSaver";
using Variant = Handle<GVariant, g_variant_unref>;
using Bus = Handle<GDBusConnection, g_object_unref>;

const spa_pod* capture_format(spa_pod_builder& builder, Dimensions size, std::optional<std::uint64_t> modifier) {
    spa_pod_frame object{};
    spa_pod_builder_push_object(&builder, &object, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&builder, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
                        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), 0);
    if (modifier) {
        spa_pod_builder_add(&builder, SPA_FORMAT_VIDEO_format, SPA_POD_Id(SPA_VIDEO_FORMAT_BGRx), 0);
        spa_pod_builder_prop(&builder, SPA_FORMAT_VIDEO_modifier, SPA_POD_PROP_FLAG_MANDATORY);
        spa_pod_builder_long(&builder, static_cast<std::int64_t>(*modifier));
    } else {
        spa_pod_builder_add(&builder, SPA_FORMAT_VIDEO_format,
            SPA_POD_CHOICE_ENUM_Id(5, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRx,
                                   SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_RGBx, SPA_VIDEO_FORMAT_RGBA), 0);
    }
    if (size.width) {
        const spa_rectangle dimensions{size.width, size.height};
        const spa_fraction variableRate{0, 1};
        const spa_fraction minimumRate{1, 1};
        const spa_fraction maximumRate{60, 1};
        spa_pod_builder_add(&builder, SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&dimensions),
            SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&variableRate),
            SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&maximumRate, &minimumRate, &maximumRate), 0);
    }
    return static_cast<const spa_pod*>(spa_pod_builder_pop(&builder, &object));
}

GVariant* empty_options() { return g_variant_new_array(G_VARIANT_TYPE("{sv}"), nullptr, 0); }

Variant call(GDBusConnection* bus, const char* path, const char* interface, const char* method,
             GVariant* arguments, const GVariantType* response = nullptr, const char* destination = portal) {
    GError* error{};
    Variant result(g_dbus_connection_call_sync(bus, destination, path, interface, method, arguments,
                    response, G_DBUS_CALL_FLAGS_NONE, 4000, nullptr, &error));
    Handle<GError, g_error_free> reason(error);
    if (!result) throw std::runtime_error(std::string(method) + ": " + (reason ? reason->message : "no reply"));
    return result;
}

struct Subscription {
    GDBusConnection* bus;
    guint id;
    ~Subscription() { g_dbus_connection_signal_unsubscribe(bus, id); }
};

bool screen_locked(GDBusConnection* bus) {
    if (!bus) return false;
    Variant result(g_dbus_connection_call_sync(bus, screenSaver, screenSaverPath, screenSaver, "GetActive",
        nullptr, G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr));
    gboolean active = false;
    if (result) g_variant_get(result.get(), "(b)", &active);
    return active;
}

std::string read_restore_token(const std::filesystem::path& path) {
    Fd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (file.get() < 0 && errno == ENOENT) return {};
    struct stat info{};
    if (file.get() < 0 || fstat(file.get(), &info) < 0 || !S_ISREG(info.st_mode) ||
        info.st_uid != geteuid() || (info.st_mode & 0077) || info.st_size <= 0 || info.st_size > 4096)
        throw std::runtime_error("Screen-sharing token must be a private regular file");
    std::string token(static_cast<std::size_t>(info.st_size), '\0');
    if (::read(file.get(), token.data(), token.size()) != static_cast<ssize_t>(token.size()) ||
        !g_utf8_validate(token.data(), token.size(), nullptr))
        throw std::runtime_error("Invalid screen-sharing token file");
    return token;
}

void save_restore_token(const std::filesystem::path& path, GVariant* response) {
    const char* token{};
    if (!g_variant_lookup(response, "restore_token", "&s", &token) || !*token) {
        if (unlink(path.c_str()) < 0 && errno != ENOENT)
            throw std::runtime_error("Cannot clear the expired screen-sharing token");
        std::cerr << "The desktop portal did not grant persistent screen sharing.\n";
        return;
    }
    const auto flags = static_cast<GFileSetContentsFlags>(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE);
    GError* error{};
    if (g_file_set_contents_full(path.c_str(), token, -1, flags, 0600, &error)) {
        std::cerr << "Saved permission to restore screen sharing.\n";
        return;
    }
    Handle<GError, g_error_free> reason(error);
    throw std::runtime_error(reason ? reason->message : "Cannot save the screen-sharing token");
}

Variant request(GDBusConnection* bus, const char* interface, const char* method,
                const std::string& session, const std::string& sessionToken = {},
                bool rememberSharing = false, const std::string& restoreToken = {}) {
    const std::string token = "fw3_" + std::to_string(g_random_int()) + "_" + std::to_string(g_random_int());
    std::string sender = g_dbus_connection_get_unique_name(bus) + 1;
    std::ranges::replace(sender, '.', '_');
    const auto path = std::string(portalPath) + "/request/" + sender + "/" + token;
    Variant reply;
    const Subscription subscription{bus, g_dbus_connection_signal_subscribe(bus, portal, requestInterface,
        "Response", path.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* data, gpointer user) {
            static_cast<Variant*>(user)->reset(g_variant_ref(data));
        }, &reply, nullptr)};
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(token.c_str()));
    const std::string_view operation(method);
    if (operation == "CreateSession")
        g_variant_builder_add(&options, "{sv}", "session_handle_token", g_variant_new_string(sessionToken.c_str()));
    if (operation == "SelectDevices") {
        g_variant_builder_add(&options, "{sv}", "types", g_variant_new_uint32(3));
        if (rememberSharing) {
            g_variant_builder_add(&options, "{sv}", "persist_mode", g_variant_new_uint32(2));
            if (!restoreToken.empty())
                g_variant_builder_add(&options, "{sv}", "restore_token", g_variant_new_string(restoreToken.c_str()));
        }
    }
    if (operation == "SelectSources") {
        g_variant_builder_add(&options, "{sv}", "types", g_variant_new_uint32(1));
        g_variant_builder_add(&options, "{sv}", "cursor_mode", g_variant_new_uint32(1));
    }
    auto* arguments = operation == "CreateSession" ? g_variant_new("(a{sv})", &options) :
                      operation == "Start" ? g_variant_new("(osa{sv})", session.c_str(), "", &options) :
                                             g_variant_new("(oa{sv})", session.c_str(), &options);
    auto handle = call(bus, portalPath, interface, method, arguments, G_VARIANT_TYPE("(o)"));
    const char* returnedPath{};
    g_variant_get(handle.get(), "(&o)", &returnedPath);
    if (path != returnedPath) {
        call(bus, returnedPath, requestInterface, "Close", nullptr);
        throw std::runtime_error("The desktop portal returned an unexpected request path");
    }
    const auto deadline = Clock::now() + 90s;
    const auto tick = g_timeout_add(250, [](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (!reply && !stopping && Clock::now() < deadline) g_main_context_iteration(nullptr, true);
    g_source_remove(tick);
    if (!reply) {
        call(bus, path.c_str(), requestInterface, "Close", nullptr);
        throw ConsentRequired(stopping ? "Host stopped" : "Screen-sharing approval timed out");
    }
    guint32 code{};
    GVariant* result{};
    g_variant_get(reply.get(), "(u@a{sv})", &code, &result);
    Variant response(result);
    if (code) {
        auto message = std::string("Desktop portal rejected ") + method;
        if (operation == "Start") throw ConsentRequired(message);
        if (operation == "CreateSession") message += ". Check that the desktop session is unlocked.";
        throw std::runtime_error(message);
    }
    return response;
}

int extended_key(unsigned scan) {
    switch (scan) {
    case 0x1c: return KEY_KPENTER;
    case 0x1d: return KEY_RIGHTCTRL;
    case 0x35: return KEY_KPSLASH;
    case 0x37: return KEY_SYSRQ;
    case 0x38: return KEY_RIGHTALT;
    case 0x47: return KEY_HOME;
    case 0x48: return KEY_UP;
    case 0x49: return KEY_PAGEUP;
    case 0x4b: return KEY_LEFT;
    case 0x4d: return KEY_RIGHT;
    case 0x4f: return KEY_END;
    case 0x50: return KEY_DOWN;
    case 0x51: return KEY_PAGEDOWN;
    case 0x52: return KEY_INSERT;
    case 0x53: return KEY_DELETE;
    case 0x5b: return KEY_LEFTMETA;
    case 0x5c: return KEY_RIGHTMETA;
    case 0x5d: return KEY_COMPOSE;
    default: return 0;
    }
}

} // namespace

bool desktop_locked() {
    Bus bus(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr));
    return screen_locked(bus.get());
}

void wait_for_desktop() {
    Bus bus(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr));
    if (!bus) return;
    bool locked = false;
    const Subscription subscription{bus.get(), g_dbus_connection_signal_subscribe(bus.get(), screenSaver,
        screenSaver, "ActiveChanged", screenSaverPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* data, gpointer user) {
            gboolean active{};
            g_variant_get(data, "(b)", &active);
            *static_cast<bool*>(user) = active;
        }, &locked, nullptr)};
    locked = screen_locked(bus.get());
    if (!locked) return;
    std::cerr << "Waiting for the desktop to unlock.\n";
    const auto tick = g_timeout_add(250, [](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (locked && !stopping) g_main_context_iteration(nullptr, true);
    g_source_remove(tick);
}

struct Desktop::State {
    Bus bus;
    std::string session;
    std::string remoteStream;
    guint closedSignal{};
    guint monitorsChangedSignal{};
    std::uint32_t node{};
    int logicalWidth{}, logicalHeight{};
    std::atomic<double> virtualScale{1.0};
    std::shared_ptr<bool> logicalLayout{std::make_shared<bool>(true)};
    Fd wake{eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)};
    pw_thread_loop* loop{};
    pw_context* context{};
    pw_core* core{};
    pw_stream* stream{};
    spa_hook streamListener{}, coreListener{};
    spa_video_info_raw format{};
    bool loopStarted{};
    std::string captureError;
    bool dmaBufferError{};
    bool closed{};
    std::mutex mutex;
    Frame latest;
    using MappedPixels = std::shared_ptr<const unsigned char>;
    struct CaptureBuffer {
        MappedPixels memory;
        std::shared_ptr<const DmaBuffer> dma;
    };
    std::vector<pw_buffer*> heldDma;
    Dimensions requestedSize;
    pw_buffer* latestBuffer{};
    pw_buffer* consumerBuffer{};
    unsigned mappedBuffers{};
    bool mapCaptureBuffers{}, reportedMappedCapture{}, allowDma{};
    bool available{};
    unsigned sequence{};
    std::set<int> keys, buttons;
    int wheelRemainder[2]{};

    void start_pipewire(Fd fd, Dimensions size = {}, std::span<const std::uint64_t> modifiers = {});
    bool mutter() const { return !remoteStream.empty(); }

    ~State() {
        if (loopStarted) pw_thread_loop_stop(loop);
        if (stream) pw_stream_destroy(stream);
        if (core) pw_core_disconnect(core);
        if (context) pw_context_destroy(context);
        if (loop) pw_thread_loop_destroy(loop);
        if (closedSignal) g_dbus_connection_signal_unsubscribe(bus.get(), closedSignal);
        if (monitorsChangedSignal) g_dbus_connection_signal_unsubscribe(bus.get(), monitorsChangedSignal);
        if (!session.empty() && !closed) {
            try {
                if (session.starts_with(mutterRemotePath))
                    call(bus.get(), session.c_str(), mutterSession, "Stop", nullptr, nullptr, mutterRemote);
                else call(bus.get(), session.c_str(), sessionInterface, "Close", nullptr);
            }
            catch (const std::exception&) {}
        }
    }

    void notify() const {
        const std::uint64_t value = 1;
        const auto result = write(wake.get(), &value, sizeof(value));
        (void)result;
    }

    void capture_error(std::string error) {
        std::lock_guard lock(mutex);
        captureError = std::move(error);
        notify();
    }

    void add_buffer(pw_buffer* buffer) {
        if (!buffer->buffer->n_datas) return;
        const auto& plane = buffer->buffer->datas[0];
        if (plane.type == SPA_DATA_DmaBuf && buffer->buffer->n_datas == 1 && plane.fd >= 0) {
            Fd fd(fcntl(static_cast<int>(plane.fd), F_DUPFD_CLOEXEC, 0));
            const auto bytes = fd.get() >= 0 ? lseek(fd.get(), 0, SEEK_END) : -1;
            if (bytes > 0 && static_cast<std::uint64_t>(bytes) <= UINT32_MAX) {
                // The descriptor survives PipeWire removing the buffer while VA-API is using it.
                buffer->user_data = new CaptureBuffer{{}, std::make_shared<DmaBuffer>(
                    DmaBuffer{std::move(fd), static_cast<std::uint32_t>(bytes), format.modifier})};
            }
            return;
        }
        if (!mapCaptureBuffers || plane.type != SPA_DATA_MemFd || plane.fd < 0 || !plane.maxsize ||
            (plane.flags & SPA_DATA_FLAG_DYNAMIC)) return;
        void* mapping = mmap(nullptr, plane.maxsize, PROT_READ, MAP_SHARED,
                             static_cast<int>(plane.fd), plane.mapoffset);
        if (mapping == MAP_FAILED) return;
        // The consumer can finish its read even if PipeWire removes the buffer during renegotiation.
        MappedPixels pixels(static_cast<const unsigned char*>(mapping),
            [size = plane.maxsize](const unsigned char* address) { munmap(const_cast<unsigned char*>(address), size); });
        buffer->user_data = new CaptureBuffer{std::move(pixels), {}};
        ++mappedBuffers;
    }

    void remove_buffer(pw_buffer* buffer) {
        if (latestBuffer == buffer) latestBuffer = nullptr;
        if (consumerBuffer == buffer) consumerBuffer = nullptr;
        if (buffer->user_data) {
            std::erase(heldDma, buffer);
            const std::unique_ptr<CaptureBuffer> storage(static_cast<CaptureBuffer*>(std::exchange(buffer->user_data, nullptr)));
            if (storage->memory) --mappedBuffers;
        }
    }

    void recycle_dma() {
        std::erase_if(heldDma, [&](pw_buffer* buffer) {
            if (static_cast<CaptureBuffer*>(buffer->user_data)->dma.use_count() != 1) return false;
            pw_stream_queue_buffer(stream, buffer);
            return true;
        });
    }

    void publish(const spa_video_info_raw& video) {
        latest.size = {video.size.width, video.size.height};
        latest.format = video.format;
        latest.sequence = sequence;
        latest.captured = Clock::now();
        available = true;
        notify();
    }

    void process() {
        recycle_dma();
        pw_buffer* current{};
        while (auto* next = pw_stream_dequeue_buffer(stream)) {
            if (current) pw_stream_queue_buffer(stream, current);
            current = next;
            ++sequence;
        }
        if (!current) return;
        const auto* buffer = current->buffer;
        const auto width = format.size.width;
        const auto height = format.size.height;
        if (buffer->n_datas && width && width <= 16384 && height && height <= 16384) {
            const auto& plane = buffer->datas[0];
            const auto row = width * 4;
            const auto* chunk = plane.chunk;
            if (plane.type == SPA_DATA_DmaBuf && chunk &&
                !(chunk->flags & (SPA_CHUNK_FLAG_CORRUPTED | SPA_CHUNK_FLAG_EMPTY))) {
                if (!allowDma) {
                    pw_stream_queue_buffer(stream, current);
                    return;
                }
                const auto* storage = static_cast<CaptureBuffer*>(current->user_data);
                const auto offset = std::uint64_t(plane.mapoffset) + chunk->offset;
                const auto needed = chunk->stride >= static_cast<int>(row)
                    ? std::uint64_t(chunk->stride) * (height - 1) + row : 0;
                std::lock_guard lock(mutex);
                if (storage && storage->dma->fd.get() >= 0 && needed && offset + needed <= storage->dma->size) {
                    latest.mappedPixels.reset();
                    latest.dma = storage->dma;
                    latest.dmaOffset = static_cast<std::uint32_t>(offset);
                    latest.stride = chunk->stride;
                    heldDma.push_back(current);
                    publish(format);
                    recycle_dma();
                    return;
                }
                dmaBufferError = true;
                notify();
                pw_stream_queue_buffer(stream, current);
                return;
            }
            if (plane.data && chunk && !(chunk->flags & (SPA_CHUNK_FLAG_CORRUPTED | SPA_CHUNK_FLAG_EMPTY)) &&
                chunk->stride >= static_cast<int>(row) && chunk->offset < plane.maxsize) {
                const auto required = std::uint64_t(chunk->stride) * (height - 1) + row;
                if (required <= plane.maxsize - chunk->offset && required <= chunk->size) {
                    const auto* pixels = static_cast<const unsigned char*>(plane.data) + chunk->offset;
                    std::lock_guard lock(mutex);
                    if (latestBuffer) pw_stream_queue_buffer(stream, std::exchange(latestBuffer, nullptr));
                    latest.mappedPixels.reset();
                    latest.dma.reset();
                    latest.stride = row;
                    // Keep two buffers available to Mutter while the latest and consumed frames are leased.
                    if (mappedBuffers >= 4 && current->user_data) {
                        const auto& mapping = static_cast<CaptureBuffer*>(current->user_data)->memory;
                        latest.mappedPixels = MappedPixels(mapping, mapping.get() + chunk->offset);
                        latest.stride = chunk->stride;
                        latestBuffer = std::exchange(current, nullptr);
                        if (!reportedMappedCapture) {
                            std::clog << "PipeWire capture using shared MemFd buffers\n";
                            reportedMappedCapture = true;
                        }
                    } else {
                        latest.pixels.resize(std::size_t(row) * height);
                        if (chunk->stride == static_cast<int>(row))
                            std::memcpy(latest.pixels.data(), pixels, latest.pixels.size());
                        else
                            for (unsigned y = 0; y < height; ++y)
                                std::memcpy(latest.pixels.data() + std::size_t(y) * row,
                                            pixels + std::size_t(y) * chunk->stride, row);
                    }
                    publish(format);
                }
            }
        }
        if (current) pw_stream_queue_buffer(stream, current);
    }

    void configure(const spa_pod* parameter) {
        if (spa_format_video_raw_parse(parameter, &format) < 0) return;
        unsigned char buffer[256]{};
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
        const bool dma = spa_pod_find_prop(parameter, nullptr, SPA_FORMAT_VIDEO_modifier) != nullptr;
        const auto* buffers = dma
            ? static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_DmaBuf),
                SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(8, 5, 8)))
            : static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemPtr) | (1 << SPA_DATA_MemFd))));
        pw_stream_update_params(stream, &buffers, 1);
    }

    void update_virtual_scale(const spa_pod* tag) {
        void* cursor{};
        spa_tag_info info{};
        while (spa_tag_parse(tag, &info, &cursor) > 0 && info.direction == SPA_DIRECTION_OUTPUT) {
            spa_dict dictionary{};
            if (spa_tag_info_parse(&info, &dictionary, nullptr) < 0 || dictionary.n_items > 32) continue;
            std::array<spa_dict_item, 32> items{};
            if (spa_tag_info_parse(&info, &dictionary, items.data()) < 0) continue;
            if (const auto* value = spa_dict_lookup(&dictionary, "org.gnome.scale")) {
                char* end{};
                const double scale = g_ascii_strtod(value, &end);
                if (end != value && !*end && std::isfinite(scale) && scale >= 1.0)
                    virtualScale.store(scale, std::memory_order_relaxed);
            }
        }
    }

    static void read_layout_mode(GVariant* state, bool& logical) {
        Variant properties(g_variant_get_child_value(state, 3));
        guint32 mode{};
        if (g_variant_lookup(properties.get(), "layout-mode", "u", &mode)) logical = mode == 1;
    }

    void refresh_layout_mode() {
        g_dbus_connection_call(bus.get(), mutterDisplay, mutterDisplayPath, mutterDisplay, "GetCurrentState",
            nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 4000, nullptr,
            [](GObject* object, GAsyncResult* result, gpointer data) {
                const std::unique_ptr<std::shared_ptr<bool>> layout(static_cast<std::shared_ptr<bool>*>(data));
                const Variant state(g_dbus_connection_call_finish(G_DBUS_CONNECTION(object), result, nullptr));
                if (state) read_layout_mode(state.get(), **layout);
            }, new std::shared_ptr<bool>(logicalLayout));
    }

    void send_input(const char* method, GVariant* arguments) {
        Variant body(g_variant_ref_sink(arguments));
        Handle<GDBusMessage, g_object_unref> message(g_dbus_message_new_method_call(
            mutter() ? mutterRemote : portal, mutter() ? session.c_str() : portalPath,
            mutter() ? mutterSession : remoteDesktop, method));
        g_dbus_message_set_body(message.get(), body.get());
        g_dbus_message_set_flags(message.get(), G_DBUS_MESSAGE_FLAGS_NO_REPLY_EXPECTED);
        GError* error{};
        const auto sent = g_dbus_connection_send_message(bus.get(), message.get(), G_DBUS_SEND_MESSAGE_FLAGS_NONE,
                                                        nullptr, &error);
        Handle<GError, g_error_free> reason(error);
        if (!sent) throw std::runtime_error(reason ? reason->message : "Could not send remote input");
    }

    void send_button(const char* method, int code, bool pressed) {
        if (mutter()) {
            const bool keyboard = std::string_view(method) == "NotifyKeyboardKeycode";
            send_input(method, keyboard ? g_variant_new("(ub)", guint32(code), gboolean(pressed)) :
                                          g_variant_new("(ib)", code, gboolean(pressed)));
        } else {
            send_input(method, g_variant_new("(o@a{sv}iu)", session.c_str(), empty_options(), code, guint32(pressed)));
        }
    }

    void update_button(std::set<int>& held, const char* method, int code, bool pressed) {
        if (pressed ? held.insert(code).second : held.erase(code) != 0) send_button(method, code, pressed);
    }
};

Desktop::Desktop() : state_(std::make_unique<State>()) {}
Desktop::~Desktop() = default;

void Desktop::start(bool rememberSharing) {
    auto& s = *state_;
    if (s.wake.get() < 0) throw std::runtime_error("Cannot create the capture event");
    GError* error{};
    s.bus.reset(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error));
    Handle<GError, g_error_free> reason(error);
    if (!s.bus) throw std::runtime_error(reason ? reason->message : "Desktop session bus unavailable");
    const auto sessionToken = "fw3_" + std::to_string(g_random_int());
    const auto created = request(s.bus.get(), remoteDesktop, "CreateSession", {}, sessionToken);
    const char* path{};
    if (!g_variant_lookup(created.get(), "session_handle", "&s", &path) || !g_variant_is_object_path(path))
        throw std::runtime_error("The desktop portal returned no session");
    s.session = path;
    s.closedSignal = g_dbus_connection_signal_subscribe(s.bus.get(), portal, sessionInterface, "Closed",
        s.session.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*, gpointer user) {
            auto& state = *static_cast<State*>(user);
            state.closed = true;
            state.notify();
        }, &s, nullptr);
    const auto tokenPath = rememberSharing ? data_directory() / "screen-sharing.token" : std::filesystem::path{};
    const auto restoreToken = rememberSharing ? read_restore_token(tokenPath) : std::string{};
    request(s.bus.get(), remoteDesktop, "SelectDevices", s.session, {}, rememberSharing, restoreToken);
    request(s.bus.get(), screenCast, "SelectSources", s.session);
    const auto started = request(s.bus.get(), remoteDesktop, "Start", s.session);
    guint32 devices{};
    if (!g_variant_lookup(started.get(), "devices", "u", &devices) || (devices & 3) != 3)
        throw ConsentRequired("The desktop portal did not grant keyboard and pointer control");
    Variant streams(g_variant_lookup_value(started.get(), "streams", G_VARIANT_TYPE("a(ua{sv})")));
    if (!streams || !g_variant_n_children(streams.get())) throw ConsentRequired("No desktop monitor was shared");
    if (rememberSharing) save_restore_token(tokenPath, started.get());
    GVariant* properties{};
    g_variant_get_child(streams.get(), 0, "(u@a{sv})", &s.node, &properties);
    Variant streamProperties(properties);
    g_variant_lookup(properties, "size", "(ii)", &s.logicalWidth, &s.logicalHeight);

    GUnixFDList* returnedFds{};
    error = nullptr;
    Variant remote(g_dbus_connection_call_with_unix_fd_list_sync(s.bus.get(), portal, portalPath, screenCast,
        "OpenPipeWireRemote", g_variant_new("(o@a{sv})", s.session.c_str(), empty_options()),
        G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 4000, nullptr, &returnedFds, nullptr, &error));
    reason.reset(error);
    Handle<GUnixFDList, g_object_unref> fds(returnedFds);
    if (!remote || !fds) throw std::runtime_error(reason ? reason->message : "PipeWire remote unavailable");
    int index{};
    g_variant_get(remote.get(), "(h)", &index);
    error = nullptr;
    Fd fd(g_unix_fd_list_get(fds.get(), index, &error));
    reason.reset(error);
    if (fd.get() < 0) throw std::runtime_error(reason ? reason->message : "Invalid PipeWire file descriptor");
    s.start_pipewire(std::move(fd));
}

void Desktop::start_remote_display(Dimensions size, std::span<const std::uint64_t> modifiers) {
    if (geteuid() == 0 || !size.width || !size.height)
        throw std::runtime_error("Remote desktop capture requires an unprivileged graphical session");
    auto& s = *state_;
    if (s.wake.get() < 0) throw std::runtime_error("Cannot create the capture event");
    GError* error{};
    s.bus.reset(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error));
    Handle<GError, g_error_free> reason(error);
    if (!s.bus) throw std::runtime_error(reason ? reason->message : "Desktop session bus unavailable");
    const auto created = call(s.bus.get(), mutterRemotePath, mutterRemote, "CreateSession", nullptr,
                              G_VARIANT_TYPE("(o)"), mutterRemote);
    const char* path{};
    g_variant_get(created.get(), "(&o)", &path);
    s.session = path;
    s.closedSignal = g_dbus_connection_signal_subscribe(s.bus.get(), mutterRemote, mutterSession, "Closed",
        s.session.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*, gpointer user) {
            auto& state = *static_cast<State*>(user);
            state.closed = true;
            state.notify();
        }, &s, nullptr);
    const auto idReply = call(s.bus.get(), s.session.c_str(), "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", mutterSession, "SessionId"), G_VARIANT_TYPE("(v)"), mutterRemote);
    GVariant* id{};
    g_variant_get(idReply.get(), "(v)", &id);
    Variant sessionId(id);
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "remote-desktop-session-id", sessionId.get());
    const auto screen = call(s.bus.get(), mutterScreenPath, mutterScreen, "CreateSession",
        g_variant_new("(a{sv})", &options), G_VARIANT_TYPE("(o)"), mutterScreen);
    g_variant_get(screen.get(), "(&o)", &path);
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "cursor-mode", g_variant_new_uint32(0));
    const auto stream = call(s.bus.get(), path, mutterScreenSession, "RecordVirtual",
        g_variant_new("(a{sv})", &options), G_VARIANT_TYPE("(o)"), mutterScreen);
    g_variant_get(stream.get(), "(&o)", &path);
    s.remoteStream = path;
    const Subscription ready{s.bus.get(), g_dbus_connection_signal_subscribe(s.bus.get(), mutterScreen,
        mutterStream, "PipeWireStreamAdded", s.remoteStream.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* data, gpointer user) {
            g_variant_get(data, "(u)", static_cast<guint32*>(user));
        }, &s.node, nullptr)};
    call(s.bus.get(), s.session.c_str(), mutterSession, "Start", nullptr, nullptr, mutterRemote);
    const auto deadline = Clock::now() + 8s;
    const auto tick = g_timeout_add(200, [](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (!s.node && !s.closed && !stopping && Clock::now() < deadline) g_main_context_iteration(nullptr, true);
    g_source_remove(tick);
    if (!s.node || s.closed) throw std::runtime_error("Mutter did not start the remote screen stream");
    s.monitorsChangedSignal = g_dbus_connection_signal_subscribe(s.bus.get(), mutterDisplay, mutterDisplay,
        "MonitorsChanged", mutterDisplayPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*, gpointer user) {
            static_cast<State*>(user)->refresh_layout_mode();
        }, &s, nullptr);
    s.refresh_layout_mode();
    s.start_pipewire(Fd{}, size, modifiers);
}

void Desktop::State::start_pipewire(Fd fd, Dimensions size, std::span<const std::uint64_t> modifiers) {
    auto& s = *this;
    s.mapCaptureBuffers = size.width == 3840 && size.height == 2160;
    s.allowDma = !modifiers.empty();
    s.requestedSize = size;
    if (s.allowDma) s.heldDma.reserve(8);
    pw_init(nullptr, nullptr);
    s.loop = pw_thread_loop_new("fw3-capture", nullptr);
    if (s.loop) s.context = pw_context_new(pw_thread_loop_get_loop(s.loop), nullptr, 0);
    if (s.context) s.core = fd.get() >= 0 ? pw_context_connect_fd(s.context, fd.release(), nullptr, 0)
                                         : pw_context_connect(s.context, nullptr, 0);
    if (!s.core) throw std::runtime_error("Cannot connect to the desktop PipeWire server");
    static const auto coreEvents = [] {
        pw_core_events events{};
        events.version = PW_VERSION_CORE_EVENTS;
        events.error = [](void* user, std::uint32_t id, int, int result, const char* message) {
            if (id == PW_ID_CORE && result < 0) static_cast<State*>(user)->capture_error(message);
        };
        return events;
    }();
    pw_core_add_listener(s.core, &s.coreListener, &coreEvents, &s);
    s.stream = pw_stream_new(s.core, "FW3 Transfer remote screen",
                             pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture", nullptr));
    if (!s.stream) throw std::runtime_error("Cannot create the PipeWire capture stream");
    static const auto streamEvents = [] {
        pw_stream_events events{};
        events.version = PW_VERSION_STREAM_EVENTS;
        events.process = [](void* user) { static_cast<State*>(user)->process(); };
        events.add_buffer = [](void* user, pw_buffer* buffer) { static_cast<State*>(user)->add_buffer(buffer); };
        events.remove_buffer = [](void* user, pw_buffer* buffer) { static_cast<State*>(user)->remove_buffer(buffer); };
        events.param_changed = [](void* user, std::uint32_t id, const spa_pod* parameter) {
            if (!parameter) return;
            auto& state = *static_cast<State*>(user);
            if (id == SPA_PARAM_Format) state.configure(parameter);
            if (id == SPA_PARAM_Tag && state.mutter()) state.update_virtual_scale(parameter);
        };
        events.state_changed = [](void* user, pw_stream_state previous, pw_stream_state state, const char* error) {
            if (state == PW_STREAM_STATE_ERROR || (state == PW_STREAM_STATE_UNCONNECTED &&
                                                   previous >= PW_STREAM_STATE_PAUSED))
                static_cast<State*>(user)->capture_error(error ? error : "PipeWire capture disconnected");
        };
        return events;
    }();
    pw_stream_add_listener(s.stream, &s.streamListener, &streamEvents, &s);
    unsigned char buffer[1024]{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    std::vector<const spa_pod*> formats;
    for (const auto modifier : modifiers) formats.push_back(capture_format(builder, size, modifier));
    formats.push_back(capture_format(builder, size, std::nullopt));
    const auto flags = static_cast<pw_stream_flags>(
        PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_INACTIVE);
    if (pw_stream_connect(s.stream, PW_DIRECTION_INPUT, s.node, flags, formats.data(),
                          static_cast<unsigned>(formats.size())) < 0 ||
        pw_thread_loop_start(s.loop) < 0) throw std::runtime_error("Cannot start PipeWire capture");
    s.loopStarted = true;
}

void Desktop::set_active(bool active) {
    auto& s = *state_;
    pw_thread_loop_lock(s.loop);
    const auto result = pw_stream_set_active(s.stream, active);
    if (!active) {
        std::lock_guard lock(s.mutex);
        if (s.latestBuffer) pw_stream_queue_buffer(s.stream, std::exchange(s.latestBuffer, nullptr));
        s.available = false;
        s.latest = {};
    }
    pw_thread_loop_unlock(s.loop);
    if (result < 0) throw std::runtime_error("Could not change the PipeWire capture state");
}

bool Desktop::open() const {
    while (g_main_context_iteration(nullptr, false)) {}
    return !state_->closed;
}

int Desktop::fd() const { return state_->wake.get(); }

bool Desktop::take(Frame& frame) {
    auto& s = *state_;
    std::uint64_t value{};
    while (read(s.wake.get(), &value, sizeof(value)) < 0 && errno == EINTR) {}
    pw_thread_loop_lock(s.loop);
    const auto unlock = [](pw_thread_loop* loop) { pw_thread_loop_unlock(loop); };
    const std::unique_ptr<pw_thread_loop, decltype(unlock)> loopLock(s.loop, unlock);
    std::lock_guard lock(s.mutex);
    if (s.dmaBufferError) throw DmaCaptureUnavailable("Cannot read the negotiated PipeWire DMA-BUF descriptor");
    if (!s.captureError.empty()) throw std::runtime_error(s.captureError);
    if (s.closed) throw std::runtime_error("Desktop sharing ended");
    if (!s.available) return false;
    if (s.consumerBuffer) pw_stream_queue_buffer(s.stream, std::exchange(s.consumerBuffer, nullptr));
    s.consumerBuffer = std::exchange(s.latestBuffer, nullptr);
    std::swap(frame, s.latest);
    s.latest.mappedPixels.reset();
    s.latest.dma.reset();
    s.recycle_dma();
    s.available = false;
    return true;
}

void Desktop::use_shared_memory_capture() {
    auto& s = *state_;
    unsigned char buffer[512]{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    const auto* format = capture_format(builder, s.requestedSize, std::nullopt);
    pw_thread_loop_lock(s.loop);
    s.allowDma = false;
    s.latest.dma.reset();
    if (s.latestBuffer) pw_stream_queue_buffer(s.stream, std::exchange(s.latestBuffer, nullptr));
    s.available = false;
    s.dmaBufferError = false;
    s.recycle_dma();
    const int result = pw_stream_update_params(s.stream, &format, 1);
    pw_thread_loop_unlock(s.loop);
    if (result < 0) throw std::runtime_error("Cannot renegotiate PipeWire shared memory capture");
}

void Desktop::input(Message type, std::span<const char> data, Dimensions output, Dimensions source) {
    auto& s = *state_;
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(data[i]); };
    switch (type) {
    case Message::pointer: {
        // Mutter virtual streams take compositor coordinates while PipeWire delivers physical pixels.
        const double scale = s.mutter() && *s.logicalLayout ? s.virtualScale.load(std::memory_order_relaxed) : 1.0;
        const double width = s.logicalWidth > 0 ? s.logicalWidth : source.width / scale;
        const double height = s.logicalHeight > 0 ? s.logicalHeight : source.height / scale;
        const double x = std::min(read16(data), output.width - 1) * width / output.width;
        const double y = std::min(read16(data.subspan(2)), output.height - 1) * height / output.height;
        s.send_input("NotifyPointerMotionAbsolute", s.mutter() ? g_variant_new("(sdd)", s.remoteStream.c_str(), x, y) :
            g_variant_new("(o@a{sv}udd)", s.session.c_str(), empty_options(), s.node, x, y));
        break;
    }
    case Message::button: {
        constexpr std::array codes{BTN_LEFT, BTN_RIGHT, BTN_MIDDLE, BTN_SIDE, BTN_EXTRA};
        if (byte(0) < codes.size() && byte(1) <= 1)
            s.update_button(s.buttons, "NotifyPointerButton", codes[byte(0)], byte(1));
        break;
    }
    case Message::wheel: {
        if (byte(2) > 1) break;
        const auto axis = byte(2);
        auto& remainder = s.wheelRemainder[axis];
        const auto delta = static_cast<std::int16_t>(read16(data));
        remainder += axis ? delta : -delta;
        const auto steps = remainder / 120;
        remainder %= 120;
        if (steps) s.send_input("NotifyPointerAxisDiscrete", s.mutter() ? g_variant_new("(ui)", guint32(axis), steps) :
            g_variant_new("(o@a{sv}ui)", s.session.c_str(), empty_options(), guint32(axis), steps));
        break;
    }
    case Message::key: {
        if (byte(1) > 1 || byte(2) > 1) break;
        const auto scan = byte(0);
        const auto code = byte(1) ? extended_key(scan) : (scan <= 0x53 || scan == 0x56 ||
                                                         scan == 0x57 || scan == 0x58 ? scan : 0);
        if (code) s.update_button(s.keys, "NotifyKeyboardKeycode", code, byte(2));
        break;
    }
    case Message::linuxText: {
        if (!s.mutter() || data.empty() || data.size() > 1024 || byte(0) > 1) break;
        const char* position = data.data() + 1;
        const char* last = data.data() + data.size();
        if (!g_utf8_validate(position, last - position, nullptr)) break;
        for (const char* character = position; character < last; character = g_utf8_next_char(character))
            if (!g_unichar_isprint(g_utf8_get_char(character))) return;
        const auto type_key = [&](guint32 symbol) {
            s.send_input("NotifyKeyboardKeysym", g_variant_new("(ub)", symbol, TRUE));
            s.send_input("NotifyKeyboardKeysym", g_variant_new("(ub)", symbol, FALSE));
        };
        for (; position < last; position = g_utf8_next_char(position)) {
            const auto code = g_utf8_get_char(position);
            type_key(code <= 0xff ? code : 0x01000000 | code);
        }
        if (byte(0)) type_key(0xff0d); // XKB_KEY_Return
        break;
    }
    case Message::release: release_input(); break;
    default: break;
    }
}

void Desktop::release_input() {
    auto& s = *state_;
    for (const auto code : s.keys) s.send_button("NotifyKeyboardKeycode", code, false);
    for (const auto code : s.buttons) s.send_button("NotifyPointerButton", code, false);
    s.keys.clear();
    s.buttons.clear();
    std::ranges::fill(s.wheelRemainder, 0);
}

} // namespace fw3::transfer::linux_host
