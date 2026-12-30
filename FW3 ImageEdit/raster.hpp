#pragma once
#include "affine.hpp"
#include <windows.h>
#include <cstdint>
#include <memory>
#include <functional>
#include <atomic>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace edit {
using Pixel = std::uint32_t; // Straight BGRA, little endian.
constexpr Pixel mix_pixels(Pixel first,Pixel last,unsigned t) {
    const unsigned a=(first>>24)*(256-t),b=(last>>24)*t,total=a+b;
    if(!total) return 0;
    Pixel result=((total+128)/256)<<24;
    if(!b||((first^last)&0xffffffu)==0) return result|(first&0xffffffu);
    if(!a) return result|(last&0xffffffu);
    if(total==255u*256u) {
        // Both endpoints are opaque. Each channel sum is at most
        // 255 * 256, so red and blue can share independent 16-bit lanes.
        constexpr Pixel redBlue=0x00ff00ffu,green=0x0000ff00u;
        const unsigned inverse=256-t;
        const auto rb=(((first&redBlue)*inverse+(last&redBlue)*t+0x00800080u)>>8)&redBlue;
        const auto g=(((first&green)*inverse+(last&green)*t+0x00008000u)>>8)&green;
        return 0xff000000u|rb|g;
    }
    for(unsigned bit=0;bit<24;bit+=8)
        result|=((((first>>bit)&255)*a+((last>>bit)&255)*b+total/2)/total)<<bit;
    return result;
}
constexpr int pixel_brightness(Pixel value) {
    return (54*((value>>16)&255)+183*((value>>8)&255)+19*(value&255)+128)>>8;
}
inline constexpr int maxSide = 16384;
inline constexpr int maxBrushSize=1024;
inline constexpr size_t maxPixels = 64 * 1024 * 1024;

struct Image {
    struct ReleasePixels { void operator()(Pixel* data) const noexcept { if (data) VirtualFree(data,0,MEM_RELEASE); } };
    int width{}, height{};
    std::unique_ptr<Pixel[],ReleasePixels> pixels;
    Pixel* row(int y) { return pixels.get() + size_t(y) * width; }
    const Pixel* row(int y) const { return pixels.get() + size_t(y) * width; }
    size_t count() const { return size_t(width) * height; }
    RECT bounds() const { return {0, 0, width, height}; }
    UINT stride() const { return UINT(width) * sizeof(Pixel); }
};

enum class Kind { rotate, flipX, flipY, gray, invert, crop, resize, trim, stroke, erase, adjust, canvasSize, blur, sharpen,
                  rotateCounterclockwise, rotate180, posterize, threshold, pixelate, sepia, rotateAngle, whiteBalance,
                  exposure, autoLevel, shadowsHighlights, invertAlpha, colorToAlpha, vignette, pencil, clone,
                  levels, curves };
