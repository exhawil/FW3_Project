#include "neon.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <list>

namespace fw3::design {
namespace {
using namespace Gdiplus;
constexpr auto infinity = std::numeric_limits<float>::infinity();

void horizontal_distances(std::span<const std::uint32_t> mask, std::span<float> distances, int width, int height) {
    // Keep each horizontal band small, then store distances contiguously for the vertical pass.
    constexpr int bandHeight = 16;
    std::vector<float> band(static_cast<std::size_t>(width) * std::min(height, bandHeight));
    for (int top = 0; top < height; top += bandHeight) {
        const int rows = std::min(height - top, bandHeight);
        for (int y = 0; y < rows; ++y) {
            auto* row = band.data() + static_cast<std::size_t>(y) * width;
            const auto* source = mask.data() + static_cast<std::size_t>(top + y) * width;
            int nearest = -1;
            for (int x = 0; x < width; ++x) {
                if (source[x] >> 24 >= 128) nearest = x;
                row[x] = nearest < 0 ? infinity : static_cast<float>((x - nearest) * (x - nearest));
            }
            nearest = width;
            for (int x = width - 1; x >= 0; --x) {
                if (source[x] >> 24 >= 128) nearest = x;
                if (nearest < width) row[x] = std::min(row[x], static_cast<float>((nearest - x) * (nearest - x)));
            }
        }
        for (int x = 0; x < width; ++x) {
            auto* column = distances.data() + static_cast<std::size_t>(x) * height + top;
            for (int y = 0; y < rows; ++y) column[y] = band[static_cast<std::size_t>(y) * width + x];
        }
    }
}

std::uint32_t glow_pixel(Color hue, double intensity, double radiusPixels, double cutoffSquared,
                         float distanceSquared, unsigned coverage) {
    if (coverage == 255 || distanceSquared >= cutoffSquared) return 0;
    const auto t = 1 - std::max(0., std::sqrt(static_cast<double>(distanceSquared)) - .5) / radiusPixels;
    const auto alpha = static_cast<unsigned>(std::lround(intensity * t * t * (255 - coverage) / 255.));
    const auto premultiplied = [alpha](unsigned channel) { return (channel * alpha + 127) / 255; };
    return (alpha << 24) | (premultiplied(hue.GetR()) << 16) | (premultiplied(hue.GetG()) << 8) | premultiplied(hue.GetB());
}

void vertical_glow(std::span<std::uint32_t> mask, std::span<const float> distances, int width, int height,
                   Color hue, double intensity, double radiusPixels) {
    std::vector<int> sites(height);
    std::vector<double> boundaries(height);
    const auto cutoff = radiusPixels + .5;
    const auto cutoffSquared = cutoff * cutoff;
    for (int x = 0; x < width; ++x) {
        const auto* column = distances.data() + static_cast<std::size_t>(x) * height;
        const auto index = [width, x](int y) { return static_cast<std::size_t>(y) * width + x; };
        int used = 0;
        for (int y = 0; y < height; ++y) {
            const auto d = column[y];
            if (d >= cutoffSquared) continue;
            double boundary = -infinity;
            // Keep the lower envelope of the squared distances from each occupied row.
            while (used) {
                const int above = sites[used - 1];
                boundary = (static_cast<double>(d) - column[above] + y * y - above * above) /
                           (2. * (y - above));
                if (boundary > boundaries[used - 1]) break;
                --used;
            }
            sites[used] = y;
            boundaries[used] = used ? boundary : -infinity;
            ++used;
        }
        int row = 0;
        for (int y = 0; y < height; ++y) {
            const auto p = index(y);
            if (!used) {
                mask[p] = 0;
                continue;
            }
            while (row + 1 < used && boundaries[row + 1] < y) ++row;
            const auto dy = y - sites[row];
            mask[p] = glow_pixel(hue, intensity, radiusPixels, cutoffSquared,
                                 static_cast<float>(dy * dy) + column[sites[row]], mask[p] >> 24);
        }
    }
}

Bounds expand(Bounds b, double x, double y) {
    return {b.left - x, b.top - y, b.right + x, b.bottom + y};
}

Bounds intersection(Bounds a, Bounds b) {
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}

bool empty(Bounds b) {
    return b.left >= b.right || b.top >= b.bottom;
}

struct PathGeometry {
    std::unique_ptr<PathData> data;
    FillMode fillMode{};

