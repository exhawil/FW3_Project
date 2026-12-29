#include "vector_text.hpp"
#include <algorithm>
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

namespace fw3::design {
// Retain the holes of each glyph in one even-odd compound. For dense strings
// retry from the original curves, never from already flattened coordinates.
std::optional<Shape> glyph_shape(const Gdiplus::GraphicsPath& glyphs, std::optional<Bounds> fit) {
    using namespace Gdiplus;
    for (float tolerance : {.12f, .35f, .7f, 1.4f}) {
        std::unique_ptr<GraphicsPath> path(glyphs.Clone());
        if (!path || path->Flatten(nullptr, tolerance) != Ok) return {};
        const int count = path->GetPointCount();
        if (count < 3) return {};
        if (count > static_cast<int>(maxContourPoints)) continue;
        double x = 0, y = 0, factor = 1;
        if (fit) {
            RectF b;
            if (path->GetBounds(&b) != Ok || b.Width <= 0 || b.Height <= 0) return {};
            factor = std::min((fit->right-fit->left)/b.Width, (fit->bottom-fit->top)/b.Height);
            x = (fit->left+fit->right)/2 - (b.X+b.Width/2)*factor;
            y = (fit->top+fit->bottom)/2 - (b.Y+b.Height/2)*factor;
        }
        PathData data;
        if (path->GetPathData(&data) != Ok || data.Count != count) return {};
        Contours contours;
        for (int i = 0; i < count; ++i) {
            if ((data.Types[i] & PathPointTypePathTypeMask) == PathPointTypeStart)
                contours.emplace_back();
            if (contours.empty()) return {};
            const auto p = data.Points[i];
            contours.back().push_back({x+factor*p.X, y+factor*p.Y});
        }
        return make_compound(std::move(contours));
    }
    return {};
}

std::optional<Shape> vector_text(std::wstring_view input, Bounds area, bool bold, std::uint32_t ink) {
    if (!valid_annotation(input, maxTextLength) || input.find_first_not_of(L" \t\r\n") == input.npos ||
        !(area.left < area.right && area.top < area.bottom)) return {};
    const auto text = with_line_breaks(input, L"\n");
    const bool asian = std::ranges::any_of(text, [](wchar_t c) { return c >= 0x1100; });
    Gdiplus::FontFamily family(asian ? L"Malgun Gothic" : L"Segoe UI");
    Gdiplus::GraphicsPath path;
    const auto style = bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
    if (path.AddString(text.data(), static_cast<INT>(text.size()), &family, style, 128.f,
                       Gdiplus::PointF(0,0), Gdiplus::StringFormat::GenericTypographic()) != Gdiplus::Ok) return {};
    auto shape = glyph_shape(path, area);
    if (!shape || !valid(*shape)) return {};
    shape->fillColor = ink;
    shape->strokeWidth = 0;
    shape->label = text.substr(0, std::min(maxLabelLength, text.find(L'\n')));
    if (!shape->label.empty() && IS_HIGH_SURROGATE(shape->label.back())) shape->label.pop_back();
    return shape;
}
} // namespace fw3::design
