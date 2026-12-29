#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace fw3::transfer {

// A new staging tree uses exclusive creates. Every offset must be zero, so
// advertise a bounded prefix without opening files ahead of the receiver.
// A resumed tree starts empty. Only a proven new run may announce zeros.
// Existing files always negotiate their actual size and digest.
template<class Byte>
class FolderOffsets {
    static_assert(sizeof(Byte) == 1);
public:
    static constexpr std::size_t window = 32;
private:
    static constexpr std::size_t offsetBytes = 8;
    static constexpr std::array<Byte, 1 + window * offsetBytes> reply{'M'};
    std::size_t remaining_, announced_;
public:
    explicit FolderOffsets(std::size_t freshFiles) noexcept
        : remaining_(freshFiles), announced_(std::min(window, freshFiles)) {}

    bool announced() const noexcept { return announced_ != 0; }

    std::span<const Byte> initial() const noexcept {
        return std::span(reply).first(1 + announced_ * offsetBytes);
    }

    std::span<const Byte> advance() noexcept {
        if (!remaining_) return {};
        --remaining_;
        --announced_;
        if (announced_ > window / 2 || remaining_ == announced_) return {};
        const auto count = std::min(remaining_, window) - announced_;
        announced_ += count;
        return std::span(reply).subspan(1, count * offsetBytes);
    }
};

} // namespace fw3::transfer
