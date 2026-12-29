#pragma once

#include "design.hpp"
#include "Fw3Ui.hpp"
#include <functional>

namespace Gdiplus { class Bitmap; class Graphics; class GraphicsPath; }

namespace fw3::design {
void paint_pattern(Gdiplus::Graphics& g, const Gdiplus::GraphicsPath& path, Bounds frame,
                   const FillPattern& pattern, double scale);
struct ConnectorDrawing;
class NeonCache;
enum class ConnectorHit { none, nearby, stroke };
ConnectorHit hit_connector(const Shape& shape, const ConnectorDrawing& drawing, Point point, double zoom,
                           bool allowNearby);

struct GuideVisibility {
    bool horizontal = true, vertical = true;
    unsigned transparency = 50;
};
inline constexpr std::uint32_t defaultMultiSelectionArgb = 0xffa3ff00;

class CanvasResources {
public:
    CanvasResources();
    ~CanvasResources();
    struct Paths;
    const Paths& get(ui::ToolIcon icon);
    Gdiplus::Bitmap* image(const std::shared_ptr<const ShapeImage>& asset);
    std::uint32_t neon_color(const Shape& shape, std::uint32_t defaultFill);
    NeonCache& neon_cache();
    void use_document_snapshot(const std::shared_ptr<const Document>& snapshot);
    std::shared_ptr<const std::vector<ConnectorDrawing>> connector_drawings(const Document& doc);
private:
    struct Cache;
    struct RoutingCache;
    std::unique_ptr<Cache> cache_;
    std::unique_ptr<RoutingCache> routing_;
    std::unique_ptr<NeonCache> neon_;
    std::weak_ptr<const Document> snapshot_;
    std::optional<std::shared_ptr<const std::vector<ConnectorDrawing>>> snapshotDrawings_;
};

void paint_canvas(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                  CanvasResources& resources, int selected, int hovered, Point offset, double zoom, std::optional<Point> snapped,
                  std::span<const int> additional = {}, GuideVisibility visibility = {},
                  std::uint32_t multiSelectionArgb = defaultMultiSelectionArgb, bool editing = true,
                  bool annotations = true, std::span<const int> only = {});
void paint_canvas_annotations(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                              CanvasResources& resources, int selected, int hovered, Point offset, double zoom,
                              std::optional<Point> snapped, std::span<const int> additional,
                              GuideVisibility visibility, std::uint32_t multiSelectionArgb);
void paint_canvas_background(HDC dc, RECT clip, const ui::Context& ui, const Document& doc,
                             Point offset, double zoom, bool editing);
int hit_lock_indicator(POINT point, const ui::Context& ui, const Document& doc,
                       CanvasResources& resources, Point offset, double zoom);
void paint_lock_indicators(HDC dc, RECT clip, const ui::Context& ui, const Document& doc,
                           CanvasResources& resources, Point offset, double zoom);
class PdfPage;
void paint_pdf_page(PdfPage& pdf, const ui::Context& ui, const Document& doc, CanvasResources& resources, Bounds frame);
bool paint_print_page(HDC dc, const ui::Context& ui, const Document& doc, CanvasResources& resources,
                      Bounds frame, bool fitObjects);
bool paint_transparent_preview(Gdiplus::Bitmap& bitmap, RECT area, const ui::Context& ui, const Document& doc,
                               CanvasResources& resources, Point offset, double zoom,
                               std::span<const int> only = {}, bool editing = false);
bool hit_shape(const Shape& shape, Point point, double zoom, bool insideOnly = false);
struct BatchUndo;
std::wstring outline_selection(Document& doc, std::vector<int>& indices, const ui::Context& ui,
                               CanvasResources& resources, BatchUndo& before);
COLORREF default_icon_color(const Document& doc, std::size_t index, const ui::Context& ui);

} // namespace fw3::design
