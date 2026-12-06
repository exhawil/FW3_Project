#pragma once

#include <windows.h>
#include <memory>
#include <stop_token>

namespace fw3::transfer {

class StopEvent {
public:
    explicit StopEvent(std::stop_token stop) : callback_(stop, Signal{event_.get()}) {}

    [[nodiscard]] HANDLE get() const noexcept { return event_.get(); }
    [[nodiscard]] explicit operator bool() const noexcept { return get() != nullptr; }

private:
    struct Signal {
        HANDLE event;
        void operator()() const noexcept { if (event) SetEvent(event); }
    };

    std::unique_ptr<void, decltype(&CloseHandle)> event_{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    std::stop_callback<Signal> callback_;
};

} // namespace fw3::transfer
