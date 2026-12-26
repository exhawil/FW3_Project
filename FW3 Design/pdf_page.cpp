#include "pdf_page.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace fw3::design {
using namespace Gdiplus;
namespace {
std::string num(double v) {
    char buf[64];
    auto [p, err] = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::fixed, 6);
    if (err != std::errc{}) throw std::overflow_error("PDF coordinate");
    while (p[-1] == '0') --p;
    if (p[-1] == '.') --p;
    return std::string(buf, p);
}
std::string rgb(Color c) {
    return num(c.GetR()/255.) + " " + num(c.GetG()/255.) + " " + num(c.GetB()/255.);
}
std::string box(Bounds b) {
    return "[" + num(b.left) + " " + num(b.top) + " " + num(b.right) + " " + num(b.bottom) + "]";
}
}

std::string PdfPage::Content::resources() const {
    return "<< /ExtGState << " + states + " >> /XObject << " + images + " >> /Pattern << " + patterns + " >> >>";
}

PdfPage::PdfPage(Bounds b) : page(b), scale(std::min(.75, 14400. / std::max(b.right-b.left, b.bottom-b.top))) {
    objects.resize(3); // Catalog, page tree and single page.
    content.commands = num(scale) + " 0 0 -" + num(scale) + " " + num(-b.left*scale) + " " + num(b.bottom*scale) + " cm\n";
}

int PdfPage::add(std::string data) {
    objects.push_back(std::move(data));
    return static_cast<int>(objects.size());
}

int PdfPage::stream(std::string header, std::string data) {
    auto prefix = "<< " + header + " /Length " + std::to_string(data.size()) + " >>\nstream\n";
    data.insert(0, prefix);
    data += "\nendstream";
    return add(std::move(data));
}

void PdfPage::push() { content.commands += "q\n"; }
void PdfPage::pop() { content.commands += "Q\n"; }

void PdfPage::geometry(const GraphicsPath& path) {
    const int count = path.GetPointCount();
    if (!count) return;
    std::vector<PointF> points(count);
    std::vector<BYTE> types(count);
    if (path.GetPathPoints(points.data(), count) != Ok || path.GetPathTypes(types.data(), count) != Ok) {
        failed = true;
        return;
    }
    auto& out = content.commands;
    const auto point = [&](int i) { out += num(points[i].X) + " " + num(points[i].Y) + " "; };
    for (int i = 0; i < count; ++i) {
        const auto type = types[i] & PathPointTypePathTypeMask;
        point(i);
        if (type == PathPointTypeStart) out += "m\n";
        else if (type == PathPointTypeLine) out += "l\n";
        else if (type == PathPointTypeBezier && i + 2 < count) {
            point(++i);
            point(++i);
            out += "c\n";
        } else { failed = true; return; }
        if (types[i] & PathPointTypeCloseSubpath) out += "h\n";
    }
}

void PdfPage::clip(const GraphicsPath& path) {
    geometry(path);
    content.commands += path.GetFillMode() == FillModeAlternate ? "W* n\n" : "W n\n";
}

void PdfPage::state(std::string settings) {
    const auto id = add("<< /Type /ExtGState " + settings + " >>");
    content.states += std::format("/G{} {} 0 R ", id, id);
    content.commands += std::format("/G{} gs\n", id);
}

void PdfPage::place(int object) {
    content.images += std::format("/X{} {} 0 R ", object, object);
    content.commands += std::format("/X{} Do\n", object);
}

