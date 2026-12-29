#include "ai_channel.hpp"
#include "browser.hpp"
#include "weights.hpp"
#include "features.hpp"
#include <iostream>
#include <chrono>
#include <charconv>
using namespace fw3::guard::detection;

namespace {
bool verify(bool verbose) {
    ai::Batch examples{};
    for (unsigned i = 0; i < 16; ++i) {
        auto& f = examples[i];
        ai::geometry(f, i % 2 ? 728 : 80, i % 2 ? 90 : 80, i % 2);
        ai::words(f, i % 2 ? "cdn.example/ads/banner" : "site.example/logo", 0, 12);
        f[16 + i] = 1;
    }
    const auto start = std::chrono::steady_clock::now();
    const auto scores = ai::infer(trained, examples);
    float error = 0;
    for (unsigned i = 0; i < 16; ++i) {
        ai::Scores hidden{};
        if (!std::isfinite(scores[i])) return false;
        error = std::max(error, std::abs(scores[i] - ai::predict(trained, examples[i], hidden)));
    }
    if (verbose)
        std::cout << (ai::using_cpu() ? "CPU" : "Intel NPU (Level Zero)") << ", batch=16, max_error=" << error << ", logo=" << scores[0]
                  << ", ad=" << scores[1] << ", cold_ms="
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
                  << "\n";
    return error < .015f && scores[0] < .5f && scores[1] > .9f;
}

int serve(DWORD pid) {
    Link link;
    if (!link.data) return 2;
    auto& c = *link.data;
    const auto parent = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!parent) return 2;
    const HANDLE handles[]{parent, link.wake};
    auto active = [&] { return c.parent == pid && c.worker == GetCurrentProcessId() && c.status != Status::stopped; };
    try {
        if (!verify(false)) throw std::runtime_error("AI verification failed");
        {
            Lock lock(link.mutex, 1000);
            if (!lock || !active()) return 2;
            c.cpu = ai::using_cpu();
            c.status = Status::ready;
            ++c.revision;
        }
        DWORD timeout = ai::using_cpu() ? INFINITE : 60000;
        for (;;) {
            const auto signal = WaitForMultipleObjects(2, handles, FALSE, timeout);
            if (signal == WAIT_TIMEOUT) {
                ai::release_npu();
                timeout = INFINITE;
                continue;
            }
            if (signal != WAIT_OBJECT_0 + 1) break;
            ai::Batch inputs{};
            Sample work[16]{};
            unsigned count = 0;
            {
                Lock lock(link.mutex, 1000);
                if (!lock || !active()) break;
                count = std::min(c.count, 16u);
                if (c.count > std::size(c.pending)) break;
                for (unsigned i = 0; i < count; ++i) {
                    work[i] = c.pending[i];
                    inputs[i] = work[i].features;
                }
                c.count -= count;
                std::move(c.pending + count, c.pending + count + c.count, c.pending);
                if (c.count) SetEvent(link.wake);
            }
            if (!count) continue;
            const auto scores = ai::infer(trained, inputs, count);
            timeout = ai::using_cpu() ? INFINITE : 60000;
            Lock lock(link.mutex, 1000);
            if (!lock || !active()) break;
            c.cpu = ai::using_cpu();
            for (unsigned i = 0; i < count; ++i) {
                if (!std::isfinite(scores[i]) || scores[i] < 0 || scores[i] > 1)
                    throw std::runtime_error("Invalid score");
                auto slot = std::find_if(std::begin(c.results), std::end(c.results),
                                         [&](const Result& r) { return r.sample.key == work[i].key; });
                if (slot == std::end(c.results)) {
                    slot = &c.results[c.next++ % std::size(c.results)];
                    c.used = std::min(128u, c.used + 1);
                } else if (slot->sample.html && !work[i].html)
                    continue;
                *slot = {work[i], unsigned(std::lround(scores[i] * 1000))};
                ++c.scans;
            }
            ++c.revision;
        }
    } catch (...) {
        Lock lock(link.mutex, 500);
        if (lock && active()) {
            c.status = Status::failed;
            ++c.revision;
        }
        return 1;
    }
    CloseHandle(parent);
    return 0;
}
} // namespace
int main(int argc, char** argv) try {
    if (argc >= 2 && std::string_view(argv[1]) == browser::origin) return browser::host();
    if (argc==3 && (std::string_view(argv[1])=="--labels" || std::string_view(argv[1])=="--forget" ||
                    std::string_view(argv[1])=="--clear-labels")) {
        std::cout<<browser::dispatch(browser::database(),std::string(argv[1]+2)+" "+argv[2])<<'\n';
        return 0;
    }
    if (argc == 2 && (std::string_view(argv[1]) == "--browser-status" || std::string_view(argv[1]) == "--train")) {
        std::cout << browser::dispatch(browser::database(), std::string_view(argv[1])=="--train"?"train":"status") << '\n';
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--self-test") return verify(true) ? 0 : 1;
    if (argc == 3 && std::string_view(argv[1]) == "--worker") {
        DWORD pid{};
        std::string_view arg(argv[2]);
        if (std::from_chars(arg.data(), arg.data() + arg.size(), pid).ec == std::errc{} && pid) return serve(pid);
    }
    std::cout << "FW3GuardAI --self-test | --browser-status | --train | --labels PAGE_FROM_ZERO | --forget ID | --clear-labels confirm\n";
    return argc == 2 && std::string_view(argv[1]) == "--help" ? 0 : 2;
} catch (const std::exception& e) {
    std::cerr << e.what() << "\n";
    return 1;
}
