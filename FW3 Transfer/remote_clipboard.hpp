#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>

namespace fw3::transfer::remote {

inline constexpr std::size_t clipboardPacket = 64 * 1024 + 1;

// One incoming consumer and one outgoing consumer, backed by a native clipboard listener.
class Clipboard {
public:
    explicit Clipboard(std::filesystem::path directory, std::function<void()> wake, bool host = false);
    ~Clipboard();
    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;

    [[nodiscard]] bool ready() const noexcept;
    void request_paste();
    bool cancel_paste();
    [[nodiscard]] std::optional<bool> paste_result() const noexcept;
    // The outgoing consumer must send each packet before requesting the next one.
    [[nodiscard]] std::span<const char> next(bool allowReplacement = true, bool paste = false);
    void accept(std::span<const char> packet);
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