void PdfPage::gradient(Color first, Gradient ramp, Bounds b, bool stroke) {
    Color last(ramp.endColor);
    if (ramp.direction == GradientDirection::rightToLeft || ramp.direction == GradientDirection::outsideIn)
        std::swap(first, last);
    const bool radial = ramp.direction == GradientDirection::centerOut || ramp.direction == GradientDirection::outsideIn;
    const double rx = std::max(.5, (b.right-b.left)/2), ry = std::max(.5, (b.bottom-b.top)/2);
    const auto matrix = [&](double factor, double x, double y) {
        return num(rx*factor)+" 0 0 "+num(ry*factor)+" "+num(x+factor*(b.right+b.left)/2)+" "+num(y+factor*(b.bottom+b.top)/2);
    };
    const auto shading = [&](bool mask) {
        return std::string("<< /ShadingType ") + (radial ? "3 /Coords [0 0 0 0 0 1]" : "2 /Coords [-1 0 1 0]") +
            " /ColorSpace " + (mask ? "/DeviceGray" : "/DeviceRGB") +
            " /Extend [true true] /Function << /FunctionType 2 /Domain [0 1] /C0 [" +
            (mask ? num(first.GetA()/255.) : rgb(first)) + "] /C1 [" +
            (mask ? num(last.GetA()/255.) : rgb(last)) + "] /N 1 >> >>";
    };
    const double factor = parents.empty() ? scale : 1;
    const auto id = add("<< /Type /Pattern /PatternType 2 /Matrix [" +
        num(rx*factor)+" 0 0 "+num(ry*factor*(parents.empty() ? -1 : 1))+" "+
        num(((b.left+b.right)/2 - (parents.empty() ? page.left : 0))*factor)+" "+
        num((parents.empty() ? page.bottom-(b.top+b.bottom)/2 : (b.top+b.bottom)/2)*factor)+
        "] /Shading "+shading(false)+" >>");
    content.patterns += std::format("/P{} {} 0 R ", id, id);
    content.commands += std::format("/Pattern {} /P{} {}\n", stroke ? "CS" : "cs", id, stroke ? "SCN" : "scn");
    if (first.GetA() != last.GetA()) {
        const auto mask = stream("/Type /XObject /Subtype /Form /BBox "+box(page)+
            " /Group << /S /Transparency /CS /DeviceGray >> /Resources << /Shading << /A "+shading(true)+" >> >>",
            matrix(1,0,0)+" cm /A sh\n");
        state(std::format("/SMask << /S /Luminosity /G {} 0 R >>", mask));
    }
}

void PdfPage::paint(const GraphicsPath& path, Color color, double width, std::optional<Gradient> ramp, Bounds b, bool round,
                    StrokeStyle style) {
    if (!path.GetPointCount()) return;
    const bool varying = ramp && (ramp->endColor >> 24) != color.GetA();
    if (!varying && !color.GetA()) return;
    push();
    auto& out = content.commands;
    if (!varying && color.GetA() != 255) {
        const auto a = num(color.GetA()/255.);
        state("/ca "+a+" /CA "+a);
    }
    if (width) out += num(width) + (round ? " w 1 j\n" : " w 0 j\n");
    if (width && style != StrokeStyle::solid) {
        out += "[";
        for (const int length : stroke_pattern(style)) out += num(length * std::max(1., width)) + " ";
        out += "] 0 d\n";
    }
    if (ramp) gradient(color, *ramp, b, width > 0);
    else out += rgb(color) + (width ? " RG\n" : " rg\n");
    geometry(path);
    out += width ? "S\n" : path.GetFillMode() == FillModeAlternate ? "f*\n" : "f\n";
    pop();
}

void PdfPage::pattern(const GraphicsPath& path, Bounds b, FillPattern fill, const GraphicsPath& tile, bool filled) {
    const Color ink(fill.color);
    if (!ink.GetA()) return;
    const double factor = parents.empty() ? scale : 1.;
    const double step = factor * fill.spacing / 16.;
    const auto matrix = num(step)+" 0 0 "+num(parents.empty() ? -step : step)+" "+
        num((b.left - (parents.empty() ? page.left : 0))*factor)+" "+
        num((parents.empty() ? page.bottom-b.top : b.top)*factor);
    auto& out = content.commands;
    const auto begin = out.size();
    out += rgb(ink) + (filled ? " rg\n" : " RG 1.25 w\n");
    geometry(tile);
    out += filled ? "f\n" : "S\n";
    const auto id = stream("/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 16 16] "
                           "/XStep 16 /YStep 16 /Resources << >> /Matrix [" + matrix + "]", out.substr(begin));
    out.resize(begin);
    const auto name = "/T" + std::to_string(id);
    content.patterns += name+" "+std::to_string(id)+" 0 R ";
    push();
    if (ink.GetA() < 255) state("/ca "+num(ink.GetA()/255.));
    out += "/Pattern cs "+name+" scn\n";
    geometry(path);
    out += path.GetFillMode() == FillModeAlternate ? "f*\n" : "f\n";
    pop();
}

void PdfPage::begin_group() {
    parents.push_back(std::move(content));
    content = {};
}