    bool read(GraphicsPath* path) {
        if (!path || !path->GetPointCount()) return true;
        if (path->GetPointCount() > 8192) return false;
        data = std::make_unique<PathData>();
        fillMode = path->GetFillMode();
        return path->GetPathData(data.get()) == Ok;
    }

    bool operator==(const PathGeometry& other) const {
        if (!data || !other.data) return !data && !other.data;
        const auto& a = *data;
        const auto& b = *other.data;
        return fillMode == other.fillMode && a.Count == b.Count &&
            std::equal(a.Types, a.Types + a.Count, b.Types) &&
            std::equal(a.Points, a.Points + a.Count, b.Points,
                       [](PointF p, PointF q) { return p.X == q.X && p.Y == q.Y; });
    }
};

struct GlowKey {
    Bounds extent;
    double scale, outline;
    LineJoin join;
    ARGB hue;
    int radius, intensity;
    bool fill;
    PathGeometry path, heads;
    bool operator==(const GlowKey&) const = default;
};

struct GlowBitmap {
    std::vector<std::uint32_t> pixels;
    std::unique_ptr<Bitmap> bitmap;
    RectF box;
    void draw(Graphics& destination) const {
        const auto state = destination.Save();
        destination.SetInterpolationMode(InterpolationModeHighQualityBilinear);
        destination.DrawImage(bitmap.get(), box, 0.f, 0.f, static_cast<REAL>(bitmap->GetWidth()),
                              static_cast<REAL>(bitmap->GetHeight()), UnitPixel);
        destination.Restore(state);
    }
};
}

struct NeonCache::Entries {
    struct Entry {
        GlowKey key;
        Bounds frame;
        double sampling;
        GlowBitmap glow;
    };
    std::list<Entry> glows;
    std::size_t bytes{};
};

NeonCache::NeonCache() : entries_(std::make_unique<Entries>()) {}
NeonCache::~NeonCache() = default;

void paint_neon_glow(Gdiplus::Graphics& destination, Gdiplus::GraphicsPath& path, Bounds shapeBounds,
                     Bounds viewport, Bounds dirty, double viewScale, Gdiplus::LineJoin outlineJoin, double outlineWidth,
                     Gdiplus::Color hue, const NeonEffect& effect, bool fillPath, Gdiplus::GraphicsPath* filledHeads,
                     NeonCache* cache) {
    using namespace Gdiplus;
    if (!hue.GetA() || (!fillPath && outlineWidth <= 0)) return;
    Pen outline(Color(255, 0, 0, 0), static_cast<REAL>(outlineWidth));
    outline.SetLineJoin(outlineJoin);
    const auto pad = effect.radius + (outlineWidth / 2) *
        (outlineJoin == LineJoinMiter || outlineJoin == LineJoinMiterClipped ? outline.GetMiterLimit() : 1.);
    const auto extent = expand(shapeBounds, pad, pad);
    if (empty(intersection(extent, dirty))) return;
    GlowKey key{extent, viewScale, outlineWidth, outlineJoin, hue.GetValue(),
                effect.radius, effect.intensity, fillPath, {}, {}};
    if (cache && (!key.path.read(&path) || !key.heads.read(filledHeads))) cache = nullptr;
    if (cache) {
        auto& glows = cache->entries_->glows;
        for (auto it = glows.begin(); it != glows.end(); ++it) {
            if (it->key != key) continue;
            const auto halo = effect.radius + 2 / it->sampling;
            const auto needed = intersection(extent, expand(dirty, halo, halo));
            if (intersection(it->frame, needed) != needed) continue;
            it->glow.draw(destination);
            glows.splice(glows.begin(), glows, it);
            return;
        }
    }
    const double lookaround = effect.radius + 2 / viewScale;
    const auto reference = expand(viewport, lookaround, lookaround);
    // Keep extra canvas around the current view so small pans can reuse the same glow.
    const auto region = cache ?
        expand(reference, (viewport.right - viewport.left) / 4, (viewport.bottom - viewport.top) / 4) : reference;
    const auto frame = intersection(extent, region);
    const auto width = frame.right - frame.left, height = frame.bottom - frame.top;
    if (width <= 0 || height <= 0) return;
    const double maxPixels = cache ? 2 * 1024 * 1024 : 1024 * 1024;
    const double maxSide = cache ? 3068. : 2044.;
    const auto sampleWidth = cache ? std::min(extent.right - extent.left, region.right - region.left) : width;
    const auto sampleHeight = cache ? std::min(extent.bottom - extent.top, region.bottom - region.top) : height;
    const auto sampling = std::min({viewScale, std::sqrt(maxPixels / (sampleWidth * sampleHeight)),
                                    maxSide / std::max(sampleWidth, sampleHeight)});
    const auto neighborhood = effect.radius + 2 / sampling;
    const auto needed = cache ? frame : intersection(frame, expand(dirty, neighborhood, neighborhood));
    if (empty(needed)) return;
    const auto left = std::floor(needed.left * sampling) - 1, top = std::floor(needed.top * sampling) - 1;
    const int w = static_cast<int>(std::ceil(needed.right * sampling) - left + 1);
    const int h = static_cast<int>(std::ceil(needed.bottom * sampling) - top + 1);
    GlowBitmap glow;
    glow.pixels.resize(static_cast<std::size_t>(w) * h);
    glow.bitmap = std::make_unique<Bitmap>(w, h, w * 4, PixelFormat32bppPARGB,
                                          reinterpret_cast<BYTE*>(glow.pixels.data()));
    if (glow.bitmap->GetLastStatus() != Ok) return;
    {
        Graphics mask(glow.bitmap.get());
        mask.SetPageUnit(UnitPixel);
        mask.SetSmoothingMode(SmoothingModeAntiAlias);
        Matrix transform(static_cast<REAL>(sampling), 0, 0, static_cast<REAL>(sampling),
                         static_cast<REAL>(-left), static_cast<REAL>(-top));
        mask.SetTransform(&transform);
        SolidBrush solid(Color(255, 0, 0, 0));
        if (fillPath) mask.FillPath(&solid, &path);
        if (outlineWidth > 0) mask.DrawPath(&outline, &path);
        if (filledHeads && filledHeads->GetPointCount()) mask.FillPath(&solid, filledHeads);
    }

    auto storage = std::make_unique_for_overwrite<float[]>(glow.pixels.size());
    const std::span<float> distances(storage.get(), glow.pixels.size());
    horizontal_distances(glow.pixels, distances, w, h);
    vertical_glow(glow.pixels, distances, w, h, hue, hue.GetA() * effect.intensity / 100., effect.radius * sampling);

    glow.box = RectF(static_cast<REAL>(left / sampling), static_cast<REAL>(top / sampling),
                     static_cast<REAL>(w / sampling), static_cast<REAL>(h / sampling));
    glow.draw(destination);
    if (cache) {
        auto& entries = *cache->entries_;
        constexpr std::size_t budget = 24 * 1024 * 1024;
        const auto bytes = glow.pixels.size() * sizeof(std::uint32_t);
        while (!entries.glows.empty() && (entries.bytes + bytes > budget || entries.glows.size() >= 32)) {
            entries.bytes -= entries.glows.back().glow.pixels.size() * sizeof(std::uint32_t);
            entries.glows.pop_back();
        }
        entries.glows.push_front({std::move(key), frame, sampling, std::move(glow)});
        entries.bytes += bytes;
    }
}
}
