#include "dashboard_clock.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace {
constexpr int maskW = 180, maskH = 288;
constexpr std::array<float, 4> centers{-.818f, -.361f, .361f, .818f};
struct Color3 {
    float r, g, b;
};
constexpr Color3 panel{16.f, 37.f, 45.f}, trim{84.15f, 99.45f, 107.1f};
constexpr Color3 paper{237.15f, 244.8f, 244.8f};
Color3 mix(Color3 a, Color3 b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}
Color3 scale_color(Color3 a, float k) { return {a.r * k, a.g * k, a.b * k}; }
float smooth(float a, float b, float x) {
    if (x <= a) return 0;
    if (x >= b) return 1;
    const float t = (x - a) / (b - a);
    return t * t * (3 - 2 * t);
}
float mask(float d) { return 1 - smooth(-.0015f, .0015f, d); }
float rim(float x, float y, float w, float h, float radius) {
    const float dx = std::abs(x) - w + radius, dy = std::abs(y) - h + radius;
    return ((dx > 0 && dy > 0) ? std::sqrt(dx * dx + dy * dy) : std::max(dx, dy)) - radius;
}
std::array<unsigned, 4> digits(unsigned time, unsigned flags) {
    unsigned h = time / 60;
    if (flags & use12Hour) h = (h + 11) % 12 + 1;
    return {h / 10, h % 10, (time % 60) / 10, time % 10};
}
const BYTE* digit_mask(unsigned digit) {
    using namespace Gdiplus;
    static std::array<std::unique_ptr<BYTE[]>, 10> masks;
    if (masks[digit]) return masks[digit].get();
    Bitmap image(maskW, maskH, PixelFormat32bppARGB);
    {
        Graphics g(&image);
        g.Clear(Color(0, 0, 0, 0));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        static const FontFamily family(L"Segoe UI");
        GraphicsPath shape;
        const wchar_t letter = static_cast<wchar_t>(L'0' + digit);
        shape.AddString(&letter, 1, &family, FontStyleBold, 310.f, PointF(0, 0), StringFormat::GenericTypographic());
        RectF bounds;
        shape.GetBounds(&bounds);
        if (bounds.Width <= 0 || bounds.Height <= 0) return nullptr;
        const float s = std::min(152.f / bounds.Width, 245.f / bounds.Height);
        Matrix transform(s, 0, 0, s, maskW * .5f - s * (bounds.X + bounds.Width * .5f),
                         maskH * .5f - s * (bounds.Y + bounds.Height * .5f));
        shape.Transform(&transform);
        SolidBrush ink(Color(255, 255, 255));
        if (g.FillPath(&ink, &shape) != Ok) return nullptr;
    }
    BitmapData data{};
    const Rect all(0, 0, maskW, maskH);
    if (image.LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) return nullptr;
    auto pixels = std::make_unique_for_overwrite<BYTE[]>(maskW * maskH);
    for (int y = 0; y < maskH; ++y) {
        const auto* row = static_cast<const BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        for (int x = 0; x < maskW; ++x)
            pixels[y * maskW + x] = row[x * 4 + 3];
    }
    image.UnlockBits(&data);
    masks[digit] = std::move(pixels);
    return masks[digit].get();
}
float sample(const BYTE* pixels, float x, float y) {
    const float u = (x / .326f + .5f) * maskW - .5f, v = ((y + .012f) / .58f + .5f) * maskH - .5f;
    if (u < 0 || v < 0 || u >= maskW - 1 || v >= maskH - 1) return 0;
    const int ix = static_cast<int>(u), iy = static_cast<int>(v);
    pixels += iy * maskW + ix;
    const float fx = u - ix, fy = v - iy;
    const float a = pixels[0] + fx * (pixels[1] - pixels[0]);
    const float b = pixels[maskW] + fx * (pixels[maskW + 1] - pixels[maskW]);
    return (a + (b - a) * fy) / 255;
}
Color3 face_color(const BYTE* glyph, float x, float y) {
    return mix(y < 0 ? Color3{56.1f, 61.2f, 66.3f} : Color3{36.975f, 45.135f, 48.96f}, paper, sample(glyph, x, y));
}
DWORD pixel(Color3 c) {
    return (static_cast<DWORD>(c.r + .5f) << 16) | (static_cast<DWORD>(c.g + .5f) << 8) | static_cast<DWORD>(c.b + .5f);
}
float span_of(RECT r) { return std::min((r.right - r.left) / 2.15f, (r.bottom - r.top) / .82f); }
struct Flap {
    float cosine, lift, reach;
};
Flap flap_at(float phase) {
    constexpr float pi = 3.14159265f;
    const float t = phase / .86f, bounce = std::clamp((phase - .86f) / .14f, 0.f, 1.f);
    const float angle = phase < .86f ? pi * t * t * (2.35f - 1.35f * t)
                                      : pi - .115f * std::sin(pi * bounce) * (1 - bounce);
    const float cosine = std::cos(angle), lift = std::sin(angle);
    return {cosine, lift, .345f * std::abs(cosine) / (1 - .345f * lift / 2.55f)};
}
} // namespace
RECT dashboard_clock_face(RECT board, unsigned slot, const WidgetLayout& layout, unsigned flags) {
    const auto box =
        widget_clock_area(widget_card(slot, static_cast<float>(board.right - board.left),
                                      static_cast<float>(board.bottom - board.top), layout.focus != Widget::empty),
                          flags);
    return {board.left + std::lround(box.X), board.top + std::lround(box.Y), board.left + std::lround(box.GetRight()),
            board.top + std::lround(box.GetBottom())};
}
RECT dashboard_clock_change(RECT face, unsigned before, unsigned after, unsigned flags, float previous, float phase) {
    const auto old = digits(before, flags), next = digits(after, flags);
    const float span = span_of(face), cx = (face.left + face.right) * .5f, cy = (face.top + face.bottom) * .5f;
    // Only the moving flap changes between frames, except when the lower stationary face swaps digits.
    float upper = 0, lower = 0;
    const auto include = [&](float at) {
        if (at >= 1) return;
        const auto flap = flap_at(at);
        auto& side = flap.cosine >= 0 ? upper : lower;
        side = std::max(side, flap.reach + .002f);
    };
    include(previous);
    include(phase);
    if (phase <= previous) upper = lower = .40f;
    if (previous < .53f && phase >= .53f) lower = std::max(lower, .35f);
    RECT dirty{};
    for (unsigned i = 0; i < 4; ++i)
        if (old[i] != next[i]) {
            const auto x = cx + span * centers[i];
            RECT box{static_cast<LONG>(std::floor(x - .209f * span)) - 1, static_cast<LONG>(std::floor(cy - upper * span)) - 1,
                     static_cast<LONG>(std::ceil(x + .209f * span)) + 1, static_cast<LONG>(std::ceil(cy + lower * span)) + 1};
            UnionRect(&dirty, &dirty, &box);
        }
    IntersectRect(&dirty, &dirty, &face);
    return dirty;
}
bool paint_dashboard_clock(HDC dc, RECT face, RECT clip, unsigned before, unsigned after, float phase, unsigned flags) {
    if (!IntersectRect(&clip, &clip, &face)) return true;
    const auto old = digits(before, flags), next = digits(after, flags);
    const float span = span_of(face), cx = (face.left + face.right) * .5f, cy = (face.top + face.bottom) * .5f;
    if (span <= 0) return true;
    const auto [cosine, lift, reach] = flap_at(phase);
    std::array<const BYTE*, 4> from{}, to{};
    for (unsigned i = 0; i < 4; ++i) {
        to[i] = digit_mask(next[i]);
        from[i] = phase < 1 ? digit_mask(old[i]) : to[i];
        if (!from[i] || !to[i]) return false;
    }
    const int width = clip.right - clip.left;
    // Small dirty rectangles fit in one transfer. Keep scratch storage bounded on wide displays.
    const int band = std::max(1, 65536 / width);
    std::vector<DWORD> pixels(static_cast<size_t>(width) * std::min<int>(band, clip.bottom - clip.top));
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, 0, 1, 32, BI_RGB};
    for (int top = clip.top; top < clip.bottom; top += band) {
        const auto rows = std::min<LONG>(band, clip.bottom - top);
        const RECT strip{clip.left, top, clip.right, top + rows};
        if (!RectVisible(dc, &strip)) continue;
        for (int row = 0; row < rows; ++row) {
            const float rowOffset = top + row + .5f - cy;
            const float y = rowOffset == 0 ? -1e-7f : rowOffset / span;
            const float edgeY = std::abs(y) / std::max(.002f, std::abs(cosine) + std::abs(y) * lift / 2.55f);
            const float flapY = cosine >= 0 ? -edgeY : edgeY;
            const float flapX = 1 - edgeY * lift / 2.55f;
            const float side = (cosine >= 0 ? y <= 0 : y >= 0) ? mask(std::abs(y) - reach) : 0;
            for (int col = 0; col < width; ++col) {
                const float px = (clip.left + col + .5f - cx) / span, absX = std::abs(px);
                DWORD color = 0x10252d;
                if (absX < .11f) {
                    const float dy = std::abs(y) - .072f;
                    if (std::abs(dy) < .028f && absX < .028f)
                        color =
                            pixel(mix(panel, {168.3f, 191.25f, 196.35f}, mask(std::sqrt(px * px + dy * dy) - .025f)));
                } else {
                    const unsigned i = px < 0 ? (absX > .5895f ? 0 : 1) : (absX > .5895f ? 3 : 2);
                    const float x = px - centers[i];
                    if (std::abs(x) < .247f && std::abs(y - .018f) < .388f) {
                        const bool flipping = old[i] != next[i] && phase < 1;
                        const float coverage = flipping && side > 0 ?
                            side * mask(rim(x * flapX, flapY, .201f, .345f, .053f)) * mask(std::abs(x) - .205f) : 0;
                        Color3 c{};
                        if (coverage < 1) {
                            const float tile = mask(rim(x, y, .201f, .345f, .053f));
                            if (tile < 1) {
                                const float shadow = 1 - smooth(0, .026f, rim(x, y - .018f, .219f, .36f, .065f));
                                c = mix(scale_color(panel, 1 - .48f * shadow), trim, mask(rim(x, y, .211f, .355f, .061f)));
                            }
                            if (tile > 0) {
                                const auto under = face_color(flipping && y > 0 && phase < .53f ? from[i] : to[i], x, y);
                                c = tile == 1 ? under : mix(c, under, tile);
                                c = mix(c, {16.575f, 20.4f, 22.44f}, tile * (1 - smooth(.002f, .007f, std::abs(y))));
                            }
                        }
                        if (coverage > 0) {
                            const auto flap = scale_color(face_color(cosine >= 0 ? from[i] : to[i], x * flapX, flapY),
                                                          .59f + .41f * std::abs(cosine));
                            c = coverage == 1 ? flap : mix(c, flap, coverage);
                        }
                        color = pixel(c);
                    }
                }
                pixels[row * width + col] = color;
            }
        }
        info.bmiHeader.biHeight = -rows;
        if (!SetDIBitsToDevice(dc, clip.left, top, width, rows, 0, 0, 0, rows, pixels.data(), &info, DIB_RGB_COLORS))
            return false;
    }
    return true;
}
