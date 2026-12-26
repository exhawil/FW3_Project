#pragma once
#include "design.hpp"
#include <functional>
#include <objidl.h>
#include <gdiplus.h>

namespace fw3::design {

class PdfPage {
    struct Content {
        std::string commands, states, images, patterns;
        std::string resources() const;
    };
    Bounds page;
    double scale;
    std::vector<std::string> objects;
    Content content;
    std::vector<Content> parents;
    bool failed{};
    int add(std::string data);
    int stream(std::string header, std::string data);
    void geometry(const Gdiplus::GraphicsPath& path);
    void state(std::string settings);
    void place(int object);
    void gradient(Gdiplus::Color first, Gradient ramp, Bounds b, bool stroke);
public:
    explicit PdfPage(Bounds bounds);
    void invalidate() { failed = true; }
    void push();
    void pop();
    void clip(const Gdiplus::GraphicsPath& path);
    void pattern(const Gdiplus::GraphicsPath& path, Bounds b, FillPattern fill,
                 const Gdiplus::GraphicsPath& tile, bool filled);
    void paint(const Gdiplus::GraphicsPath& path, Gdiplus::Color color, double width = 0,
               std::optional<Gradient> ramp = {}, Bounds bounds = {}, bool round = true,
               StrokeStyle style = StrokeStyle::solid);
    void begin_group();
    void end_group(int transparency);
    void raster(Bounds b, const std::function<void(Gdiplus::Graphics&, double)>& draw);
    HRESULT write(IStream* destination);
};
}
