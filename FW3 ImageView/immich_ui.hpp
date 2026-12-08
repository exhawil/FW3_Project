#pragma once
#include "immich.hpp"
#include "Fw3Ui.hpp"
#include <atomic>
#include <condition_variable>
#include <thread>

namespace imageview::immich {
bool edit_profile(HWND owner, fw3::ui::Theme theme, Profile& profile);
bool login_dialog(HWND owner, fw3::ui::Theme theme, Credentials& credentials);
bool edit_query(HWND owner, fw3::ui::Theme theme, Query& query);
std::optional<size_t> choose_album(HWND owner, fw3::ui::Theme theme, const std::vector<Album>& albums);
fs::path pick_original_destination(HWND owner, const fs::path& filename);

class Worker {
public:
    using Completion = std::function<void()>;
    using Job = std::function<Completion(const Cancel&)>;
    using Failure = std::function<void(const wchar_t*)>;
private:
    struct Task {
        Job run;
        Failure fail;
        uint64_t generation;
    };
    HWND owner;
    UINT message;
    std::mutex mutex;
    std::condition_variable ready;
    std::atomic<uint64_t> generation{0};
    std::optional<Task> pending;
    Completion result;
    bool stopping = false;
    std::thread thread;
    void run();
public:
    Worker(HWND hwnd, UINT notify) : owner(hwnd), message(notify) {}
    ~Worker();
    void submit(Job job, Failure failure);
    void cancel();
    void collect();
};
}
