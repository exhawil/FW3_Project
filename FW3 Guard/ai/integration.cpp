#include "ai_detection.hpp"
#include "proxy_journal.hpp"
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <fstream>
#include <chrono>

namespace fw3::guard {
// Exercise production observation, IPC, feedback and inference paths without changing user settings.
std::filesystem::path guard_data_path() {
    return std::filesystem::temp_directory_path() / ("FW3GuardTest-" + std::to_string(GetCurrentProcessId()));
}
void notify_filter_cache() {}
} // namespace fw3::guard

using namespace fw3::guard;
using namespace fw3::guard::detection;
void require(bool ok, std::source_location loc = std::source_location::current()) {
    if (!ok) throw std::runtime_error("AI test failed at line " + std::to_string(loc.line()));
}
template <class F> Snapshot wait_for(F ready) {
    for (int i = 0; i < 300; ++i) {
        auto s = snapshot();
        if (ready(s)) return s;
        if (s.status == Status::failed) throw std::runtime_error("AI worker unavailable");
        Sleep(30);
    }
    throw std::runtime_error("Timed out");
}
int main() try {
    if (Link{}.data) {
        std::cerr << "Active AI service, skipping isolated tests\n";
        return 77;
    }
    struct Cleanup {
        ~Cleanup() {
            shutdown();
            std::error_code ec;
            for (auto file : {"ai.enabled", "ai-feedback.txt"})
                std::filesystem::remove(guard_data_path() / file, ec);
            std::filesystem::remove(guard_data_path(), ec);
        }
    } cleanup;
    require(!enabled() && installed() && enable(true));
    require(!eligible("account.example", "cdn.example", "/logo.png"));
    require(!eligible("news.example", "images.example", "/checkout/card.png"));
    require(!eligible("news.example", "images.example", "/LOGIN"));
    require(!eligible("", "images.example", "/image.png"));
    refresh();
    const auto ready = wait_for([](const auto& s) { return s.status == Status::ready; });
    std::cout << "backend=" << (ready.cpu ? "cpu" : "npu") << "\n";
    wchar_t system[MAX_PATH]{};
    const auto length = GetSystemDirectoryW(system, MAX_PATH);
    if (length && length < MAX_PATH && !std::filesystem::exists(std::filesystem::path(system) / "ze_loader.dll"))
        require(ready.cpu);
    auto page = [] {
        Observer html;
        html.begin("news.example", "news.example", "/story", true);
        html.feed("<html><!-- <img src='/comment.png'> --><form><img src='/form.png'></form>"
                  "<script>var i='<img src=\"/fake.png\">';</scr");
        html.feed("ipt><a href='/click'><im");
        html.feed("g WIDTH='728' height=90 alt='광고' src='https://cdn.example/ads/banner.png?x=original'></a>"
                  "<img src='/logo.png' width=80 height=80><img src='/auth/profile.png'></html>");
    };
    {
        Observer html;
        html.begin("news.example", "news.example", "/story", true);
        const std::string injected(700000, 'x');
        html.feed_original("<head>" + injected + "</head><img src='/logo.png' width=80 height=80>", 6, injected.size());
        wait_for([](const auto& v) { return v.rows.size() == 1 && v.rows[0].file == "logo.png"; });
    }
    page();
    const auto s = wait_for([](const auto& v) { return v.rows.size() >= 2; });
    require(s.rows.size() == 2 && s.rows[0].score > 900 && s.rows[1].score < 500);
    require(s.rows[0].file == "banner.png" && s.rows[0].html && s.rows[1].file == "logo.png");
    auto id = s.rows[0].id;
    constexpr auto path = "/ads/banner.png?x=original";
    require(!blocked("news.example", "cdn.example", path));
    page();
    require(snapshot().hits >= 2);
    require(feedback(id, Choice::ad));
    refresh();
    require(blocked("news.example", "cdn.example", path));
    require(!blocked("news.example", "cdn.example", "/ads/banner.png?x=different"));
    require(!blocked("other.example", "cdn.example", path));
    std::ifstream stored(guard_data_path() / "ai-feedback.txt");
    std::string line;
    require(std::getline(stored, line) && line == id + " 1");
    stored.close();
    require(feedback(id, Choice::normal));
    refresh();
    require(!blocked("news.example", "cdn.example", path));
    require(feedback(id, Choice::reset));
    Observer image;
    image.begin("news.example", "cdn.example", "/banners/ad.gif", false);
    image.feed("GIF89a");
    image.feed(std::string_view("\xd4\x01\x3c\x00", 4));
    image.finish();
    const auto more = wait_for([](const auto& v) { return v.rows.size() >= 3; });
    const auto row = std::ranges::find_if(more.rows, [](auto& r) { return r.width == 468 && r.height == 60 && !r.html; });
    require(row != more.rows.end());
    require(snapshot(true).rows.empty());
    require(feedback(row->id, Choice::ad));
    require(snapshot(true).rows.empty() && snapshot(true).scans == 3);
    refresh();
    require(blocked("news.example", "cdn.example", "/banners/ad.gif"));
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i)
        page();
    std::cout << "1000 cached documents (us) "
              << std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count()
              << ", scans=" << snapshot().scans << "\n";
    require(snapshot().scans == 3);
    auto process = worker_handle();
    require(process != nullptr);
    // The add-on can exit independently of the Guard proxy.
    {
        Link link;
        require(link.data != nullptr);
        Lock lock(link.mutex, 250);
        require(bool(lock));
        link.data->status = Status::stopped;
        SetEvent(link.wake);
    }
    require(WaitForSingleObject(process, 5000) == WAIT_OBJECT_0);
    worker_exited();
    require(!running() && snapshot().status == Status::failed);
    refresh();
    wait_for([](const auto& v) { return v.status == Status::ready; });
    require(enable(false));
    refresh();
    require(!running() && !blocked("news.example", "cdn.example", path));
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
