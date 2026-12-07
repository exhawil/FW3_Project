#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fw3::android {

enum class InputAction : int { none = -1, down, move, up, tap, release, keepAlive, rightTap, menu, wheel };
// Values 0–6 are the Android MotionEvent actions delivered by the view.
enum class TouchAction : int { down, up, move, cancel, pointerDown = 5, pointerUp, hold };

class TouchInput {
public:
    std::int64_t update(TouchAction action, int fingers, float x, float y, float secondX, float secondY, int width, int height,
                        float slop, bool mouse, std::int64_t time) {
        const int spanX = std::max(1, width - 1);
        const int spanY = std::max(1, height - 1);
        if (action == TouchAction::cancel) {
            const auto command = held_ ? InputAction::release : InputAction::none;
            active_ = held_ = false;
            return result(command);
        }
        if (action == TouchAction::down) {
            active_ = true;
            held_ = moved_ = multi_ = suppressed_ = rightTap_ = twoFingers_ = scrolling_ = false;
            eligible_ = mouse || (x >= 0 && x < width && y >= 0 && y < height);
            startX_ = lastX_ = x;
            startY_ = lastY_ = y;
            if (!mouse && eligible_) set_position(x / spanX, y / spanY);
            return result(InputAction::none);
        }
        if (!active_ || suppressed_) return result(InputAction::none);
        if (action == TouchAction::pointerDown) {
            if (fingers >= 4) {
                suppressed_ = true;
                held_ = false;
                return result(InputAction::menu);
            }
            rightTap_ = mouse && !multi_ && fingers == 2 && !held_ && !moved_;
            multi_ = true;
            twoFingers_ = fingers == 2 && eligible_;
            if (twoFingers_) {
                twoX_ = x; twoY_ = y;
                secondX_ = secondX; secondY_ = secondY;
                wheelY_ = (y + secondY) / 2;
            }
            if (held_) {
                held_ = false;
                return result(InputAction::release);
            }
            return result(InputAction::none);
        }
        if (multi_) {
            if (action == TouchAction::move && twoFingers_ && fingers == 2) {
                const float dx = x - twoX_, dy = y - twoY_;
                const float dx2 = secondX - secondX_, dy2 = secondY - secondY_;
                if (dx * dx + dy * dy > slop * slop || dx2 * dx2 + dy2 * dy2 > slop * slop)
                    rightTap_ = false;
                if (!scrolling_ && dy * dy2 > 0 && std::min(std::abs(dy), std::abs(dy2)) > slop &&
                    std::abs(dy + dy2) > std::abs(dx + dx2)) {
                    scrolling_ = true;
                    if (!mouse) set_position((twoX_ + secondX_) / (2 * spanX),
                                             (twoY_ + secondY_) / (2 * spanY));
                }
                if (scrolling_) {
                    const float step = std::max(1.0f, 4 * slop);
                    const int ticks = std::clamp(static_cast<int>(((y + secondY) / 2 - wheelY_) / step), -16, 16);
                    if (ticks) {
                        wheelY_ += ticks * step;
                        return result(InputAction::wheel, ticks * 120);
                    }
                }
            }
            if (action != TouchAction::up) return result(InputAction::none);
            active_ = false;
            return result(rightTap_ ? InputAction::rightTap : InputAction::none);
        }
        if (!eligible_) return result(InputAction::none);
        if (action == TouchAction::hold && !moved_ && !held_) {
            held_ = true;
            return result(InputAction::down);
        }
        if (action != TouchAction::move && action != TouchAction::up) return result(InputAction::none);

        const bool firstMove = !moved_ && beyond_slop(x, y, slop);
        moved_ = moved_ || firstMove;
        if (mouse && (moved_ || held_)) {
            set_position(cursorX_ + (x - lastX_) / spanX, cursorY_ + (y - lastY_) / spanY);
            lastX_ = x;
            lastY_ = y;
        }
        if (action == TouchAction::up) {
            active_ = false;
            if (!mouse) set_position(x / spanX, y / spanY);
            if (held_) {
                held_ = false;
                return result(InputAction::up);
            }
            return result(!moved_ ? InputAction::tap : mouse ? InputAction::move : InputAction::none);
        }
        if (!mouse && firstMove && !held_) {
            held_ = true;
            lastSend_ = time;
            return result(InputAction::down);
        }
        if ((moved_ || held_) && time - lastSend_ >= 12) {
            if (!mouse) set_position(x / spanX, y / spanY);
            lastSend_ = time;
            return result(InputAction::move);
        }
        return result(InputAction::none);
    }

    void center() { set_position(0.5f, 0.5f); }

private:
    bool beyond_slop(float x, float y, float slop) const {
        const float dx = x - startX_, dy = y - startY_;
        return dx * dx + dy * dy > slop * slop;
    }

    void set_position(float x, float y) {
        cursorX_ = std::clamp(x, 0.0f, 1.0f);
        cursorY_ = std::clamp(y, 0.0f, 1.0f);
    }

    // The high word carries the action and signed wheel delta. The low word carries normalized coordinates.
    std::int64_t result(InputAction action, int wheelDelta = 0) const {
        const auto x = static_cast<std::uint32_t>(std::lround(cursorX_ * 65535));
        const auto y = static_cast<std::uint32_t>(std::lround(cursorY_ * 65535));
        const auto command = static_cast<int>(action) + wheelDelta * 256;
        return static_cast<std::int64_t>(command) * 0x1'0000'0000LL + (x << 16) + y;
    }

    bool active_{}, eligible_{}, held_{}, moved_{}, multi_{}, suppressed_{}, rightTap_{}, twoFingers_{}, scrolling_{};
    float startX_{}, startY_{}, lastX_{}, lastY_{}, cursorX_{0.5f}, cursorY_{0.5f};
    float twoX_{}, twoY_{}, secondX_{}, secondY_{}, wheelY_{};
    std::int64_t lastSend_{};
};

} // namespace fw3::android