enum class ToneChannel { rgb, red, green, blue };
inline constexpr const wchar_t* toneChannels[]{L"rgb",L"red",L"green",L"blue"};
constexpr bool is_stroke(Kind kind) {
    return kind==Kind::stroke||kind==Kind::erase||kind==Kind::pencil||kind==Kind::clone;
}
inline constexpr int filterRadiusLimit=64;
inline constexpr int pixelateBlockLimit=128;
inline constexpr int exposureLimitTenths=40;
inline constexpr int vignetteRadiusLimit=99;
constexpr bool is_layer_adjustment(Kind kind) {
    return kind==Kind::gray||kind==Kind::invert||kind==Kind::adjust||kind==Kind::blur||kind==Kind::sharpen||
        kind==Kind::posterize||kind==Kind::threshold||kind==Kind::pixelate||kind==Kind::sepia||
        kind==Kind::whiteBalance||kind==Kind::exposure||kind==Kind::autoLevel||kind==Kind::shadowsHighlights||
        kind==Kind::invertAlpha||kind==Kind::colorToAlpha||kind==Kind::vignette||
        kind==Kind::levels||kind==Kind::curves;
}
enum class Anchor { topLeft, top, topRight, left, center, right, bottomLeft, bottom, bottomRight };
enum class Mirror { horizontal, vertical, both };
struct Operation {
    Kind kind{};
    RECT area{};
    int width{}, height{}, brush{};
    Pixel color{};
    std::vector<POINT> points;
    std::vector<uint16_t> diameters;
    int pickup{},grain{};
    enum class Tip { round,flat,ink } tip{};
    bool quality{};
    int brightness{},contrast{},hue{},saturation{},black{},white{255};
    Anchor anchor=Anchor::center;
    int radius{}, strength=100;
    int levels=6;
    int thresholdMin=128,thresholdMax=255;
    int blockSize=12;
    int angleTenths{};
    bool expandRotation{};
    int temperature{},tint{};
    int exposureTenths{};
    int shadows{},highlights{};
    int centerX=50,centerY=50;
    POINT cloneSource{};
    bool cloneMerged{};
    bool heal{};
    int hardness=100;
    bool smoothStroke{};
    bool keepAlpha{};
    ToneChannel toneChannel{};
    int gamma=100;
    std::vector<POINT> curve;
};
std::array<Pixel,256> tone_lookup(const Operation& op);
struct StrokeStabilizer {
    explicit StrokeStabilizer(POINT start):endpoint(start),x(start.x),y(start.y) {}
    POINT advance(POINT point,int strength);
    POINT endpoint;
    double x,y;
};
constexpr bool feathered_brush(const Operation& op) {
    return !op.diameters.empty()||op.smoothStroke||op.heal||(op.brush>1&&op.hardness<100);
}
struct StrokeStart {
    int percent=100;
    double distance{};
    int previousWidth{};
    void append(Operation& op,POINT point,int width);
};
bool taper_end(Operation& op,int percent);
constexpr bool blended_brush(const Operation& op) {return op.keepAlpha||op.strength<100||feathered_brush(op);}
constexpr bool neutral_adjustment(const Operation& op) {
    return (op.kind==Kind::posterize&&op.levels==256)||
        ((op.kind==Kind::sepia||op.kind==Kind::colorToAlpha||op.kind==Kind::vignette)&&!op.strength)||
        (op.kind==Kind::whiteBalance&&!op.temperature&&!op.tint)||
        (op.kind==Kind::exposure&&!op.exposureTenths)||
        (op.kind==Kind::shadowsHighlights&&!op.shadows&&!op.highlights)||
        (op.kind==Kind::adjust&&!op.brightness&&!op.contrast&&!op.hue&&!op.saturation&&!op.black&&op.white==255);
}
constexpr bool unchanged_size(const Operation& op,int width,int height) {
    return (op.kind==Kind::resize||op.kind==Kind::canvasSize)&&op.width==width&&op.height==height;
}
std::optional<Operation> automatic_levels(const Image& image,RECT content,const struct Selection* selection,
                                          std::stop_token stop);
constexpr bool unchanged_geometry(const Operation& op,int width,int height) {
    return unchanged_size(op,width,height)||(op.kind==Kind::rotateAngle&&!op.angleTenths);
}

bool size_valid(int width, int height);
// Virtual memory supplies zeroed pixels without touching unused rows.
std::shared_ptr<Image> allocate(int width, int height);
std::shared_ptr<Image> create(int width, int height, Pixel color = 0);
using ScanlineReader=std::function<void(int first,int count,Pixel* destination)>;
std::shared_ptr<Image> reduce_scanlines(int width,int height,SIZE target,const ScanlineReader& read,
                                        std::stop_token stop={},bool quality=true);
std::pair<std::shared_ptr<Image>,RECT> translate_pixels(const Image& image,RECT region,POINT delta);
void mask_gray_row(const Pixel* source,Pixel* output,int count);
Pixel parse_color(std::wstring_view text);
std::wstring color_text(Pixel color);
Operation parse_operation(std::wstring_view text);
std::wstring describe(const Operation& operation);
std::shared_ptr<Image> transform(const std::shared_ptr<Image>& source,const Operation& operation,
                                 const struct Selection* selection=nullptr,std::stop_token stop={});
POINT canvas_offset(const Operation& operation,int width,int height);
RECT mirror_bounds(RECT region,int width,int height,Mirror mirror);
std::shared_ptr<Image> mirror_pixels(const Image& source,RECT region,Mirror mirror,std::stop_token stop={});
std::shared_ptr<Image> transpose_pixels(const Image& image,bool flipX,bool flipY,std::stop_token stop={});
std::shared_ptr<Image> filter_pixels(const Image& source,RECT content,RECT region,const Operation& op,
                                    const struct Selection* selection,std::stop_token stop);
