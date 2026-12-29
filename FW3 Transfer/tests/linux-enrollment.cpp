// Run as root only in a disposable mount namespace with a private /run.
#include "../Linux/login_enrollment.hpp"
#include <sys/un.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/eventfd.h>
#include <pwd.h>
#include <cstdio>
#include <fstream>
#include <thread>
using namespace fw3::transfer::linux_host;
static void check(bool ok) {
    if (!ok) throw std::runtime_error("Linux enrollment test failed");
}
static Fd client(uid_t uid) {
    Fd socket(::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0));
    sockaddr_un dest{};
    dest.sun_family = AF_UNIX;
    std::strcpy(dest.sun_path, "/run/fw3-transfer-login/enroll.sock");
    check(seteuid(uid) == 0);
    const int status = connect(socket.get(), reinterpret_cast<sockaddr*>(&dest), sizeof(dest));
    check(seteuid(0) == 0 && status == 0);
    return socket;
}
static void dispatch(LoginEnrollment& service) {
    pollfd item{service.fd(), POLLIN, 0};
    check(poll(&item, 1, 2000) == 1 && item.revents & POLLIN);
    service.receive();
}
static void transmit(const Fd& socket, const std::string& data) {
    check(send(socket.get(), data.data(), data.size(), MSG_NOSIGNAL) == ssize_t(data.size()));
}
static bool approved(const Fd& socket, const std::string& host) {
    char response[64]{};
    return recv(socket.get(), response, sizeof(response), MSG_TRUNC) == 64 && std::string_view(response,64) == host;
}
int main() {
    alarm(12);
    check(std::getenv("FW3_ISOLATED_ENROLL_TEST") && !access("/run/fw3-transfer-login/test-only", F_OK));
    const auto account = getpwnam("nobody");
    check(account && account->pw_uid);
    const auto user = account->pw_uid;
    const std::string viewer(64,'a'), host(64,'b'), other(64,'c');
    const auto path = data_directory() / "enrolled-viewers";
    {
        LoginEnrollment service(host);
        const auto listener = service.fd();
        check(listener >= 0);
        auto rejected = client(0);
        dispatch(service);
        check(service.fd() == listener && !approved(rejected,host));
        auto slow = client(user);
        auto start = Clock::now();
        dispatch(service);
        check(service.fd() != listener);
        Fd input(eventfd(1, EFD_NONBLOCK));
        std::array<pollfd,2> fds{{{input.get(),POLLIN,0},{service.fd(),POLLIN,0}}};
        wait_events(fds);
        check(fds[0].revents & POLLIN && !fds[1].revents);
        auto us = std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        dispatch(service);
        check(service.fd()==listener && !approved(slow,host) && service.viewers().empty());
        std::printf("PASS input ready in %.1f us during %.1f ms silent client timeout\n",us,
            std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        auto run = [&](const std::string& packet, bool allowed) {
            auto peer = client(user);
            transmit(peer,packet);
            dispatch(service);
            dispatch(service);
            check(approved(peer,host)==allowed && service.fd()==listener);
        };
        run(viewer+other,false);
        run(viewer+host+"x",false);
        run(viewer,false);
        run(std::string(64,'z')+host,false);
        check(service.viewers().empty() && !std::filesystem::exists(path));
        auto staging=path.string()+".new";
        std::filesystem::create_directory(staging);
        run(viewer+host,false);
        check(service.viewers().empty() && !std::filesystem::exists(path));
        check(std::filesystem::remove(staging));
        // Hold the staging open on a FIFO and ensure the main thread stays free.
        check(mkfifo(staging.c_str(),0600)==0);
        auto blocked=client(user);
        transmit(blocked,viewer+host);
        dispatch(service);
        check(service.fd()!=listener);
        fds[1].fd=service.fd();
        wait_events(fds);
        check(fds[0].revents & POLLIN && !fds[1].revents && service.viewers().empty());
        // Release the writer, forcing a failed rename so the FIFO is never published.
        std::filesystem::create_directory(path);
        std::ifstream reader(staging);
        std::string record;
        check(bool(reader>>record) && record==viewer);
        dispatch(service);
        check(!approved(blocked,host) && service.viewers().empty());
        check(std::filesystem::remove(staging) && std::filesystem::remove(path));
        run(viewer+host,true);
        run(viewer+host,true);
        run(other+host,true);
        check(service.viewers()==std::vector<std::string>{viewer,other});
        std::puts("PASS credential, packet, blocked storage, rollback, duplicate and new registration");
    }
    LoginEnrollment restored(host);
    check(restored.viewers()==std::vector<std::string>{viewer,other});
    auto pending=client(user);
    dispatch(restored);
    std::puts("PASS registry reload and shutdown with pending request");
}
