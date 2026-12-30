#pragma once
#include "Fw3Ui.hpp"
#include "raster.hpp"
#include "selection.hpp"
#include "draw.hpp"
#include "codec.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace edit {
int canvas_reduction(const Image& image,RECT screen);
RECT selection_damage(const Image& image,RECT screen,RECT bounds,int pixel);
RECT brush_damage(const Image& image,RECT screen,RECT pixels);
struct UploadRegion {
    const Pixel* src;
    int width,height;
    size_t offset;
};
void reduce_upload_tiles(std::span<const UploadRegion> regions,int stride,Pixel* dst,int reduction);
struct Ink;
struct Document;
struct LiveTransform {
    const Document& document;
    const Selection* selection;
    Affine matrix;
    IDWriteTextLayout* textLayout{};
    const Ink* fill{};
    bool panning{};
    uint64_t vectorGroup{};
};
struct TextCursor {
    D2D1_MATRIX_3X2_F projection{};
    std::span<const DWRITE_HIT_TEST_METRICS> selection;
    D2D1_POINT_2F top{},bottom{};
};
struct TransformBox {
    std::array<D2D1_POINT_2F,8> handles{};
    D2D1_POINT_2F rotate{};
};
struct SelectionHint {
    POINT position;
    Combine combine;
};
TransformBox transform_box(const std::array<D2D1_POINT_2F,4>& corners,float rotateOffset);
D2D1_POINT_2F source_marker_center(POINT p,const Image& image,RECT area);
RECT marker_damage(D2D1_POINT_2F before,D2D1_POINT_2F after);
struct Overlay {
    RECT bounds{};
    std::span<const Edge> edges;
    std::span<const POINT> polygon;
    const POINT* polygonEnd{};
    const POINT* sourceMarker{};
    std::optional<std::array<D2D1_POINT_2F,2>> line;
    std::optional<D2D1_POINT_2F> snapPoint;
    std::optional<SelectionHint> selectionHint;
    bool ellipse{};
    bool rawMask{};
    const Image* adjustment{};
    RECT adjustmentArea{};
    const Image* reducedPreview{}; // already premultiplied
    int previewScale{1};
    const Ink* preview{};
    int grid{};
    bool pixelGrid{};
    int ants{};
    Affine outline=identityAffine;
    const TransformBox* box{};
    bool outlineOnly{};
    bool object{};
    bool crop{};
    const LiveTransform* live{};
    const Document* outside{};
    const TextCursor* textCursor{};
};
class Canvas {
public:
#ifdef FW3_CANVAS_TEST
    void bypass_outline_cache() { bypassOutline_=true; }
    size_t outline_full_bytes() const {
        const auto& r=outlineCache_.clip;
        return size_t(r.right-r.left)*(r.bottom-r.top)*4*outlineCache_.phases.size();
    }
    size_t outline_bytes() const {
        size_t bytes=0;
        if(outlineCache_.underlay) {
            const auto size=outlineCache_.underlay->GetPixelSize();
            bytes+=size_t(size.width)*size.height*4;
        }
        for(const auto& phase:outlineCache_.phases) if(phase) {
            const auto size=phase->GetPixelSize();
            bytes+=size_t(size.width)*size.height*4;
        }
        return bytes;
    }
    unsigned outline_hits() const { return outlineHits_; }
    void use_test_dc() { dcOnly_=true; }
    size_t previous_bytes() const { return previousBytes_; }
#endif
    void reset();
    bool switch_visibility(const std::shared_ptr<Image>& before,const std::shared_ptr<Image>& after);
    void drop_visibility();
    void clear_transform();
    void refresh_vector_preview(bool textChanged);
    void patch(RECT area);
    bool paint(HWND window,HDC dc,const fw3::ui::Context& ui,const Image& image,
               RECT imageRect, const Overlay& overlay,RECT damage={});
    bool hardware() const { return hardware_; }
    bool animated_outline() const { return animatedOutline_; }
private:
    struct Level {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        RECT dirty{};
        bool transparent{};
        int reduction{};
        size_t bytes() const {
            if(!bitmap) return 0;
            const auto size=bitmap->GetPixelSize();
            return size_t(size.width)*size.height*sizeof(Pixel);
        }
    };
    struct Tile {Level current,previous;};
    size_t previousBytes_{};
    std::weak_ptr<Image> comparison_;
    bool comparing_{};
    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> target_;
    Microsoft::WRL::ComPtr<ID2D1BitmapBrush> checker_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> gridBrush_,markerBrush_,frameBrush_;
    std::array<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>,8> dashed_;
    std::vector<Tile> tiles_;
    std::vector<Pixel> upload_;
    using Bitmap=Microsoft::WRL::ComPtr<ID2D1Bitmap>;
    struct OutlineCache {
        std::vector<Edge> edges;
        RECT image{},placement{},clip{};
        float width{};
        struct Strip { D2D1_RECT_U source; D2D1_POINT_2U atlas; };
        std::vector<Strip> strips;
        D2D1_SIZE_U packed{};
        void layout(float scaleX,float scaleY,LONG pad);
        bool store(ID2D1RenderTarget* target,ID2D1BitmapRenderTarget* surface,Bitmap& phase);
        void paint(ID2D1RenderTarget* target,ID2D1Bitmap* phase) const;
        Bitmap underlay;
        std::array<Bitmap,8> phases;
    } outlineCache_;
#ifdef FW3_CANVAS_TEST
    bool bypassOutline_{};
    unsigned outlineHits_{};
#endif
    std::vector<std::vector<Bitmap>> layers_;
    std::vector<Bitmap> movingTiles_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> liveBrush_;
    Microsoft::WRL::ComPtr<ID2D1Layer> liveLayer_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> hintFormat_;
    int hintFontSize_{};
    TextArtwork liveText_;
    Bitmap panText_;
    bool panTextAttempted_{};
    ShapeArtwork liveShape_;
    ShapeArtwork sampledShape_;
    Bitmap liveSample_;
    std::unique_ptr<Apartment> shapeSampleCom_;
    Microsoft::WRL::ComPtr<IWICBitmap> shapeSample_;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> shapeSampler_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> shapeSampleBrush_;
    std::vector<Pixel> shapePixels_;
    RECT sampleView_{},sampleImage_{};
    RECT imageBounds_{},lastPlacement_{};
    Affine sampleMatrix_{};
    std::optional<std::array<int64_t,10>> sampleFill_;
    std::vector<GradientStop> sampleGradientStops_;
    int columns_{}, rows_{};
    bool hardware_{},softwareOnly_{},dcOnly_{},animatedOutline_{};
    HRESULT prepare(HWND window,HDC dc,RECT area,const fw3::ui::Context& ui);
    HRESULT draw(const Image& image, RECT imageRect, const Overlay& overlay, const fw3::ui::Context& ui,RECT damage);
    HRESULT draw_transform(const LiveTransform& live,RECT screen,D2D1_SIZE_U viewport,const RECT* margin=nullptr);
    bool draw_pan_text(const Ink& ink,RECT bounds);
    HRESULT draw_sampled_transform(const LiveTransform& live,RECT screen,D2D1_SIZE_U viewport);
    HRESULT sample_vector_shape(const Ink& ink,const Affine& transform,float left,float top,
                               float stepX,float stepY,int width,int height);
    void discard();
};
}
