#pragma once
#include "Fw3Preview.hpp"
#include "Fw3PreviewProcess.hpp"
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>

namespace preview {
inline constexpr UINT readyMessage = WM_APP + 4;
struct Result {
    fw3::ui::PreviewImage image;
    std::vector<fw3::ui::PreviewEntry> entries;
    size_t total = 0;
    bool archive = false;
    const wchar_t* error = nullptr;
};

class Loader {
public:
    explicit Loader(HWND owner, std::filesystem::path programFiles = {}) : owner_(owner), root_(std::move(programFiles)) {}
    ~Loader();
    void select(std::filesystem::path path, SIZE size);
    void cancel();
    std::optional<Result> take();

private:
    struct Request { std::filesystem::path path; SIZE size; uint64_t revision; };
    HWND owner_;
    std::filesystem::path root_;
    std::mutex lock_;
    std::condition_variable changed_;
    fw3::preview::SelectionTiming timing_;
    std::optional<Request> pending_;
    std::optional<Result> result_;
    uint64_t revision_ = 0;
    HANDLE running_ = nullptr;
    bool stopping_ = false;
    std::thread thread_;

    void run();
    Result read(const Request& request);
    void invalidate_locked();
};
}
