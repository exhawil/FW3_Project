#pragma once

#include "gdm_display.hpp"

namespace fw3::transfer::linux_host {

class SessionPipe {
public:
    explicit SessionPipe(Fd socket) : socket_(std::move(socket)) {}
    int fd() const { return socket_.get(); }
    Message receive(std::vector<char>& body);
    void send(Message type, std::span<const char> body = {});
    void send_frame(std::span<const char> body, const remote::TimedFrameHeader& timing);
private:
    void transfer(std::span<char> output);
    void transfer(std::span<const char> input);
    void header(Message type, std::size_t length);
    Fd socket_;
};

class SessionWorker {
public:
    SessionWorker(const GdmSession& session, Dimensions size, remote::Codec codec, unsigned rate, unsigned fps);
    ~SessionWorker();
    SessionWorker(const SessionWorker&) = delete;
    SessionWorker& operator=(const SessionWorker&) = delete;
    SessionPipe& pipe() { return *pipe_; }
private:
    std::unique_ptr<SessionPipe> pipe_;
    pid_t pid_{};
};

int run_session_worker(int fd, Dimensions size, remote::Codec codec, unsigned rate, unsigned fps);

} // namespace fw3::transfer::linux_host
