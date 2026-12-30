#pragma once
#include "raster.hpp"
#include "affine.hpp"
#include <optional>
#include <span>

namespace edit {
enum class Shape { rectangle, ellipse, lasso, wand, all, invert, clear, grow, shrink, alpha, layerBounds, border,
                   roundCorners, fillHoles, luma };
constexpr bool selection_uses_distance(Shape shape) {
    return shape==Shape::grow||shape==Shape::shrink||shape==Shape::border||shape==Shape::roundCorners;
}
enum class Combine { replace, add, subtract, intersect, toggle };
inline constexpr int selectionRadiusLimit=256;
struct SelectionOp {
    Shape shape{};
    Combine combine{};
    RECT area{};
    std::vector<POINT> points;
    int tolerance = 20;
    bool global{}, merged = true;
    int radius{};
    int minimumAlpha=1;
    int minimumLuma{},maximumLuma=255;
};
struct Edge { POINT a, b; };
struct Selection {
    RECT bounds{};
    RECT storage{};
    std::vector<uint8_t> mask; // Binary 0/1 coverage. An empty mask with nonempty bounds is a solid rectangle.
    std::vector<Edge> edges;
    const uint8_t* mask_row(int x,int y) const {
        return mask.data()+size_t(y-storage.top)*(storage.right-storage.left)+(x-storage.left);
    }
    bool contains(int x,int y) const {
        if (x < bounds.left || x >= bounds.right || y < bounds.top || y >= bounds.bottom) return false;
        return mask.empty() || *mask_row(x,y) != 0;
    }
};
using SelectionPtr = std::shared_ptr<const Selection>;
std::optional<SelectionPtr> simple_selection(RECT canvas,const SelectionPtr& previous,const SelectionOp& operation);
SelectionPtr select_region(RECT canvas,const SelectionPtr& previous,const SelectionOp& operation,const Image* sample,
                           std::stop_token stop={});
SelectionPtr select_raster_object(const struct Document& doc,std::optional<POINT> seed);
SelectionPtr select_document(const struct Document& document,const SelectionPtr& previous,const SelectionOp& operation,
                             const Image* merged=nullptr,std::stop_token stop={});
Selection match_region(RECT canvas,POINT seed,int tolerance,bool global,const Image* sample,const Selection* clip,
                       std::stop_token stop={});
SelectionPtr shift_selection(RECT canvas, const Selection* previous, POINT delta);
SelectionPtr restore_selection(RECT bounds,std::vector<uint8_t> mask);
std::optional<POINT> integer_translation(const Affine& matrix);
struct SelectionMapping {
    SelectionMapping(RECT canvas,RECT source,const Affine& matrix);
    POINT source_at(int x,int y) const;
    void source_position(int x,int y,double& sx,double& sy) const;
    RECT bounds{};
private:
    std::array<double,6> inverse_{};
};
SelectionPtr map_selection(const Selection& previous,const SelectionMapping& mapping,std::stop_token stop={});
SelectionOp parse_selection(std::wstring_view text);
std::wstring describe_selection(const SelectionOp& operation);
// Area is clipped to both the image and the selection bounds.
void clear_pixels(Image& image,const Selection& selection,RECT area,Patch* patch=nullptr);
}
