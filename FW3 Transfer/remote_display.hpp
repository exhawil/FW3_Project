#pragma once

#include "remote_capture.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fw3::transfer::remote {

// Temporarily extends the Windows desktop and makes the MttVDD monitor primary.
class VirtualDisplayMode {
public:
    explicit VirtualDisplayMode(DisplaySize receiverSize, const std::filesystem::path& recoveryFolder = {},
                                unsigned requestedScale = 0, bool singleDisplay = false, bool makePrimary = true);
    ~VirtualDisplayMode();
    VirtualDisplayMode(const VirtualDisplayMode&) = delete;
    VirtualDisplayMode& operator=(const VirtualDisplayMode&) = delete;

    [[nodiscard]] HMONITOR monitor() const;
    [[nodiscard]] unsigned scale() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

bool restore_remote_display(const std::filesystem::path& recoveryFolder) noexcept;
bool park_remote_display() noexcept;

struct ActiveDisplay {
    std::wstring target;
    std::wstring source;
    LONG x{}, y{};
    UINT32 width{}, height{};
    bool primary{}, virtualDisplay{};
};

[[nodiscard]] std::vector<ActiveDisplay> active_display_layout();

} // namespace fw3::transfer::remote
