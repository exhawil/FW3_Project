#pragma once
#include "image.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace imageview {
enum class FitMode { actual = 0, vertical = 1, horizontal = 2, proportional = 3 };
enum class Filter { nearest = 0, linear = 1, cubic = 2, fsr = 3, artcnn = 4, spanv2 = 5 };

struct ViewTransform {
    double m11 = 1, m12 = 0, m21 = 0, m22 = 1, x = 0, y = 0;
    bool active() const { return m11 != 1 || m12 != 0 || m21 != 0 || m22 != 1; }

    static ViewTransform around(double cosine, double sine, bool flipX, bool flipY, double cx = 0, double cy = 0) {
        const double sx = flipX ? -1.0 : 1.0, sy = flipY ? -1.0 : 1.0;
        const double a = cosine * sx, b = sine * sy, c = -sine * sx, d = cosine * sy;
        return {a, b, c, d, cx - (cx * a + cy * c), cy - (cx * b + cy * d)};
    }
};

struct DrawRegion {
    double left, top, right, bottom;
    double sourceLeft, sourceTop, sourceRight, sourceBottom;
    bool visible() const { return right > left && bottom > top; }
    bool operator==(const DrawRegion&) const = default;
};

struct ViewGeometry {
    FitMode mode = FitMode::proportional;
    Filter filter = Filter::fsr;
    double zoom = 1.0;
    double panX = 0.0, panY = 0.0;
    int halfDegrees = 0;
    double cosine = 1.0, sine = 0.0;
    bool flipX = false, flipY = false;

    void reset() { zoom = 1.0; panX = panY = 0.0; }
    void reset_image() {
        reset();
        reset_rotation();
        flipX = flipY = false;
    }
    void reset_rotation() {
        halfDegrees = 0;
        cosine = 1.0;
        sine = 0.0;
    }
    void rotate(int steps) {
        halfDegrees = (halfDegrees + steps + 1080) % 720 - 360;
        const double radians = halfDegrees * (std::numbers::pi / 360.0);
        cosine = std::cos(radians);
        sine = std::sin(radians);
    }
    ViewTransform transform(SIZE area) const {
        if (!halfDegrees && !flipX && !flipY) return {};
        const double cx = area.cx / 2.0 + panX, cy = area.cy / 2.0 + panY;
        return ViewTransform::around(cosine, sine, flipX, flipY, cx, cy);
    }
    bool can_pan(SIZE area, const Image& image) const {
        const auto ratio = scale(area, image);
        return rotated_width(image) * ratio > area.cx + 0.5 || rotated_height(image) * ratio > area.cy + 0.5;
    }
    double scale(SIZE area, const Image& image) const {
        const double widthScale = double(area.cx) / rotated_width(image);
        const double heightScale = double(area.cy) / rotated_height(image);
        switch (mode) {
        case FitMode::actual: return zoom;
        case FitMode::vertical: return zoom * heightScale;
        case FitMode::horizontal: return zoom * widthScale;
        case FitMode::proportional: return zoom * std::min(widthScale, heightScale);
        }
        return zoom;
    }
    void limit(SIZE area, const Image& image) {
        const auto ratio = scale(area, image);
        const auto maxX = std::max(0.0, (rotated_width(image) * ratio - area.cx) / 2);
        const auto maxY = std::max(0.0, (rotated_height(image) * ratio - area.cy) / 2);
        panX = std::clamp(panX, -maxX, maxX);
        panY = std::clamp(panY, -maxY, maxY);
    }
    void replace_preview(SIZE area, const Image& preview, const Image& original, bool actualRequested) {
        // Fit modes already express zoom relative to the viewport. At 100% the
        // preview's pixels are a different unit, so keep its displayed size.
        if (mode == FitMode::actual && !actualRequested)
            zoom *= std::min(rotated_width(preview) / rotated_width(original),
                             rotated_height(preview) / rotated_height(original));
        limit(area, original);
    }
    void magnify(SIZE area, const Image& image, POINT anchor, double factor, bool constrain = true,
                 double maximum = 64.0) {
        const auto old = zoom;
        zoom = std::clamp(zoom * factor, std::min(0.05, old), maximum);
        const auto change = zoom / old;
        const auto x = anchor.x - area.cx / 2.0;
        const auto y = anchor.y - area.cy / 2.0;
        panX = x - (x - panX) * change;
        panY = y - (y - panY) * change;
        if (constrain) limit(area, image);
    }
    DrawRegion region(SIZE area, const Image& image, ViewTransform transform) const {
        const auto ratio = scale(area, image);
        if (ratio <= 0.0) return {};
        const auto width = image.sourceWidth * ratio;
        const auto height = image.sourceHeight * ratio;
        // At 1:1 a half-pixel origin puts nearest samples on texel boundaries.
        // Snap before clipping so both the destination and source stay aligned.
        const bool pixelGrid = filter == Filter::nearest && !halfDegrees &&
                               std::abs(ratio - 1.0) < 1e-12;
        const auto origin = [pixelGrid](double value) {
            return pixelGrid ? std::floor(value + 0.5) : value;
        };
        const auto left = origin((area.cx - width) / 2 + panX);
        const auto top = origin((area.cy - height) / 2 + panY);
        double clipLeft = 0, clipTop = 0, clipRight = area.cx, clipBottom = area.cy;
        if (transform.active()) {
            // The inverse of the orthogonal transform is its transpose.
            const auto halfX = area.cx / 2.0, halfY = area.cy / 2.0;
            const auto x = halfX - transform.x, y = halfY - transform.y;
            const auto cx = transform.m11 * x + transform.m12 * y;
            const auto cy = transform.m21 * x + transform.m22 * y;
            const auto dx = std::abs(transform.m11) * halfX + std::abs(transform.m12) * halfY;
            const auto dy = std::abs(transform.m21) * halfX + std::abs(transform.m22) * halfY;
            clipLeft = cx - dx; clipRight = cx + dx;
            clipTop = cy - dy; clipBottom = cy + dy;
        }
        const auto l = std::max(clipLeft, left), t = std::max(clipTop, top);
        const auto r = std::min(clipRight, left + width), b = std::min(clipBottom, top + height);
        if (r <= l || b <= t) return {};
        const auto sx = image.width / width, sy = image.height / height;
        return {l, t, r, b, (l - left) * sx, (t - top) * sy,
                (r - left) * sx, (b - top) * sy};
    }
private:
    double rotated_width(const Image& image) const {
        return image.sourceWidth * std::abs(cosine) + image.sourceHeight * std::abs(sine);
    }
    double rotated_height(const Image& image) const {
        return image.sourceWidth * std::abs(sine) + image.sourceHeight * std::abs(cosine);
    }
};
}
