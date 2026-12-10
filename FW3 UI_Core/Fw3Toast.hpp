#pragma once

#include "Fw3Ui.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>

namespace fw3::ui {

struct CompletionNotice {
    struct Metric {
        struct Count {
            std::uint64_t total;
            std::wstring suffix;
            std::wstring (*format)(std::uint64_t){};
        };
        struct Rate {
            double amount{}, seconds{};
            std::wstring (*format)(double amount, double seconds){};
        };
        std::wstring label;
        std::wstring value;
        std::optional<Count> count;
        std::optional<Rate> rate;
    };
    std::wstring title;
    std::wstring detail;
    std::array<Metric, 3> metrics;
    std::wstring message;
    std::wstring actionLabel;
    std::function<void()> action;
    bool autoDismiss{true};
    std::wstring group;
};

class CompletionToasts final {
public:
    CompletionToasts() = default;
    ~CompletionToasts();
    CompletionToasts(const CompletionToasts&) = delete;
    CompletionToasts& operator=(const CompletionToasts&) = delete;

    void push(HWND anchor, Theme theme, CompletionNotice notice);
    void clear() noexcept;

private:
    HWND window_{}, close_{}, anchor_{};
    Theme theme_{};
    Context ui_;
    std::deque<CompletionNotice> notices_;
    int messageHeight_{};
    bool pressed_{};

    void show_next();
    bool layout();
    void dismiss();
    void activate();
    void paint(HDC dc) const noexcept;
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp);
};

} // namespace fw3::ui
