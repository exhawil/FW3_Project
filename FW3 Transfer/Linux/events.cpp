#include "host.hpp"

#include <glib-unix.h>
#include <sys/eventfd.h>
#include <cerrno>
#include <climits>
#include <algorithm>

namespace fw3::transfer::linux_host {

volatile std::sig_atomic_t stopping = 0;

namespace {
// The handler can run on a GLib/PipeWire thread, or just before the main
// thread enters poll. Keep a readable notification until dispatch.
volatile std::sig_atomic_t stopFd = -1;

void request_stop(int) {
    const int saved = errno;
    stopping = 1;
    const std::uint64_t one = 1;
    while (write(stopFd, &one, sizeof(one)) < 0 && errno == EINTR) {}
    errno = saved;
}
}

void install_signals() {
    static const Fd wake(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    if (wake.get() < 0) throw std::runtime_error("Cannot create shutdown event");
    stopFd = wake.get();
    g_unix_fd_add_full(G_PRIORITY_HIGH, wake.get(), G_IO_IN,
        [](int, GIOCondition, gpointer) -> gboolean { return G_SOURCE_REMOVE; }, nullptr, nullptr);
    struct sigaction action{};
    action.sa_handler = request_stop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, nullptr) || sigaction(SIGTERM, &action, nullptr))
        throw std::runtime_error("Cannot install shutdown handler");
    std::signal(SIGPIPE, SIG_IGN);
}

// Poll transport, PipeWire and the desktop bus together. A pending GLib
// callback must still give ready network descriptors a turn.
void wait_events(std::span<pollfd> events, Clock::time_point deadline) {
    auto* context = g_main_context_default();
    if (!g_main_context_acquire(context)) throw std::runtime_error("Desktop event loop already in use");
    const Handle<GMainContext, g_main_context_release> release(context);
    int priority{}, timeout{};
    const bool ready = g_main_context_prepare(context, &priority);
    static thread_local std::vector<GPollFD> fds(16);
    int count;
    for (;;) {
        count = g_main_context_query(context, priority, &timeout, fds.data(), fds.size());
        if (count + events.size() <= fds.size()) break;
        fds.resize(count + events.size());
    }
    for (std::size_t i = 0; i < events.size(); ++i) {
        events[i].revents = 0;
        fds[count + i] = {events[i].fd, static_cast<gushort>(events[i].events), 0};
    }
    if (ready || stopping) timeout = 0;
    else if (deadline != Clock::time_point::max()) {
        const auto ms = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        timeout = std::clamp<std::chrono::milliseconds::rep>(ms, 0, timeout < 0 ? INT_MAX : timeout);
    }
    if (g_poll(fds.data(), count + events.size(), timeout) < 0) {
        if (errno == EINTR) return;
        throw std::runtime_error(std::string("Poll failed: ") + std::strerror(errno));
    }
    for (std::size_t i = 0; i < events.size(); ++i) events[i].revents = fds[count + i].revents;
    if (g_main_context_check(context, priority, fds.data(), count)) g_main_context_dispatch(context);
}
} // namespace fw3::transfer::linux_host
