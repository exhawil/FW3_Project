#include "../Linux/host.hpp"
#include <glib.h>
#include <sys/socket.h>
#include <thread>
#include <cstdio>
using namespace fw3::transfer::linux_host;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("Linux event test failed");
}
static gboolean notify(gpointer value) {
    *static_cast<bool*>(value) = true;
    return G_SOURCE_REMOVE;
}

int main() {
    alarm(10);
    install_signals();
    int pair[2];
    check(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, pair) == 0);
    Fd receiver(pair[0]), sender(pair[1]);
    std::array<pollfd, 20> fds{};
    for (auto& fd : fds) fd.fd = -1;
    fds.back() = {receiver.get(), POLLIN, 0};
    auto drain = [&] {
        char byte{};
        check((fds.back().revents & POLLIN) && read(receiver.get(), &byte, 1) == 1 && byte == 'a');
    };
    wait_events(fds, Clock::time_point{});
    auto start = Clock::now();
    std::jthread connection([&] {
        std::this_thread::sleep_for(2200ms);
        check(write(sender.get(), "a", 1) == 1);
    });
    wait_events(fds);
    drain();
    auto elapsed = Clock::now() - start;
    check(elapsed >= 2200ms);
    std::printf("PASS single idle wait %.2f ms until socket data, 20 descriptors\n",
                std::chrono::duration<double,std::milli>(elapsed).count());
    bool dispatched{};
    g_idle_add(notify, &dispatched);
    check(write(sender.get(), "a", 1) == 1);
    wait_events(fds);
    check(dispatched);
    drain();
    dispatched = false;
    std::jthread bus([&] {
        std::this_thread::sleep_for(50ms);
        g_idle_add(notify, &dispatched);
    });
    while (!dispatched) wait_events(fds);
    check(!fds.back().revents);
    dispatched = false;
    g_timeout_add(25, notify, &dispatched);
    while (!dispatched) wait_events(fds);
    const auto deadline = Clock::now() + 33ms;
    wait_events(fds, deadline);
    check(Clock::now() >= deadline && !fds.back().revents);
    std::puts("PASS simultaneous GLib and socket, cross-thread callback, GLib timer, encoder deadline");
    std::jthread shutdown([] {
        std::this_thread::sleep_for(50ms);
        std::raise(SIGTERM);
    });
    while (!stopping) wait_events(fds);
    std::puts("PASS SIGTERM delivered to secondary thread wakes idle host");
}
