#include "../view_geometry.hpp"
#include <cstdio>

using namespace imageview;

int main() {
    Image image;
    image.width = image.sourceWidth = 827;
    image.height = image.sourceHeight = 467;
    ViewGeometry view;
    view.mode = FitMode::actual;
    view.filter = Filter::nearest;
    for (LONG width : {788, 789, 984, 985}) {
        for (LONG height : {393, 394, 545, 546}) {
            const SIZE area{width, height};
            for (double offset : {-35.5, -0.5, 0.0, 0.25, 35.5}) {
                view.panX = offset;
                view.panY = -offset;
                view.limit(area, image);
                const auto r = view.region(area, image, {});
                for (double edge : {r.left, r.top, r.right, r.bottom,
                                    r.sourceLeft, r.sourceTop, r.sourceRight, r.sourceBottom})
                    if (edge != std::round(edge)) return 1;
                if (r.right - r.left != r.sourceRight - r.sourceLeft ||
                    r.bottom - r.top != r.sourceBottom - r.sourceTop ||
                    r.right - r.left != std::min(width, LONG(image.width)) ||
                    r.bottom - r.top != std::min(height, LONG(image.height))) return 2;
            }
        }
    }
    std::puts("Nearest 1:1 pixel alignment passed for 80 centered and clipped views.");
}