std::shared_ptr<Image> feather_mask(RECT canvas,RECT content,int radius,std::stop_token stop,
                                    const Image* source,const Selection* selection);
std::shared_ptr<Image> rotate_pixels(const Image& source,RECT& content,RECT canvas,const Affine& matrix,
                                     bool quality,std::stop_token stop);
Pixel interpolate(const Image& image,double x,double y,const struct Selection* selection=nullptr);

struct RecoveryRead;
class Patch {
public:
    Patch()=default;
    explicit Patch(int diameter,const std::shared_ptr<RecoveryRead>& writer={}):
        writer_(writer),shift_(diameter<=8?4:diameter<=24?5:6) {}
    int row_remaining(int x) const {
        const int side=1<<shift_;
        return side-(x&(side-1));
    }
    void remember(const Image& image, RECT region);
    const Pixel* original_row(const Image& image,int x,int y) const;
    RECT swap(Image& image,bool restoreOnly=false);
    template<class Visit> void for_each_area(Visit visit) const {
        for(const auto& item:tiles_) visit(item.second.area);
    }
    size_t bytes() const { return bytes_; }
private:
    struct Tile { RECT area; std::unique_ptr<Pixel[]> data; };
    std::unordered_map<int, Tile> tiles_;
    std::weak_ptr<RecoveryRead> writer_;
    // Immutable for this stroke. The coverage grid has its own fixed size.
    unsigned shift_=6;
    int tile_index(int x,int y) const {return ((y>>shift_)*(maxSide/16))+(x>>shift_);}
    RECT lastCaptured_{};
    size_t bytes_{};
};

// Only the UI writes to the protected layer. Before changing a tile, it
// preserves its first version for the reader, across any number of strokes.
struct RecoveryRead {
    std::mutex mutex;
    std::atomic_bool cancelled{};
    const Image* protectedLayer{};
    Patch original;
    void interrupt() {
        cancelled=true;
        std::lock_guard finishCurrentRead(mutex);
    }
    void preserve(const Image& image,RECT area);
};

class StrokeCoverage {
public:
    static constexpr int side=64;
    struct Tile {
        uint8_t amount[side*side]{};
        std::unique_ptr<uint16_t[]> edges;
    };
    Tile& tile(int x,int y);
    // Coverage belongs to one stroke, with a fixed tip, selection and destination.
    bool repeated(POINT a,POINT b,int startWidth,int endWidth);
    const uint8_t* soft_pattern(int dx,int dy,int width,int height,float bias,float inverseLength,
                                float outerSquared,float inverseFade,unsigned ignored);
    std::optional<Pixel> pigment;
    std::optional<std::array<int,3>> healOffset;
private:
    struct Segment {
        LONG ax,ay,bx,by;
        int start,end;
        bool operator==(const Segment&) const=default;
    };
    // One stroke has fixed hardness, strength and tip. Only constant-width
    // round strokes use these translated samples.
    struct Pattern {
        int dx{},dy{},width{},height{};
        std::unique_ptr<uint8_t[]> samples;
    };
    std::array<Pattern,8> patterns_{};
    unsigned nextPattern_{};
    std::array<Segment,8> recent_{};
    unsigned next_{};
    std::unordered_map<int,Tile> tiles_;
};

// Per pointer sample, independent of undo tiles accumulated by earlier samples.
struct StrokeDamage {
    static constexpr int rows=64;
    RECT bands[(maxSide+rows-1)/rows]{};
    void include(RECT r) {
        auto& band=bands[r.top/rows];
        UnionRect(&band,&band,&r);
    }
    template<class Visit> void for_each_area(Visit visit) const {
        for(const auto& band:bands) if(!IsRectEmpty(&band)) visit(band);
    }
};

struct StrokeSource {
    const Image* image{};
    const Patch* snapshot{};
    POINT offset{};
    StrokeCoverage* coverage{};
    const Image* originalDestination{};
    Pixel initialDestination{};
    bool mask{};
    size_t sampleIndex{};
    StrokeDamage* damage{};
};

RECT stroke(Image& image, POINT a, POINT b, const Operation& op, RECT clip, Patch* undo = nullptr,
            const struct Selection* selection = nullptr,StrokeSource source={});
}
