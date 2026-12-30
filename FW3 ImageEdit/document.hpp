#pragma once
#include "codec.hpp"
#include "affine.hpp"

namespace edit {
enum class Blend : unsigned char { normal, multiply, screen, overlay, darken, lighten, difference, exclusion, hardLight,
                                   additive, colorDodge, colorBurn, softLight, subtract, divide, count };
inline constexpr size_t layerLimit = 64;
inline constexpr size_t layerNameLimit = 64;
inline constexpr size_t pixelBudget = 256u * 1024 * 1024;

struct Ink;
struct Selection;
inline constexpr size_t namedSelectionLimit=16,namedSelectionBudget=maxPixels;
struct NamedSelection {
    std::wstring name;
    std::shared_ptr<const Selection> selection;
};
struct Layer {
    std::wstring name;
    std::shared_ptr<Image> image;
    RECT content{};
    int opacity = 100;
    bool visible = true;
    Blend blend = Blend::normal;
    std::shared_ptr<const Ink> vector{};
    RECT vectorBounds{};
    std::shared_ptr<Image> mask{};
    bool locked{};
    int maskDensity=100;
    bool maskEnabled=true;
    // Original coverage of a transformed object. mask is the canvas-sized view.
    std::shared_ptr<Image> maskSource{};
    Affine maskMatrix=identityAffine;
    const Image* effective_mask() const {return maskEnabled&&maskDensity?mask.get():nullptr;}
    unsigned mask_alpha(Pixel value) const {return 255-((255-(value>>24))*maskDensity+50)/100;}
    void reset_mask_properties() {maskSource.reset();maskDensity=100;maskEnabled=true;}
    void require_unlocked() const;
};

struct PixelExtraction {
    const Image& source;
    const Selection* selection{};
    const Layer* layer{};
    RECT bounds() const;
    void write(Pixel* destination) const;
    void write_rows(Pixel* destination,int first,int count) const;
};

struct Document {
    int width{}, height{};
    std::vector<Layer> layers; // Bottom to top.
    size_t active{};
    std::vector<NamedSelection> savedSelections;
    RECT bounds() const { return {0,0,width,height}; }
    Layer& current() { return layers[active]; }
    const Layer& current() const { return layers[active]; }
    void require_capacity(size_t additionalPixels) const;
};

enum class LayerAction { add, import, select, remove, duplicate, up, down, visible, opacity, mode, rename, merge, properties,
                         rasterize, lock, flipX, flipY, rotate180, flatten, stamp, moveTo, copySelection, showOnly, showAll,
                         cutSelection, align };
enum class LayerAlign { left, horizontalCenter, right, top, verticalCenter, bottom, center, count };
constexpr bool selection_layer_action(LayerAction action) {
    return action==LayerAction::copySelection||action==LayerAction::cutSelection;
}
struct LayerChange {
    LayerAction action{};
    std::wstring text;
    int value{};
    int opacity = 100;
    bool visible = true;
    Blend blend = Blend::normal;
};

Document make_document(int width, int height, Pixel background);
Document make_document(std::shared_ptr<Image> image);
struct ProjectLayerInfo {
    std::wstring name,object;
    int opacity{};
    bool visible{},locked{},mask{},maskEnabled{};
    Blend blend{};
    int maskDensity{};
};
struct ProjectInfo {
    int width{},height{};
    size_t active{};
    std::vector<ProjectLayerInfo> layers;
    std::vector<std::wstring> savedSelections;
};
void save_selection(Document& doc,std::wstring_view name,std::shared_ptr<const Selection> selection);
std::shared_ptr<const Selection> load_selection(const Document& doc,std::wstring_view name);
void remove_selection(Document& doc,std::wstring_view name);
ProjectInfo inspect_project(const std::filesystem::path& path);
Document open_document(const std::filesystem::path& path, UINT* frames = nullptr,std::stop_token stop={});
std::shared_ptr<Image> project_composite(const std::filesystem::path& path,std::stop_token stop={});
std::shared_ptr<Image> open_preview(const std::filesystem::path& path,SIZE bounds,std::stop_token stop={});
void save_document(const Document& doc, const std::filesystem::path& path, bool replace,
                   RecoveryRead* recovery=nullptr,std::stop_token stop={});
bool is_project(const std::filesystem::path& path);
std::vector<std::filesystem::path> recovery_candidates(const std::filesystem::path& folder);
Document open_recovery(const std::vector<std::filesystem::path>& candidates,std::filesystem::path& source,
                       std::stop_token stop={});
bool needs_project(const Document& doc);
std::wstring_view blend_name(Blend mode);
// Returns whether the change may affect the composite.
bool change_layer(Document& doc,const LayerChange& change,const Selection* selection=nullptr);
RECT visibility_bounds(const Document& doc);
LayerChange parse_layer(std::wstring_view text);
std::wstring describe_layer(const LayerChange& change);
bool can_attempt_merge(const Document& doc);
bool can_flatten(const Document& doc);
bool needs_layer_visibility_change(const Document& doc,bool activeOnly);
RECT layer_selection_bounds(const Document& doc);
RECT vector_selection_bounds(const Document& doc,size_t index);
std::vector<size_t> change_vector_group(Document& doc,std::wstring_view command);
bool raster_object(const Document& doc,size_t index);
size_t pick_object_layer(const Document& doc,POINT point,int radius,bool includeRaster=false,POINT* hit=nullptr);
std::shared_ptr<Image> direct_composite(const Document& doc);
// May alias a live layer in a multilayer document. Never patch the returned image.
std::shared_ptr<Image> display_source(const Document& doc);
std::shared_ptr<Image> composite(const Document& doc,std::stop_token stop={});
void compose_region(const Document& doc, Image& output, RECT region,POINT origin={});
void composite_layer_at(const Layer& layer,Image& output,POINT offset);
bool transform_document(Document& doc, Operation operation, const Image* compositeImage,
                        const struct Selection* selection,std::stop_token stop={});
Image& materialize(Document& doc);
RECT draw_segment(Document& doc, const Operation& op, POINT a, POINT b,
                  const struct Selection* selection, Patch* patch = nullptr,StrokeSource source={});
void erase_selection(Document& doc, const struct Selection* selection);
void move_pixels(Document& doc, const struct Selection* selection, POINT delta);
RECT move_selection_pixels(Document& doc,const Selection& selection,POINT delta,Patch& undo);
std::shared_ptr<const struct Selection> transform_pixels(Document& doc,const struct Selection& selection,
                                                       const Affine& matrix,bool borderOnly,bool quality=false);
void edit_mask(Document& doc,std::wstring_view action,const struct Selection* selection,std::stop_token stop={});
std::shared_ptr<Image> extract_pixels(const std::shared_ptr<Image>& source,const Selection* selection);
std::shared_ptr<Image> extract_layer_pixels(const Layer& layer,RECT canvas,const Selection* selection);
std::shared_ptr<Image> extract_composite_pixels(const Document& doc,const Selection* selection);
// Only for successive renders of immutable pixels in one layer properties session.
// Each worker owns disjoint rows. Never share between concurrent renders.
struct LayerPreviewRows {
    enum class Kind : unsigned char { unknown, variable, constantAlpha, flatSource, flatBackdrop, varyingOverSolid, flat };
    std::weak_ptr<Image> source,backdrop;
    RECT area{};
    std::vector<Kind> rows;
    std::array<std::shared_ptr<Image>,6> bands;
};
// A cancelled render returns no image. The caller may keep its unpublished storage.
std::shared_ptr<Image> composite_area(const Document& doc,RECT area,std::stop_token stop={},
                                      std::shared_ptr<Image>* spare=nullptr,LayerPreviewRows* preview=nullptr,int reduction=1);
RECT paste_pixels(Document& doc,const std::shared_ptr<Image>& source,bool newLayer,POINT offset);
void sample_transform(const Document& doc,const struct Selection* selection,const Affine& matrix,
                      float left,float top,float stepX,float stepY,int width,int height,Pixel* output,
                      const Pixel* vectorPreview=nullptr,uint64_t vectorGroup=0);
void sample_fill(const Document& doc,const Selection* selection,const Ink& ink,
                     float left,float top,float stepX,float stepY,int width,int height,Pixel* output);
POINT parse_offset(std::wstring_view text);
Pixel sample_file(const std::filesystem::path& path,POINT point,int radius,int layer);
// CLI layer number (one-based), or zero when no object was hit.
size_t pick_object_file(const std::filesystem::path& path,POINT point,int radius);
Pixel sample(const Image* image, POINT position, int radius);
}
