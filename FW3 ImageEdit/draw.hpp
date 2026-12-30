#pragma once
#include "document.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <optional>
#include <span>
#include <algorithm>
#include <cmath>

struct ID2D1RenderTarget;
struct ID2D1Brush;
struct IDWriteTextLayout;

namespace edit {
enum class InkKind { line, rectangle, ellipse, filledRectangle, filledEllipse, arrow, highlighter,
                     roundedRectangle, filledRoundedRectangle, text, bucket, fill, gradient, bitmap, pattern };
enum class PatternKind { checker, stripes, dots };
inline constexpr int defaultCornerRadius=16,maxCornerRadius=maxSide/2;
constexpr bool rounded_shape(InkKind kind) {
    return kind==InkKind::roundedRectangle||kind==InkKind::filledRoundedRectangle;
}
constexpr bool filled_shape(InkKind kind) {
    return kind==InkKind::filledRectangle||kind==InkKind::filledEllipse||kind==InkKind::filledRoundedRectangle;
}
constexpr bool line_shape(InkKind kind) {return kind==InkKind::line||kind==InkKind::arrow;}
enum class TextWeight { regular, light, bold };
enum class TextAlign { left, center, right };
enum class TextEffect { none, shadow, neon, emboss, smoothNeon };
enum class StrokePattern { solid, dash, dot, dashDot, dashDotDot };
enum class Arrowhead { none, triangle, open, stealth, diamond, oval };
inline constexpr wchar_t defaultTextFamily[]=L"Segoe UI";
struct TextFamily {
    std::wstring name,label;
};
std::vector<TextFamily> list_text_families();
struct TextStyle {
    TextWeight weight{};
    bool italic{};
    int outline{};
    Pixel outlineColor{};
    TextEffect effect{};
    int effectStrength=100, effectOpacity=100;
    std::wstring family;
    std::optional<Pixel> effectColor;
    TextAlign align{};
    int lineSpacing=100,tracking{};
    bool has_effect() const {
        return effect!=TextEffect::none&&effectStrength&&effectOpacity&&(!effectColor||(*effectColor>>24));
    }
    bool decorated() const {return outline||has_effect();}
};
struct GradientStop {
    int percent{};
    Pixel color{};
    bool operator==(const GradientStop&) const=default;
};
inline constexpr size_t gradientStopLimit=8;
struct Ink {
    InkKind kind{};
    bool antialias=true;
    int size=12;
    Pixel color{};
    POINT start{},end{};
    std::wstring text;
    Pixel endColor{};
    int tolerance{};
    bool global{}, merged{}, radial{}, outline{};
    Affine matrix=identityAffine;
    TextStyle textStyle{};
    std::shared_ptr<Image> bitmap{};
    int cornerRadius=defaultCornerRadius;
    bool outlineColorSet{};
    PatternKind pattern{};
    StrokePattern strokePattern{};
    std::optional<Arrowhead> startHead, endHead;
    std::vector<GradientStop> gradientStops;
};

inline Pixel pattern_pixel(const Ink& ink,int x,int y) {
    const int tile=ink.size;
    const int period=ink.pattern==PatternKind::dots?tile:2*tile;
    x=(x%period+period)%period;
    y=(y%period+period)%period;
    const int dx=x*2+1-tile,dy=y*2+1-tile;
    const bool primary=ink.pattern==PatternKind::checker?(x<tile)==(y<tile):
        ink.pattern==PatternKind::stripes?(x+y)%period<tile:4*(dx*dx+dy*dy)<=tile*tile;
    return primary?ink.color:ink.endColor;
}

class GradientRamp {
public:
    explicit GradientRamp(const Ink& ink);
    Pixel at(int x,int y) const {
        const double col=x-origin_.x,row=y-origin_.y;
        if(radial_) {
            const double distance=row*row+col*col;
            return colors_[distance<length_?unsigned(std::sqrt(distance)*factor_+0.5):256];
        }
        return colors_[unsigned(std::clamp((col*dx_+row*dy_)*factor_,0.0,256.0)+0.5)];
    }
private:
    POINT origin_{};
    double dx_{},dy_{},length_{},factor_{};
    bool radial_{};
    std::array<Pixel,257> colors_;
};

struct ShapeSnap {
    D2D1_POINT_2F delta;
    D2D1_POINT_2F point;
};
POINT constrained_shape_end(InkKind kind,POINT start,POINT end);
std::span<const D2D1_POINT_2F> shape_anchors(const Ink& ink,std::array<D2D1_POINT_2F,4>& points);
std::optional<ShapeSnap> snap_shape_move(const Document& doc,D2D1_POINT_2F delta,D2D1_SIZE_F scale,float radius);

Ink parse_ink(std::wstring_view command);
std::wstring describe_ink(const Ink& ink);
RECT ink_bounds(const Ink& ink,IDWriteTextLayout* layout=nullptr);
bool render_ink(Document& doc,const Ink& ink,const Selection* selection,const Image* merged=nullptr,
                IDWriteTextLayout* textLayout=nullptr,std::stop_token stop={},
                std::shared_ptr<const Selection>* bucketRegion=nullptr);
void draw_shape(ID2D1RenderTarget& target,ID2D1Brush& brush,const Ink& shape,
                const D2D1_MATRIX_3X2_F* transform=nullptr);
Pixel default_effect_color(TextEffect effect);
struct GlowBitmap {
    Microsoft::WRL::ComPtr<ID2D1Bitmap> image;
    ID2D1RenderTarget* target{};
    D2D1_RECT_F bounds{};
    float radius{};
    Pixel color{};
    bool antialias{};
};
struct ShapeArtwork {
    GlowBitmap glow;
    POINT start{},end{};
    Affine transform{};
    InkKind kind{};
    int size{},cornerRadius{};
    bool outline{};
    StrokePattern strokePattern{};
    std::optional<Arrowhead> startHead,endHead;
};
void paint_vector_shape(ID2D1RenderTarget& target,ID2D1SolidColorBrush& brush,const Ink& ink,
                        const D2D1_MATRIX_3X2_F* transform=nullptr,float alpha=1.f,ShapeArtwork* artwork=nullptr);
struct TextArtwork {
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    Microsoft::WRL::ComPtr<ID2D1GeometryGroup> geometry;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundedStroke;
    GlowBitmap glow;
    void prepare(const Ink& ink);
    void draw(ID2D1RenderTarget& target,ID2D1SolidColorBrush& brush,const Ink& ink,bool mask=false);
private:
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format_;
    std::wstring family_;
    int size_{};
    TextWeight weight_{};
    bool italic_{};
};
Ink shape_outline(const Ink& shape);
Ink parse_vector(std::wstring_view command);
std::wstring describe_vector(const Ink& ink);
std::wstring describe_bitmap_vector(const Affine& matrix,int width,int height);
std::wstring vector_layer_name(const Document& doc,const Ink& ink);
void refresh_vector(Document& doc,IDWriteTextLayout* textLayout=nullptr);
void change_vector(Document& doc,Ink ink,bool create);
void paste_object(Document& doc,std::shared_ptr<Image> image,POINT offset);
void place_object(Document& doc,std::shared_ptr<Image> image);
Affine parse_affine(std::wstring_view values);
std::wstring describe_affine(const Affine& matrix);
void transform_object_mask(Layer& layer,RECT canvas,const Affine& matrix);
void transform_vector(Document& doc,const Affine& matrix,bool moveMask=true);
}
