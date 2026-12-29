#pragma once

#include "gdm_display.hpp"

#include <deque>

namespace fw3::transfer::linux_host {

class SessionPipe {
public:
    explicit SessionPipe(Fd socket) : socket_(std::move(socket)) {}
    int fd() const { return socket_.get(); }
    std::optional<Message> receive(std::span<const char>& body);
    Clock::time_point receive_deadline() const { return deadline_; }
    std::optional<Message> read_control(ControlStream& controls, std::vector<char>& body);
    void send(Message type, std::span<const char> body = {});
    void send_frame(std::span<const char> body, const remote::TimedFrameHeader& timing);
    bool accepts_control() const { return controls_.size() < controlLimit; }
    bool has_controls() const { return !controls_.empty(); }
    void queue_control(Message type, std::span<const char> body);
    void flush_controls();
private:
    static constexpr std::size_t controlLimit = 128;
    static constexpr std::size_t controlBodyLimit = ControlStream::maxBody;
    struct Control {
        std::array<char, 5 + controlBodyLimit> bytes;
        std::size_t size{}, sent{};
        ~Control();
    };
    std::array<char, 5> header_{};
    std::size_t headerUsed_{}, length_{}, received_{};
    std::vector<char> storage_;
    Clock::time_point deadline_{Clock::time_point::max()};
    void transfer(std::span<const char> input, std::span<const char> tail);
    Fd socket_;
    std::deque<Control> controls_;
};

class SessionWorker {
public:
    SessionWorker(const GdmSession& session, Dimensions size, unsigned rate, unsigned fps);
    ~SessionWorker();
    SessionWorker(const SessionWorker&) = delete;
    SessionWorker& operator=(const SessionWorker&) = delete;
    SessionPipe& pipe() { return *pipe_; }
private:
    std::unique_ptr<SessionPipe> pipe_;
    pid_t pid_{};
};

int run_session_worker(int fd, Dimensions size, unsigned rate, unsigned fps);

} // namespace fw3::transfer::linux_host
