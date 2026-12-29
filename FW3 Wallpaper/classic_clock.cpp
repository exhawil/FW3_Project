#include "classic_clock.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <memory>
#include <vector>

namespace {
constexpr int glyphWidth = 180, glyphHeight = 288;
constexpr float pi = 3.14159265f;
float clamp01(float t) { return std::clamp(t, 0.f, 1.f); }
float blend(float a, float b, float fraction) { return a + (b - a) * fraction; }
float smooth(float a, float b, float x) {
    const float t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}
float mask(float d) { return 1 - smooth(-.0015f, .0015f, d); }
float rim(float x, float y, float w, float h, float radius) {
    x = std::abs(x) - w + radius;
    y = std::abs(y) - h + radius;
    return (x > 0 && y > 0 ? std::sqrt(x * x + y * y) : std::max(x, y)) - radius;
}
unsigned channel(float v) { return static_cast<unsigned>(clamp01(v) * 255 + .5f); }
DWORD metal(float v) { return (channel(v * .97f) << 16) | (channel(v) << 8) | channel(v * 1.025f); }
std::array<unsigned, 4> digits(unsigned time, unsigned flags) {
    unsigned h = time / 60;
    if (flags & use12Hour) h = (h + 11) % 12 + 1;
    return {h / 10, h % 10, time % 60 / 10, time % 10};
}
const BYTE* atlas_cell(unsigned index) {
    static std::array<std::unique_ptr<BYTE[]>, 20> cache;
    if (cache[index]) return cache[index].get();
    Gdiplus::Bitmap image(glyphWidth, glyphHeight, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&image);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const Gdiplus::RectF rect(0, 0, glyphWidth, glyphHeight);
        const Gdiplus::Color white(255, 255, 255);
        if (index < 10)
            paint_clock_digit(g, rect, index, white);
        else
            paint_clock_korean(g, rect, index - 10, white);
    }
    Gdiplus::BitmapData data{};
    const Gdiplus::Rect rect(0, 0, glyphWidth, glyphHeight);
    if (image.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &data) != Gdiplus::Ok) return nullptr;
    auto alpha = std::make_unique_for_overwrite<BYTE[]>(glyphWidth * glyphHeight);
    for (int y = 0; y < glyphHeight; ++y) {
        const BYTE* row = static_cast<const BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        for (int x = 0; x < glyphWidth; ++x)
            alpha[y * glyphWidth + x] = row[4 * x + 3];
    }
    image.UnlockBits(&data);
    cache[index] = std::move(alpha);
    return cache[index].get();
}
float ink(const BYTE* glyph, float u, float v) {
    if (!glyph || u < 0 || u >= 1 || v < 0 || v >= 1) return 0;
    const float x = std::clamp(u * glyphWidth - .5f, 0.f, static_cast<float>(glyphWidth - 1));
    const float y = std::clamp(v * glyphHeight - .5f, 0.f, static_cast<float>(glyphHeight - 1));
    const int ix = static_cast<int>(x), iy = static_cast<int>(y);
    const int right = std::min(ix + 1, glyphWidth - 1), bottom = std::min(iy + 1, glyphHeight - 1);
    const float top = blend(glyph[iy * glyphWidth + ix], glyph[iy * glyphWidth + right], x - ix);
    const float low = blend(glyph[bottom * glyphWidth + ix], glyph[bottom * glyphWidth + right], x - ix);
    return blend(top, low, y - iy) / 255;
}
struct SampleRow {
    int top = -1, bottom{};
    float fraction{};
    explicit SampleRow(float v) {
        if (v < 0 || v >= 1) return;
        const float y = std::clamp(v * glyphHeight - .5f, 0.f, static_cast<float>(glyphHeight - 1));
        const int iy = static_cast<int>(y);
        top = iy * glyphWidth;
        bottom = std::min(iy + 1, glyphHeight - 1) * glyphWidth;
        fraction = y - iy;
    }
    float sample(const BYTE* glyph, int left, int right, float fx) const {
        if (top < 0) return 0;
        return blend(blend(glyph[top + left], glyph[top + right], fx),
                     blend(glyph[bottom + left], glyph[bottom + right], fx), fraction) / 255;
    }
};
struct PlateRow {
    float y, light;
    SampleRow mid, upper, lower;
    explicit PlateRow(float y) : y(y), light(.135f - .042f * std::abs(y) - .030f * y),
        mid(y / .470f + .5f), upper((y / .470f + .5f) - .0023f / .47f),
        lower((y / .470f + .5f) + .0023f / .47f) {}
    float paint(const BYTE* glyph, float x) const {
        const float shade = light - .015f * x;
        if (std::abs(x) >= .12f || std::abs(y) > .238f) return shade;
        const float u = x / .240f + .5f;
        if (u < 0 || u >= 1) return shade;
        const float pos = std::clamp(u * glyphWidth - .5f, 0.f, static_cast<float>(glyphWidth - 1));
        const int left = static_cast<int>(pos), right = std::min(left + 1, glyphWidth - 1);
        const float fx = pos - left;
        const float m = mid.sample(glyph, left, right, fx);
        const float emboss = std::max(0.f, m - upper.sample(glyph, left, right, fx));
        const float highlight = std::max(0.f, lower.sample(glyph, left, right, fx) - m);
        return blend(shade, .88f + .05f * y, m) - .36f * emboss + .17f * highlight;
    }
};
struct Stamp {
    unsigned glyph;
    float x, w, h, y;
};
struct Field {
    std::array<Stamp, 6> stamps{};
    unsigned count{};
    void add(unsigned g, float x, float w = .056f, float h = .101f, float y = 0) { stamps[count++] = {g, x, w, h, y}; }
};
struct Flap { float tilt, lift, reach; };
Flap flap_at(float progress) {
    const float t = progress / .86f, b = clamp01((progress - .86f) / .14f);
    const float angle = progress < .86f ? pi * t * t * (2.35f - 1.35f * t) : pi - .115f * std::sin(pi * b) * (1 - b);
    const float tilt = std::cos(angle), lift = std::sin(angle);
    return {tilt, lift, .365f * std::abs(tilt) / (1 - .365f * lift / 2.55f)};
}
struct Face {
    std::array<const BYTE*, 20> glyphs{};
    std::array<Field, 3> fields{};
    unsigned fieldCount{};
    float fieldWidth{}, phase{}, tilt{}, lift{}, reach{};
    std::array<unsigned, 4> oldDigits{}, newDigits{};
    bool init(unsigned before, unsigned after, float progress, unsigned flags, const ClockDate& date) {
        oldDigits = digits(before, flags);
        newDigits = digits(after, flags);
        phase = progress;
        const auto flap = flap_at(progress);
        tilt = flap.tilt;
        lift = flap.lift;
        reach = flap.reach;
        if (flags & showYear) {
            auto& f = fields[fieldCount++];
            unsigned divisor = 1000;
            for (unsigned i = 0; i < 4; ++i) {
                f.add(date.year / divisor % 10, -.123f + i * .062f);
                divisor /= 10;
            }
            f.add(17, .142f, .089f, .143f, .001f);
        }
        if (flags & showMonthDay) {
            auto& f = fields[fieldCount++];
            f.add(date.month / 10, -.197f);
            f.add(date.month % 10, -.135f);
            f.add(18, -.052f, .089f, .143f, .001f);
            f.add(date.day / 10, .049f);
            f.add(date.day % 10, .111f);
            f.add(19, .194f, .089f, .143f, .001f);
        }
        if (flags & showWeekday) fields[fieldCount++].add(10 + std::min(date.weekday, 6u), 0, .365f, .133f);
        if (fieldCount) fieldWidth = (2.05f - (fieldCount - 1) * .025f) / fieldCount;
        auto require = [&](unsigned g) { return (glyphs[g] = atlas_cell(g)) != nullptr; };
        for (unsigned i = 0; i < 4; ++i)
            if (!require(newDigits[i]) || (phase < 1 && !require(oldDigits[i]))) return false;
        for (unsigned i = 0; i < fieldCount; ++i)
            for (unsigned j = 0; j < fields[i].count; ++j)
                if (!require(fields[i].stamps[j].glyph)) return false;
        return true;
    }
    DWORD calendar(float x, float y, float noise, float bg) const {
        const unsigned gray = channel(bg) * 0x010101;
        const float left = x + 1.025f;
        if (left < 0 || left >= 2.05f) return gray;
        const unsigned index = static_cast<unsigned>(left / (fieldWidth + .025f));
        if (index >= fieldCount) return gray;
        x = left - index * (fieldWidth + .025f) - fieldWidth * .5f;
        const float edge = rim(x, y, fieldWidth * .5f, .062f, .022f);
        if (edge > .002f) return gray;
        float value = 0;
        const auto& f = fields[index];
        for (unsigned i = 0; i < f.count; ++i) {
            const auto& s = f.stamps[i];
            value += ink(glyphs[s.glyph], (x - s.x) / s.w + .5f, (y - s.y) / s.h + .5f);
        }
        value = clamp01(value);
        float m = blend(bg, .104f - .22f * y + noise * .010f, mask(edge));
        m += (.065f - .74f * y) * mask(edge) * (1 - mask(edge + .004f));
        m = blend(m, .071f - .18f * y + noise * .007f, mask(edge + .009f));
        return (channel(blend(m * .97f, .74f, value)) << 16) | (channel(blend(m, .76f, value)) << 8) |
               channel(blend(m * 1.025f, .71f, value));
    }
    DWORD paint(float x, float sy, float noise, const PlateRow& base, const PlateRow& flipped, float flapScale) const {
        const float y = sy - (fieldCount ? .093f : 0), gx = std::abs(x) - .515f, ly = y - .006f;
        const float lx = (gx + (gx < 0 ? .218f : -.218f)) * (x < 0 ? -1 : 1);
        const unsigned i = x < 0 ? (gx > 0 ? 0 : 1) : (gx < 0 ? 2 : 3);
        const float tile = rim(lx, ly, .205f, .365f, .047f);
        float color = 0;
        if (tile > -.003f) {
            const float bg = .013f + .024f * std::exp(-1.5f * (x * x + sy * sy)) + noise * .004f;
            if (fieldCount && std::abs(sy + .523f) <= .072f) return calendar(x, sy + .523f, noise, bg);
            const float border = rim(x, y, 1.025f, .478f, .139f);
            color = bg * (1 - .67f * mask(border - .030f));
            color = blend(color, .146f + .063f * clamp01(.5f - y) - .036f * std::abs(x) + noise * .020f, mask(border));
            color += (.16f - .22f * smooth(-.4f, .45f, y)) * mask(border) * (1 - mask(border + .012f));
            color -= .034f * mask(border + .035f) * (1 - mask(border + .052f));
            const float pocket = rim(gx, ly, .447f, .403f, .061f);
            color = blend(color, .094f, mask(pocket - .008f));
            color = blend(color, .028f - .016f * clamp01(.5f - y), mask(pocket + .003f));
            color = blend(color, .053f, mask(rim(lx, ly - .016f, .206f, .368f, .047f)));
        }
        const auto* next = glyphs[newDigits[i]];
        const bool moving = oldDigits[i] != newDigits[i] && phase < 1;
        float cover = 0, flap = 0;
        if (tile < .003f || (moving && std::abs(lx) < .22f && std::abs(ly) < .42f)) {
            float face = 0;
            if (moving) {
                const auto* old = glyphs[oldDigits[i]];
                const float shadow = lift * clamp01(1 - std::abs(ly - .045f) / (.09f + .14f * lift));
                face = base.paint(ly < 0 || phase >= .86f ? next : old, lx) * (1 - .34f * shadow);
                const bool side = tilt >= 0 ? ly <= 0 : ly >= 0;
                if (side && std::abs(ly) < reach + .012f) {
                    const float tx = lx * flapScale, ty = flipped.y;
                    const float edge = mask(std::abs(std::abs(ly) - reach) - (.002f + .008f * lift)) *
                                       mask(std::abs(lx) - .202f) * lift;
                    cover = std::max(mask(rim(tx, ty, .205f, .365f, .047f)) * mask(std::abs(ly) - reach) *
                                         mask(std::abs(lx) - .216f),
                                     edge);
                    if (cover > 0)
                        flap = flipped.paint(tilt > 0 ? old : next, tx) *
                                   (.50f + (tilt > 0 ? .50f : .44f) * std::abs(tilt) + .11f * lift) +
                               .16f * edge;
                }
            } else
                face = base.paint(next, lx);
            color = blend(color, face + noise * .009f, mask(tile));
            color += .069f * mask(tile) * (1 - mask(tile + .003f)) * clamp01(.50f - ly);
            color = blend(color, .012f, mask(tile) * (1 - smooth(.002f, .005f, std::abs(ly))));
            color += mask(tile) * .036f * (1 - smooth(.001f, .003f, std::abs(ly - .008f)));
            color = blend(color, flap, cover);
        }
        if (std::abs(ly) < .052f && std::abs(std::abs(lx) - .201f) < .018f) {
            const float hx = std::abs(lx) - .201f, v = (hx + .003f) / .006f;
            color = blend(color, .028f + .21f * std::exp(-v * v) * (1 - smooth(.030f, .052f, std::abs(ly))),
                          mask(rim(hx, ly, .016f, .050f, .008f)));
        }
        if (std::abs(x) < .032f && std::abs(std::abs(y) - .083f) < .032f) {
            const float dy = std::abs(y) - .083f, dot = std::sqrt(x * x + dy * dy) - .025f;
            color = blend(color, .05f, mask(dot - .005f));
            color = blend(color, .78f, mask(dot));
        }
        return metal(color);
    }
};
} // namespace
RECT classic_clock_change(RECT board, unsigned before, unsigned after, unsigned flags) {
    const float span = std::min((board.right - board.left) / 2.29f, (board.bottom - board.top) / 1.20f);
    const float cx = (board.left + board.right) * .5f,
                cy = (board.top + board.bottom) * .5f + (.006f + ((flags & calendarOptions) ? .093f : 0)) * span;
    constexpr std::array centers{-.733f, -.297f, .297f, .733f};
    const auto old = digits(before, flags), next = digits(after, flags);
    RECT out{};
    for (unsigned i = 0; i < 4; ++i)
        if (old[i] != next[i]) {
            const float x = cx + centers[i] * span;
            RECT box{
                static_cast<LONG>(std::floor(x - .24f * span)) - 2, static_cast<LONG>(std::floor(cy - .41f * span)) - 2,
                static_cast<LONG>(std::ceil(x + .24f * span)) + 2, static_cast<LONG>(std::ceil(cy + .41f * span)) + 2};
            UnionRect(&out, &out, &box);
        }
    return out;
}
RECT classic_clock_step(RECT board, unsigned before, unsigned after, unsigned flags, float previous, float phase) {
    auto rect = classic_clock_change(board, before, after, flags);
    if (phase <= previous || phase >= 1) return rect; // Starting and finishing can change the sampling scale.
    const float span = std::min((board.right - board.left) / 2.29f, (board.bottom - board.top) / 1.20f);
    const float cy = (board.top + board.bottom) * .5f + (.006f + ((flags & calendarOptions) ? .093f : 0)) * span;
    float upper = 0, lower = 0;
    for (const float p : {previous, phase}) {
        const auto flap = flap_at(p);
        auto& side = flap.tilt >= 0 ? upper : lower;
        side = std::max(side, flap.reach + .012f);
        const float shadow = .09f + .14f * flap.lift;
        upper = std::max(upper, shadow - .045f);
        lower = std::max(lower, shadow + .045f);
    }
    if (previous < .86f && phase >= .86f) lower = std::max(lower, .37f);
    const float padding = 3 + span * .006f;
    rect.top = std::max(rect.top, static_cast<LONG>(std::floor(cy - upper * span - padding)));
    rect.bottom = std::min(rect.bottom, static_cast<LONG>(std::ceil(cy + lower * span + padding)));
    return rect;
}
bool paint_classic_clock(HDC dc, RECT board, RECT clip, unsigned before, unsigned after, float phase, unsigned flags,
                         const ClockDate& date, unsigned frameRate) {
    if (!IntersectRect(&clip, &clip, &board)) return true;
    Face face;
    if (!face.init(before, after, phase, flags, date)) return false;
    const int width = board.right - board.left, height = board.bottom - board.top;
    // Bound the work during a flip. The final frame always uses the full reference resolution.
    float renderLimit = 1920.f;
    RECT samplingBounds = clip;
    if (phase < 1.f && before != after) {
        const RECT changed = classic_clock_change(board, before, after, flags);
        const float area = static_cast<float>(changed.right - changed.left) * (changed.bottom - changed.top);
        RECT overlap{};
        IntersectRect(&overlap, &clip, &changed);
        if (EqualRect(&overlap, &clip) && area > 0 && frameRate) {
            IntersectRect(&samplingBounds, &board, &changed);
            renderLimit = std::min(renderLimit, std::max(width, height) * std::sqrt(8500000.f / (area * frameRate)));
        }
    }
    const float scale = std::min(1.f, renderLimit / std::max(width, height));
    const int sw = static_cast<int>(std::ceil(width * scale)), sh = static_cast<int>(std::ceil(height * scale));
    const float span = std::min(sw / 2.29f, sh / 1.20f);
    const int x0 = static_cast<int>((static_cast<long long>(clip.left - board.left) * sw) / width);
    const int x1 = static_cast<int>((static_cast<long long>(clip.right - board.left) * sw + width - 1) / width);
    int y0 = static_cast<int>((static_cast<long long>(clip.top - board.top) * sh) / height);
    int y1 = static_cast<int>((static_cast<long long>(clip.bottom - board.top) * sh + height - 1) / height);
    constexpr int band = 32;
    // Anchor scaled strips to the same source rows as a complete digit repaint.
    const int first = static_cast<int>((static_cast<long long>(samplingBounds.top - board.top) * sh) / height);
    const int last = static_cast<int>((static_cast<long long>(samplingBounds.bottom - board.top) * sh + height - 1) / height);
    y0 = first + ((y0 - first) / band) * band;
    y1 = std::min(last, first + ((y1 - first + band - 1) / band) * band);
    std::vector<DWORD> pixels(static_cast<size_t>(x1 - x0) * std::min(band, y1 - y0));
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), x1 - x0, 0, 1, 32, BI_RGB};
    const int dx = board.left + MulDiv(x0, width, sw), dw = board.left + MulDiv(x1, width, sw) - dx;
    for (int top = y0; top < y1; top += band) {
        const int rows = std::min(band, y1 - top);
        for (int row = 0; row < rows; ++row) {
            const int iy = top + row;
            const float y = (iy + .5f - sh * .5f) / span;
            const float ly = (y - (face.fieldCount ? .093f : 0)) - .006f;
            const float hinge = std::abs(ly) / std::max(.001f, std::abs(face.tilt) + std::abs(ly) * face.lift / 2.55f);
            const PlateRow base(ly), flipped(ly < 0 ? -hinge : hinge);
            const float flapScale = 1 - hinge * face.lift / 2.55f;
            for (int x = x0; x < x1; ++x) {
                float hash = x * .754877666f + iy * .56984029f;
                pixels[row * (x1 - x0) + x - x0] =
                    face.paint((x + .5f - sw * .5f) / span, y, hash - std::floor(hash) - .5f, base, flipped, flapScale);
            }
        }
        info.bmiHeader.biHeight = -rows;
        const int dy = board.top + MulDiv(top, height, sh), dh = board.top + MulDiv(top + rows, height, sh) - dy;
        if (StretchDIBits(dc, dx, dy, dw, dh, 0, 0, x1 - x0, rows, pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY) == -1)
            return false;
    }
    return true;
}
