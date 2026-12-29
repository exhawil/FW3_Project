#pragma once
#include "ai_channel.hpp"
#include <string_view>
#include <vector>

namespace fw3::guard::detection {
struct Entry {
    std::string id, site, host, file;
    unsigned width, height, score;
    bool html;
    Choice choice;
};
struct Snapshot {
    bool installed{}, enabled{}, cpu{};
    Status status = Status::stopped;
    uint64_t scans{}, hits{};
    std::vector<Entry> rows;
};
struct Learning {
    bool valid{}, personal{};
    unsigned total{}, ads{}, pending{};
    std::string last;
};
Learning parse_learning(std::string_view data);
Learning learning(bool train);
bool installed();
std::wstring extension_folder();
bool enabled();
bool enable(bool on);
Snapshot snapshot(bool countersOnly = false);
bool feedback(std::string_view id, Choice choice);
void refresh() noexcept;
HANDLE change_event();
HANDLE worker_handle();
void worker_exited();
bool changed(const Snapshot& prior);
void shutdown() noexcept;
bool running() noexcept;
bool eligible(std::string_view site, std::string_view host, std::string_view target);
bool blocked(std::string_view site, std::string_view host, std::string_view target) noexcept;
class Observer {
    std::string site_, host_, target_, tail_, anchor_;
    unsigned remaining_ = 0, images_ = 0;
    bool html_ = false, submitted_ = false;
    std::string skipTo_;
    void consume(std::string_view bytes);

  public:
    void begin(std::string_view site, std::string_view host, std::string_view target, bool html) noexcept;
    void finish() noexcept;
    void feed(std::string_view bytes) noexcept;
    void feed_original(std::string_view bytes, size_t offset, size_t injected) noexcept {
        // A generated style can exceed the entire analysis budget. Only count upstream bytes.
        if (!remaining_) return;
        if (offset > bytes.size() || injected > bytes.size() - offset) return;
        feed(bytes.substr(0, offset));
        feed(bytes.substr(offset + injected));
    }
};
} // namespace fw3::guard::detection
