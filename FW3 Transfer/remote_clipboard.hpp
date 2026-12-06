#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace fw3::transfer::remote {

inline constexpr std::size_t clipboardPacket = 64 * 1024 + 1;

// One incoming consumer and one outgoing consumer, backed by a native clipboard listener.
class Clipboard {
public:
    explicit Clipboard(std::filesystem::path directory, std::function<void()> wake);
    ~Clipboard();
    Clipboard(const Clipboard&) = delete;
    Clipboard& operator=(const Clipboard&) = delete;

    [[nodiscard]] bool ready() const noexcept;
    void prepare_paste();
    [[nodiscard]] std::vector<char> next();
    void accept(std::span<const char> packet);
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