void PdfPage::end_group(int transparency) {
    const auto id = stream("/Type /XObject /Subtype /Form /BBox "+box(page)+
        " /Group << /S /Transparency /I true /CS /DeviceRGB >> /Resources "+content.resources(),
        std::move(content.commands));
    content = std::move(parents.back());
    parents.pop_back();
    push();
    state("/ca "+num(1-transparency/100.));
    place(id);
    pop();
}

void PdfPage::raster(Bounds b, const std::function<void(Graphics&, double)>& draw) {
    b = {std::max(b.left,page.left), std::max(b.top,page.top), std::min(b.right,page.right), std::min(b.bottom,page.bottom)};
    const double w = b.right-b.left, h = b.bottom-b.top;
    if (w <= 0 || h <= 0) return;
    const double zoom = std::min(3., 3072./std::max(w,h));
    const int nx = int(std::ceil(w*zoom)), ny = int(std::ceil(h*zoom));
    Bitmap image(nx,ny,PixelFormat32bppPARGB);
    {
        Graphics g(&image);
        g.Clear(Color(0u));
        g.SetPageUnit(UnitPixel);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(REAL(zoom),REAL(zoom));
        g.TranslateTransform(REAL(-b.left),REAL(-b.top));
        draw(g,zoom);
        if (g.GetLastStatus() != Ok) failed = true;
    }
    std::string colors(size_t(nx)*ny*3,0), alpha(size_t(nx)*ny,0);
    BitmapData data{};
    Gdiplus::Rect area(0,0,nx,ny);
    if (image.LockBits(&area, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) { failed = true; return; }
    for (int y=0; y<ny; ++y) {
        const auto row = static_cast<const BYTE*>(data.Scan0)+y*data.Stride;
        for (int x=0; x<nx; ++x) {
            const auto i = y*nx+x;
            alpha[i] = row[4*x+3];
            for (int k=0;k<3;++k) colors[3*i+k] = row[4*x+2-k];
        }
    }
    image.UnlockBits(&data);
    const auto desc = std::format("/Type /XObject /Subtype /Image /Width {} /Height {} /BitsPerComponent 8 /ColorSpace ",nx,ny);
    const auto mask = stream(desc+"/DeviceGray",std::move(alpha));
    const auto id = stream(desc+"/DeviceRGB /SMask "+std::to_string(mask)+" 0 R",std::move(colors));
    push();
    content.commands += num(nx/zoom)+" 0 0 -"+num(ny/zoom)+" "+num(b.left)+" "+num(b.top+ny/zoom)+" cm\n";
    place(id);
    pop();
}

HRESULT PdfPage::write(IStream* destination) {
    if (failed || !parents.empty()) return E_FAIL;
    objects[0] = "<< /Type /Catalog /Pages 2 0 R >>";
    objects[1] = "<< /Type /Pages /Kids [3 0 R] /Count 1 >>";
    const auto id = stream("", std::move(content.commands));
    objects[2] = "<< /Type /Page /Parent 2 0 R /MediaBox "+box({0,0,(page.right-page.left)*scale,(page.bottom-page.top)*scale})+
        " /Resources "+content.resources()+" /Contents "+std::to_string(id)+" 0 R >>";
    size_t offset = 0;
    const auto emit = [&](std::string_view bytes) {
        ULONG written{};
        if (bytes.size() > ULONG_MAX || FAILED(destination->Write(bytes.data(),ULONG(bytes.size()),&written)) ||
            written != bytes.size()) return false;
        offset += written;
        return true;
    };
    if (!emit("%PDF-1.7\n%\xE2\xE3\xCF\xD3\n")) return E_FAIL;
    std::string xref = std::format("xref\n0 {}\n0000000000 65535 f \n",objects.size()+1);
    for (size_t i=0; i<objects.size(); ++i) {
        xref += std::format("{:010} 00000 n \n",offset);
        if (!emit(std::format("{} 0 obj\n",i+1)) || !emit(objects[i]) || !emit("\nendobj\n")) return E_FAIL;
    }
    xref += std::format("trailer\n<< /Size {} /Root 1 0 R >>\nstartxref\n{}\n%%EOF\n",objects.size()+1,offset);
    return emit(xref) ? S_OK : E_FAIL;
}
} // namespace fw3::design
