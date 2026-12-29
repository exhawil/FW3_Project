#include "design.hpp"
#include "library.hpp"
#include <fstream>
#include "connectors.hpp"
#include "console_edit.hpp"
#include "history.hpp"
#include "tools.hpp"
#include "shape_image.hpp"
#include "icons.hpp"
#include "preview.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fcntl.h>
#include <iomanip>
#include <io.h>
#include <iostream>
#include <iterator>
#include <limits>
#include <span>
#include <winrt/base.h>
#include <objidl.h>
#include <gdiplus.h>
#include <winspool.h>

namespace {
namespace design = fw3::design;
using Args = std::span<wchar_t*>;

constexpr auto help =
    "FW3 Design - edit a design through JSON\n"
    "  fw3design-cli new\n"
    "  fw3design-cli library-list\n"
    "  fw3design-cli library-add NAME FILE\n"
    "  fw3design-cli library-generate NAME [PROMPT] [--image FILE] [--outline] [--mono] [--simple|--detailed] [--lettering] (default detailed, OpenAI API, billed)\n"
    "  fw3design-cli library-import NAME VECTOR_JSON [--outline] [--mono] [--lettering]\n"
    "  fw3design-cli library-insert FILE NAME CENTER_X CENTER_Y\n"
    "  fw3design-cli library-delete NAME\n"
    "  fw3design-cli read FILE\n"
    "  fw3design-cli layers FILE [QUERY]\n"
    "  fw3design-cli nodes FILE SHAPE (absolute DIP, contours and nodes numbered from 1)\n"
    "  fw3design-cli add FILE line|triangle|quadrilateral|ellipse X Y SIZE\n"
    "  fw3design-cli vector-text FILE TEXT CENTER_X CENTER_Y WIDTH HEIGHT [--bold] (Unicode, max 240 UTF-16 units)\n"
    "  fw3design-cli outline-text FILE SHAPE [SHAPE ...] (console tv)\n"
    "  fw3design-cli connector FILE X1 Y1 X2 Y2\n"
    "  fw3design-cli attach FILE CONNECTOR start|end SHAPE MAGNET\n"
    "  fw3design-cli detach FILE CONNECTOR start|end\n"
    "  fw3design-cli bend FILE CONNECTOR auto|0..32\n"
    "  fw3design-cli bend-point FILE CONNECTOR BEND X Y\n"
    "  fw3design-cli delete-bend FILE CONNECTOR BEND\n"
    "  fw3design-cli arrowheads FILE CONNECTOR START END\n"
    "  fw3design-cli route FILE CONNECTOR\n"
    "  fw3design-cli object FILE button|field|card|badge|heading|divider X Y\n"
    "  fw3design-cli image FILE SHAPE IMAGE_FILE\n"
    "  fw3design-cli clear-image FILE SHAPE\n"
    "  fw3design-cli neon FILE SHAPE RADIUS INTENSITY auto|'#RRGGBB[AA]'\n"
    "  fw3design-cli clear-neon FILE SHAPE\n"
    "  fw3design-cli components\n"
    "  fw3design-cli component FILE KEY X Y\n"
    "  fw3design-cli group FILE SHAPE SHAPE [SHAPE ...]\n"
    "  fw3design-cli ungroup FILE SHAPE\n"
    "  fw3design-cli icons\n"
    "  fw3design-cli icon FILE KEY X Y [SIZE]\n"
    "  fw3design-cli set-icon FILE SHAPE KEY\n"
    "  fw3design-cli handle FILE SHAPE ANCHOR X Y\n"
    "  fw3design-cli round FILE SHAPE AMOUNT\n"
    "  fw3design-cli move FILE SHAPE DX DY\n"
    "  fw3design-cli duplicate FILE SHAPE DX DY [SHAPE ...]\n"
    "  fw3design-cli merge FILE SHAPE SHAPE [SHAPE ...]\n"
    "    Subtract enclosed shapes from their enclosing shape, or unite shapes sharing vertices.\n"
    "  fw3design-cli align FILE left|center|right|top|middle|bottom SHAPE SHAPE [SHAPE ...]\n"
    "  fw3design-cli align-board FILE left|center|right|top|middle|bottom SHAPE [SHAPE ...]\n"
    "  fw3design-cli distribute FILE horizontal|vertical SHAPE SHAPE SHAPE [SHAPE ...]\n"
    "  fw3design-cli stack FILE front|forward|backward|back SHAPE [SHAPE ...]\n"
    "  fw3design-cli resize FILE SHAPE width|height DELTA\n"
    "  fw3design-cli scale FILE width|height FACTOR SHAPE [SHAPE ...]\n"
    "  fw3design-cli rotate FILE right|half|left|DEGREES SHAPE [SHAPE ...]\n"
    "  fw3design-cli flip FILE horizontal|vertical SHAPE [SHAPE ...]\n"
    "  fw3design-cli stroke-width FILE WIDTH|default SHAPE [SHAPE ...]\n"
    "  fw3design-cli console FILE \"COMMAND\" SHAPE [SHAPE ...]\n"
    "    master | instance [DX DY [SCALE [DEGREES]]] | detach | reset (local colors)\n"
    "    pin center|left|right|top|bottom|before|after|above|below [DX DY [W%|- [H%|-]]] | unpin\n"
    "    prop X Y W H ANGLE STROKE TRANSPARENCY (use - to keep, group angle relative)\n"
    "    array COLS ROWS XGAP YGAP | ring COUNT RADIUS [turn] | path COUNT [turn] (path last)\n"
    "    node CONTOUR INDEX move X Y | add [T] | del | straight | curve X1 Y1 X2 Y2 (outgoing segment)\n"
    "    bool union|sub|intersect|xor (first selected shape supplies style and minuend)\n"
    "    meta ID ROLE PARENT_ID_OR_NUMBER ACTION... (use - to clear fields)\n"
    "    a [WIDTH]FROMTO (e.g. a du or a 2rl, u/d/l/r, first shape to all others, default 1 = 0.25pt)\n"
    "    aa h|w (equal vertical|horizontal gaps, 3+) or aa l|r|u|d (align left|right|top|bottom, 2+)\n"
    "    aa hc|wc (match center Y|X of the first selected object, which stays fixed, 2+)\n"
    "    br [COUNT] (two nested circles, omit COUNT to list feasible ball counts and diameters in DIP)\n"
    "    bt [n] [COUNT [THICKNESS_DIP [GAP_PERCENT]]] (n: notched band, omit COUNT for tread choices)\n"
    "    f COLOR [TRANSPARENCY]\n"
    "    fg [l|r|c|o] COLOR COLOR [TRANSPARENCY]\n"
    "    i [WIDTH] [COLOR [TRANSPARENCY]]\n"
    "    ig [WIDTH] [l|r|c|o] COLOR COLOR [TRANSPARENCY]\n"
    "    n COLOR [TRANSPARENCY]\n"
    "    COLOR n means no color: f n clears fill color, i n clears stroke color, n n removes neon.\n"
    "    dash solid|dot|short|dash|long|dash-dot|dash-dot-dot\n"
    "    p TYPE [2..128 [#RRGGBB[AA]]] (slash/backslash/dots/horizontal/vertical/grid/mesh/checker/brick/zigzag/cross/rings/off)\n"
    "    r RADIUS (corner rounding in DIP, 0-10000, e.g. r 20)\n"
    "    rr DEGREES|h|w (clockwise degrees, h flips top/bottom, w flips left/right)\n"
    "    s WIDTH HEIGHT (DIP or percent of each shape's current dimension, e.g. s 50% 100%)\n"
    "    t [SIZE] [l|w|r] [u|h|d] (text DIP, horizontal and vertical alignment, e.g. t 20 l)\n"
    "    tr [f|i|n] TRANSPARENCY (fill, stroke, neon or whole object if omitted, 0-100 percent)\n"
    "    Repeat r,g,b letters for channel ratios or use R G B TRANSPARENCY (integers 0-100).\n"
    "    Transparency: 0 opaque, 100 transparent. Examples: f 100 50 0 20, i 2 0 0 0 0.\n"
    "  fw3design-cli bounds FILE SHAPE X Y WIDTH HEIGHT\n"
    "  fw3design-cli color FILE SHAPE fill|stroke '#RRGGBB[AA]'|default\n"
    "  fw3design-cli label FILE SHAPE TEXT\n"
    "  fw3design-cli lock FILE SHAPE on|off\n"
    "  fw3design-cli text FILE SHAPE TEXT\n"
    "  fw3design-cli text-placement FILE SHAPE top-left|top|top-right|left|center|right|bottom-left|bottom|bottom-right\n"
    "  fw3design-cli wrap-text FILE SHAPE on|off\n"
    "  fw3design-cli intent FILE TEXT\n"
    "  fw3design-cli coordinates FILE absolute|normalized\n"
    "  fw3design-cli snap FILE SHAPE ANCHOR X Y\n"
    "  fw3design-cli snap-move FILE SHAPE DX DY [TOLERANCE]\n"
    "  fw3design-cli style FILE FILL STROKE RADIUS SHAPE [SHAPE ...]\n"
    "  fw3design-cli guides FILE SHAPE HORIZONTAL_GAP VERTICAL_GAP\n"
    "  fw3design-cli clear-guides FILE\n"
    "  fw3design-cli artboard FILE X Y WIDTH HEIGHT\n"
    "  fw3design-cli artboard-color FILE '#RRGGBB[AA]'|default\n"
    "  fw3design-cli clear-artboard FILE\n"
    "  fw3design-cli delete FILE SHAPE\n"
    "  fw3design-cli write SOURCE DESTINATION\n"
    "  fw3design-cli handoff FILE\n"
    "  fw3design-cli pdf FILE DESTINATION [light|dark] [--fit-objects]\n"
    "  fw3design-cli preview FILE DESTINATION [light|dark] [--transparent] [--scale 1..4] [--fit-objects]\n"
    "  fw3design-cli print FILE PRINTER [--artboard] [--output NEW_FILE] (one page, fits objects by default)\n"
    "Design edit commands emit JSON on stdout. write also saves DESTINATION. Use - for stdin.\n"
    "handoff emits a UTF-8 prompt with layout JSON. preview saves PNG and emits no stdout.\n"
    "icons lists keys and Korean names as UTF-8 tab-separated rows. Icon SIZE defaults to 32 DIP.\n"
    "components lists FW3 component keys and names as UTF-8 tab-separated rows.\n"
    "layers lists matching objects front to back. `#N` matches a 1-based shape index.\n"
    "Shape and anchor indices start at 1. Geometry command inputs are in absolute DIP.\n"
    "An empty TEXT clears the label or intent.\n"
    "Ellipse anchors: left, top, right, bottom.\n"
    "Icon anchors: left, top, right, bottom, top-left, top-right, bottom-right, bottom-left.\n"
    "For style, - keeps a value and default resets a color.\n"
    "duplicate and delete apply to the whole group when SHAPE is grouped.\n"
    "scale and rotate use the selection center. stroke-width accepts 0-64 (1 = 0.25pt, 0 hides the stroke) or pt/dip.\n"
    "Magnets: left, top, right, bottom, top-left, top-right, bottom-right, bottom-left, center.\n"
    "Arrowheads: none, triangle, open, stealth, diamond, oval.\n"
    "Horizontal gap is measured down the Y axis; vertical gap along the X axis.\n";

template <class Number>
bool number(std::wstring_view input, Number& value) {
    const auto ascii = winrt::to_string(input);
    const auto parsed = std::from_chars(ascii.data(), ascii.data() + ascii.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == ascii.data() + ascii.size() && std::isfinite(value);
}

int fail(const char* message) {
    std::cerr << "fw3design-cli: " << message << '\n';
    return 1;
}

int output_status(const char* error) {
    return std::cout.flush() ? 0 : fail(error);
}

int library_command(std::wstring_view command, Args args) {
    if (command == L"library-list" && args.empty()) {
        for (const auto& name : design::library_names()) std::cout << winrt::to_string(name) << '\n';
        return output_status("cannot write library names.");
    }
    if (command == L"library-delete" && args.size()==1)
        return design::library_remove(args[0]) ? 0 : fail("cannot delete library item.");
    const bool generate = command == L"library-generate";
    if (args.size()<2 || (command==L"library-add" && args.size()!=2)) return fail("invalid library arguments. See --help.");
    design::VectorOptions options;
    const bool imageOnly = generate && std::wstring_view(args[1]).starts_with(L"--");
    for (size_t i=imageOnly ? 1 : 2; i<args.size(); ++i) {
        const std::wstring_view flag = args[i];
        if (flag==L"--outline") options.outline=true;
        else if (flag==L"--mono") options.monochrome=true;
        else if (flag==L"--lettering") options.lettering=true;
        else if (generate && (flag==L"--simple" || flag==L"--detailed")) options.detailed=flag==L"--detailed";
        else if (generate && flag==L"--image" && !options.reference && i+1<args.size()) {
            options.reference=design::load_shape_image(std::filesystem::path(args[++i]));
            if (!options.reference) return fail("cannot open reference image (PNG/JPEG/BMP/GIF/TIFF up to 24 MiB).");
        } else return fail("invalid library option. See --help.");
    }
    const std::wstring_view name = args[0];
    auto error = design::library_check(name);
    if (!error.empty()) return fail(winrt::to_string(error).c_str());
    design::Document item;
    if (command == L"library-add") {
        design::Document source;
        if (!design::load(args[1], source)) return fail("cannot load library source.");
        item.shapes = std::move(source.shapes);
    } else if (command == L"library-generate") {
        error = design::generate_vector(imageOnly ? L"" : args[1], item, options);
    } else if (command == L"library-import") {
        std::ifstream file(std::filesystem::path(args[1]),std::ios::binary);
        std::string data(1024*1024+1, '\0');
        file.read(data.data(), static_cast<std::streamsize>(data.size()));
        if (!file.eof() || !file.gcount()) return fail("cannot read vector JSON up to 1 MiB.");
        data.resize(static_cast<size_t>(file.gcount()));
        error = design::vector_from_json(data, item, options);
    } else return fail("unknown library command.");
    if (error.empty()) error = design::library_add(name,item);
    if (!error.empty()) return fail(winrt::to_string(error).c_str());
    std::cout << design::json(item);
    return output_status("cannot write library item.");
}

int preview(const design::Document& doc, const wchar_t* destination, Args arguments, bool pdf) {
    if (doc.shapes.empty() && !doc.artboard) return fail("there are no shapes or artboard to preview.");
    design::PreviewOptions options;
    bool themeSpecified = false, scaleSpecified = false;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::wstring_view arg(arguments[i]);
        if ((arg == L"light" || arg == L"dark") && !themeSpecified) {
            options.theme = arg == L"dark" ? fw3::ui::Theme::dark : fw3::ui::Theme::light;
            themeSpecified = true;
        } else if (!pdf && arg == L"--transparent" && !options.transparent) options.transparent = true;
        else if (arg == L"--fit-objects" && !options.fitObjects) options.fitObjects = true;
        else if (!pdf && arg == L"--scale" && !scaleSpecified) {
            if (++i == arguments.size() || !number(arguments[i], options.scale) || options.scale < 1 || options.scale > 4)
                return fail("preview scale must be from 1 to 4.");
            scaleSpecified = true;
        } else return fail("invalid preview option. See --help.");
    }
    fw3::ui::SaveSelection selection;
    std::error_code error;
    selection.path = std::filesystem::absolute(destination, error);
    if (error || selection.path.empty()) return fail("invalid preview destination.");
    selection.replace = true;
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &startup, nullptr) != Gdiplus::Ok)
        return fail("cannot initialize the preview renderer.");
    HRESULT status{};
    {
        design::CanvasResources resources;
        status = pdf ? design::save_pdf(selection, doc, resources, options) :
                       design::save_preview(selection, doc, resources, options);
    }
    Gdiplus::GdiplusShutdown(token);
    if (status == HRESULT_FROM_WIN32(ERROR_NO_DATA)) return fail("no visible objects to export.");
    return FAILED(status) ? fail(pdf ? "cannot save the PDF." : "cannot save the PNG preview.") : 0;
}

int print_file(const design::Document& doc, const wchar_t* printer, Args arguments) {
    bool fit = true;
    std::filesystem::path output;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::wstring_view arg(arguments[i]);
        if (arg == L"--artboard" && fit) fit = false;
        else if (arg == L"--output" && output.empty() && i + 1 < arguments.size()) {
            std::error_code error;
            output = std::filesystem::absolute(arguments[++i], error);
            if (error || std::filesystem::exists(output, error) || error) return fail("specify a new output file.");
        } else return fail("invalid print option. See --help.");
    }
    if (!*printer || (!fit && !doc.artboard)) return fail("missing printer or artboard.");
    HANDLE handle{};
    std::wstring name(printer);
    if (!OpenPrinterW(name.data(), &handle, nullptr)) return fail("cannot open printer.");
    DWORD bytes{};
    GetPrinterW(handle, 2, nullptr, 0, &bytes);
    std::vector<BYTE> buffer(bytes);
    const auto loaded = bytes && GetPrinterW(handle, 2, buffer.data(), bytes, &bytes);
    ClosePrinter(handle);
    if (!loaded) return fail("cannot read printer properties.");
    const auto& properties = *reinterpret_cast<const PRINTER_INFO_2W*>(buffer.data());
    const auto* port = properties.pPortName;
    if (output.empty() && ((port && (!_wcsicmp(port, L"PORTPROMPT:") || !_wcsicmp(port, L"FILE:"))) ||
        wcsstr(printer, L"PDF") || wcsstr(printer, L"XPS")))
        return fail("specify --output NEW_FILE for a file printer.");
    auto* mode = properties.pDevMode;
    if (mode && (mode->dmFields & DM_ORIENTATION)) mode->dmOrientation = design::page_orientation(doc, fit);
    HDC dc = CreateDCW(L"WINSPOOL", printer, nullptr, mode);
    if (!dc) return fail("cannot open printer.");
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR token{};
    HRESULT status = E_FAIL;
    if (Gdiplus::GdiplusStartup(&token, &startup, nullptr) == Gdiplus::Ok) {
        {
            design::CanvasResources resources;
            status = design::print_page(dc, L"FW3 Design", doc, resources, fit, output.empty() ? nullptr : output.c_str());
        }
        Gdiplus::GdiplusShutdown(token);
    }
    DeleteDC(dc);
    if (status == HRESULT_FROM_WIN32(ERROR_NO_DATA)) return fail("no visible objects to print.");
    return FAILED(status) ? fail("cannot print document.") : 0;
}

bool edit(std::wstring_view command, Args args, design::Document& doc) {
    if (command == L"vector-text" && (args.size() == 5 ||
        (args.size() == 6 && std::wstring_view(args[5]) == L"--bold")) && doc.shapes.size() < design::maxShapes) {
        double x, y, w, h;
        if (!number(args[1], x) || !number(args[2], y) || !number(args[3], w) || !number(args[4], h) ||
            !(w > 0 && h > 0)) return false;
        Gdiplus::GdiplusStartupInput startup;
        ULONG_PTR token{};
        if (Gdiplus::GdiplusStartup(&token, &startup, nullptr) != Gdiplus::Ok) return false;
        auto shape = design::vector_text(args[0], {x-w/2, y-h/2, x+w/2, y+h/2}, args.size()==6);
        Gdiplus::GdiplusShutdown(token);
        if (!shape) return false;
        doc.shapes.push_back(std::move(*shape));
        return true;
    }
    if (command == L"connector" && args.size() == 4 && doc.shapes.size() < design::maxShapes) {
        design::Point a, b;
        if (!number(args[0], a.x) || !number(args[1], a.y) || !number(args[2], b.x) || !number(args[3], b.y))
            return false;
        auto arrow = design::make_connector(a, b);
        if (!design::valid(arrow)) return false;
        doc.shapes.push_back(std::move(arrow));
        return true;
    }
    if (command == L"group" || command == L"scale" || command == L"rotate" ||
        command == L"flip" || command == L"stroke-width") {
        const size_t prefix = command == L"group" ? 0 : command == L"scale" ? 2 : 1;
        if (args.size() <= prefix || (command == L"group" && args.size() < 2)) return false;
        std::vector<int> indices;
        indices.reserve(args.size() - prefix);
        for (const auto input : args.subspan(prefix)) {
            int index{};
            if (!number(input, index) || index < 1 || static_cast<std::size_t>(index) > doc.shapes.size())
                return false;
            indices.push_back(index - 1);
        }
        std::ranges::sort(indices);
        if (std::adjacent_find(indices.begin(), indices.end()) != indices.end()) return false;
        if (command == L"group") {
            const auto members = design::group_members(doc, indices);
            if (members.empty()) return true;
            const auto group = std::make_shared<const design::Component>(design::Component::custom);
            for (const int i : members) doc.shapes[i].component = group;
            return true;
        }
        const std::wstring_view mode = args[0];
        if (command == L"stroke-width") {
            design::StylePatch patch;
            if (mode == L"default") {
                patch.strokeWidth.emplace(std::nullopt);
            } else {
                const auto width = design::parse_stroke_width(mode);
                if (!width) return false;
                patch.strokeWidth.emplace(*width);
            }
            for (const int i : indices) design::apply_style(doc.shapes[i], patch);
            return true;
        }
        const bool uniform = command == L"scale" && design::has_group(doc, indices);
        if (uniform) indices = design::expand_groups(doc, indices);
        const auto b = design::selection_bounds(doc, indices);
        const design::Point center{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        if (command == L"scale") {
            double factor{};
            if ((mode != L"width" && mode != L"height") || !number(args[1], factor) || factor <= 0) return false;
            const bool vertical = mode == L"height";
            for (const int i : indices)
                if (!(uniform ? design::scale_uniform(doc.shapes[i], center, factor)
                              : design::scale_about(doc.shapes[i], vertical, vertical ? center.y : center.x, factor))) return false;
            return true;
        }
        if (command == L"flip") {
            if (mode != L"horizontal" && mode != L"vertical") return false;
            for (const int i : indices)
                if (!design::flip_about(doc.shapes[i], center, mode == L"horizontal")) return false;
            return true;
        }
        constexpr std::wstring_view directions[]{L"right", L"half", L"left"};
        const auto found = std::ranges::find(directions, mode);
        int degrees{};
        if (found != std::end(directions)) degrees = (static_cast<int>(found - std::begin(directions)) + 1) * 90;
        else if (!number(mode, degrees)) return false;
        for (const int i : indices)
            if (!design::rotate_about(doc.shapes[i], center, degrees)) return false;
        return true;
    }
    if (command == L"style" && args.size() >= 4) {
        design::StylePatch patch;
        const auto color = [](std::wstring_view input, auto& target) {
            if (input == L"-") return true;
            if (input == L"default") { target.emplace(std::nullopt); return true; }
            const auto parsed = design::parse_color(winrt::to_string(input));
            if (!parsed) return false;
            target.emplace(parsed);
            return true;
        };
        if (!color(args[0], patch.fill) || !color(args[1], patch.stroke)) return false;
        if (std::wstring_view(args[2]) != L"-") {
            int radius{};
            if (!number(args[2], radius) || radius < 0 || radius > design::maxGap) return false;
            patch.radius = radius;
        }
        std::vector<int> indices;
        for (const auto input : args.subspan(3)) {
            int index{};
            if (!number(input, index) || index <= 0 || static_cast<std::size_t>(index) > doc.shapes.size()) return false;
            indices.push_back(index - 1);
        }
        for (const int index : indices) design::apply_style(doc.shapes[index], patch);
        return true;
    }
    if (command == L"component" && args.size() == 3) {
        const auto type = design::parse_component(args[0]);
        design::Point origin;
        if (!type || !number(args[1], origin.x) || !number(args[2], origin.y)) return false;
        auto shapes = design::make_component(*type, origin);
        if (shapes.empty() || shapes.size() > design::maxShapes - doc.shapes.size()) return false;
        for (auto& shape : shapes) doc.shapes.push_back(std::move(shape));
        return true;
    }
    if (command == L"artboard" && args.size() == 4) {
        design::Point origin, size;
        return number(args[0], origin.x) && number(args[1], origin.y) &&
               number(args[2], size.x) && number(args[3], size.y) && design::set_artboard(doc, origin, size);
    }
    if (command == L"clear-artboard" && args.empty()) {
        doc.artboard.reset();
        doc.artboardColor.reset();
        return true;
    }
    if (command == L"artboard-color" && args.size() == 1 && doc.artboard) {
        const std::wstring_view value(args[0]);
        const auto color = design::parse_color(winrt::to_string(value));
        if (!color && value != L"default") return false;
        doc.artboardColor = color;
        return true;
    }
    if (command == L"intent" && args.size() == 1) {
        if (!design::valid_annotation(args[0], design::maxIntentLength)) return false;
        doc.intent = args[0];
        return true;
    }
    if (command == L"coordinates" && args.size() == 1) {
        const std::wstring_view mode(args[0]);
        if (mode != L"absolute" && mode != L"normalized") return false;
        doc.coordinates = mode == L"normalized" ? design::CoordinateMode::normalized : design::CoordinateMode::absolute;
        return true;
    }
    if (command == L"add") {
        if (args.size() != 4 || doc.shapes.size() >= design::maxShapes) return false;
        const auto kind = design::parse_kind(winrt::to_string(std::wstring_view(args[0])));
        design::Point p;
        double size{};
        if (!kind || *kind == design::Kind::compound ||
            !number(args[1], p.x) || !number(args[2], p.y) || !number(args[3], size) || size < 2)
            return false;
        const auto shape = design::make_primitive(*kind, p, size);
        if (!design::valid(shape)) return false;
        doc.shapes.push_back(shape);
        return true;
    }
    if (command == L"object" && args.size() == 3 && doc.shapes.size() < design::maxShapes) {
        const auto object = design::parse_ui_object(args[0]);
        design::Point p;
        if (!object || !number(args[1], p.x) || !number(args[2], p.y)) return false;
        auto shape = design::make_ui_object(*object, p);
        if (!design::valid(shape)) return false;
        doc.shapes.push_back(std::move(shape));
        return true;
    }
    if (command == L"icon" && (args.size() == 3 || args.size() == 4) && doc.shapes.size() < design::maxShapes) {
        const auto icon = design::find_icon(args[0]);
        design::Point point;
        double size = 32;
        if (!icon || !number(args[1], point.x) || !number(args[2], point.y) ||
            (args.size() == 4 && !number(args[3], size)) || size < 2) return false;
        auto shape = design::make_icon(icon->icon, point, size);
        if (!design::valid(shape)) return false;
        doc.shapes.push_back(std::move(shape));
        return true;
    }
    if (command == L"clear-guides" && args.empty()) {
        doc.guides.reset();
        return true;
    }
    int i = 0;
    if (args.empty() || !number(args[0], i) || i < 1 || static_cast<std::size_t>(i) > doc.shapes.size())
        return false;
    --i;
    auto& s = doc.shapes[i];
    if (command == L"lock" && args.size() == 2) {
        const std::wstring_view value(args[1]);
        if (value != L"on" && value != L"off") return false;
        for (const int index : design::expand_groups(doc, std::span{&i, 1}))
            doc.shapes[index].locked = value == L"on";
        return true;
    }
    if (command == L"image" && args.size() == 2 && design::has_fill(s.kind)) {
        auto image = design::load_shape_image(args[1]);
        if (!image || !design::image_fill_fits(doc, std::span{&i, 1}, image)) return false;
        s.image = std::move(image);
        s.fillTransparency = 0;
        s.stretchImage = false;
        return true;
    }
    if (command == L"clear-image" && args.size() == 1 && design::has_fill(s.kind)) {
        s.image.reset();
        s.fillTransparency = 0;
        s.stretchImage = false;
        return true;
    }
    if (command == L"neon" && args.size() == 4 && design::supports_neon(s.kind)) {
        design::NeonEffect effect;
        if (!number(args[1], effect.radius) || !number(args[2], effect.intensity)) return false;
        if (std::wstring_view(args[3]) != L"auto") {
            effect.color = design::parse_color(winrt::to_string(args[3]));
            if (!effect.color) return false;
        }
        s.neon = effect;
        return design::valid(s);
    }
    if (command == L"clear-neon" && args.size() == 1 && design::supports_neon(s.kind)) {
        s.neon.reset();
        return true;
    }
    if (s.connector && (command == L"attach" || command == L"detach")) {
        const bool attaching = command == L"attach";
        if (args.size() != (attaching ? 4 : 2)) return false;
        const std::wstring_view end = args[1];
        if (end != L"start" && end != L"end") return false;
        const int index = end == L"start" ? 0 : 1;
        if (attaching) {
            int target{};
            const auto magnet = winrt::to_string(args[3]);
            const auto found = std::ranges::find(design::magnetKeys, magnet);
            if (found == design::magnetKeys.end() || !number(args[2], target) || target < 1 ||
                static_cast<std::size_t>(target) > doc.shapes.size() || !design::can_attach(doc.shapes[target - 1].kind))
                return false;
            design::set_connector_end(s, index, {}, &doc.shapes[target - 1],
                static_cast<design::Magnet>(found - design::magnetKeys.begin()));
        } else {
            const auto ends = design::connector_endpoints(s, design::ConnectorTargets(doc));
            design::set_connector_end(s, index, ends[index]);
        }
        return true;
    }
    if (s.connector && command == L"bend" && args.size() == 2) {
        auto data = *s.connector;
        int bends = -1;
        if (std::wstring_view(args[1]) != L"auto" &&
            (!number(args[1], bends) || bends < 0 || bends > design::maxConnectorBends)) return false;
        design::set_connector_bends(data, bends);
        s.connector = std::make_shared<const design::Connector>(std::move(data));
        return true;
    }
    if (s.connector && command == L"delete-bend" && args.size() == 2) {
        int vertex{};
        return number(args[1], vertex) && vertex > 0 &&
            design::remove_connector_bend(s, design::ConnectorTargets(doc), static_cast<std::size_t>(vertex));
    }
    if (s.connector && command == L"bend-point" && args.size() == 4) {
        int vertex{};
        design::Point target;
        if (!number(args[1], vertex) || vertex < 1 || !number(args[2], target.x) || !number(args[3], target.y))
            return false;
        const auto route = design::route_connector(s, design::ConnectorTargets(doc));
        return design::move_connector_bend(s, route, static_cast<std::size_t>(vertex), target);
    }
    if (s.connector && command == L"arrowheads" && args.size() == 3) {
        auto data = *s.connector;
        for (int j = 0; j < 2; ++j) {
            const auto key = winrt::to_string(args[j + 1]);
            const auto found = std::ranges::find(design::arrowheadKeys, key);
            if (found == design::arrowheadKeys.end()) return false;
            data.heads[j] = static_cast<design::Arrowhead>(found - design::arrowheadKeys.begin());
        }
        s.connector = std::make_shared<const design::Connector>(std::move(data));
        return true;
    }
    if (command == L"snap-move" && (args.size() == 3 || args.size() == 4)) {
        design::Point delta;
        double tolerance = 10;
        if (!number(args[1], delta.x) || !number(args[2], delta.y) ||
            (args.size() == 4 && (!number(args[3], tolerance) || tolerance < 0))) return false;
        if (delta.x || delta.y) {
            const design::EdgeTargets edges(doc.shapes, std::span{&i, 1});
            if (const auto contact = edges.match(s, delta, tolerance))
                delta = contact->offset;
            else if (const auto snapped = design::snap_move(design::bounds(s), delta, doc.guides, {}, tolerance, doc.artboard))
                delta = snapped->offset;
        }
        design::move(s, delta);
        return design::valid(s);
    }
    if (command == L"ungroup" && args.size() == 1 && s.component) {
        const auto group = s.component;
        for (auto& shape : doc.shapes)
            if (shape.component == group) shape.component.reset();
        return true;
    }
    if (command == L"set-icon" && args.size() == 2 && s.kind == design::Kind::icon) {
        const auto icon = design::find_icon(args[1]);
        if (!icon) return false;
        s.icon = icon->icon;
        return true;
    }
    if (command == L"bounds" && args.size() == 5) {
        design::Point origin, size;
        return number(args[1], origin.x) && number(args[2], origin.y) &&
               number(args[3], size.x) && number(args[4], size.y) && design::set_bounds(s, origin, size);
    }
    if (command == L"label" && args.size() == 2) {
        if (!design::valid_annotation(args[1], design::maxLabelLength)) return false;
        s.label = args[1];
        return true;
    }
    if (command == L"text" && args.size() == 2) {
        if (!design::has_fill(s.kind) ||
            !design::valid_annotation(args[1], design::maxTextLength)) return false;
        s.text = args[1];
        return true;
    }
    if (command == L"text-placement" && args.size() == 2 && design::has_fill(s.kind)) {
        const auto found = std::ranges::find(design::textPlacementKeys, std::wstring_view(args[1]));
        if (found == design::textPlacementKeys.end()) return false;
        s.textPlacement = static_cast<design::TextPlacement>(found - design::textPlacementKeys.begin());
        return true;
    }
    if (command == L"wrap-text" && args.size() == 2 && design::has_fill(s.kind)) {
        const std::wstring_view value(args[1]);
        if (value != L"on" && value != L"off") return false;
        s.wrapText = value == L"on";
        return true;
    }
    if (command == L"delete" && args.size() == 1) {
        design::sync_connector_positions(doc);
        const auto indices = design::expand_groups(doc, std::span{&i, 1});
        for (auto index = indices.rbegin(); index != indices.rend(); ++index)
            doc.shapes.erase(doc.shapes.begin() + *index);
        return true;
    }
    if (command == L"round" && args.size() == 2)
        return design::has_rounding(s.kind) && number(args[1], s.radius) && design::valid(s);
    if (command == L"color" && args.size() == 3) {
        const std::wstring_view part(args[1]), value(args[2]);
        if (part != L"stroke" && (part != L"fill" || !design::has_fill(s.kind)))
            return false;
        const auto color = design::parse_color(winrt::to_string(value));
        if (value != L"default" && !color) return false;
        design::StylePatch patch;
        (part == L"fill" ? patch.fill : patch.stroke).emplace(color);
        design::apply_style(s, patch);
        return true;
    }
    if (command == L"resize" && args.size() == 3) {
        const std::wstring_view dimension(args[1]);
        double change = 0;
        if ((dimension != L"width" && dimension != L"height") || !number(args[2], change)) return false;
        if (!s.component) return design::resize(s, dimension == L"height", change);
        const auto members = design::expand_groups(doc, std::span{&i, 1});
        const auto b = design::selection_bounds(doc, members);
        const auto span = dimension == L"height" ? b.bottom - b.top : b.right - b.left;
        if (span <= 0) return false;
        for (int member : members)
            if (!design::scale_uniform(doc.shapes[member], {b.left,b.top}, (span+change)/span)) return false;
        return true;
    }
    if (command == L"guides" && args.size() == 3) {
        int horizontal = 0, vertical = 0;
        return number(args[1], horizontal) && number(args[2], vertical) && design::set_guides(doc, s, horizontal, vertical);
    }
    design::Point p;
    if (command == L"move" && args.size() == 3 && number(args[1], p.x) && number(args[2], p.y)) {
        design::move(s, p);
        return design::valid(s);
    }
    if (command == L"duplicate" && args.size() >= 3 && doc.shapes.size() < design::maxShapes &&
        number(args[1], p.x) && number(args[2], p.y)) {
        std::vector<int> indices{i};
        for (const auto input : args.subspan(3)) {
            int index{};
            if (!number(input, index) || index < 1 || static_cast<std::size_t>(index) > doc.shapes.size())
                return false;
            indices.push_back(index - 1);
        }
        std::ranges::sort(indices);
        if (std::adjacent_find(indices.begin(), indices.end()) != indices.end()) return false;
        auto copies = design::duplicate_shapes(doc, design::expand_groups(doc, indices), p);
        if (copies.empty()) return false;
        doc.shapes.insert(doc.shapes.end(), std::make_move_iterator(copies.begin()), std::make_move_iterator(copies.end()));
        return true;
    }
    int anchor = 0;
    if ((command != L"handle" && command != L"snap") || args.size() != 4 ||
        !number(args[1], anchor) || anchor < 1 || anchor > design::anchor_count(s.kind) ||
        !number(args[2], p.x) || !number(args[3], p.y)) return false;
    --anchor;
    if (command == L"handle") {
        if (s.connector) design::set_connector_end(s, anchor, p);
        else design::move_handle(s, anchor, p);
    } else {
        if (!doc.guides) return false;
        const auto target = design::snap(*doc.guides, p, std::numeric_limits<double>::infinity());
        if (!target) return false;
        const auto from = design::anchor(s, anchor);
        design::move(s, {target->x - from.x, target->y - from.y});
    }
    return design::valid(s);
}

int merge(Args args, design::Document& doc) {
    if (args.size() < 2) return fail("select two or more shape indices to merge.");
    std::vector<int> indices;
    indices.reserve(args.size());
    for (const auto input : args) {
        int index{};
        if (!number(input, index) || index < 1) return fail("invalid shape index.");
        indices.push_back(index - 1);
    }
    std::ranges::sort(indices);
    switch (design::merge_shapes(doc, indices)) {
    case design::MergeResult::success: return 0;
    case design::MergeResult::unsupported: return fail("merge requires distinct unlocked triangle, quadrilateral, ellipse or compound shapes.");
    case design::MergeResult::disconnected: return fail("select an enclosing shape and its cutouts, or shapes connected by overlaps or shared vertices.");
    case design::MergeResult::geometryError: return fail("the combined outline could not be created.");
    }
    return 1;
}

int arrange(std::wstring_view command, Args args, design::Document& doc) {
    if (args.size() < 2 || args.size() - 1 > doc.shapes.size()) return fail("select distinct shape indices.");
    const std::wstring_view mode = args[0];
    std::vector<int> indices;
    indices.reserve(args.size() - 1);
    for (const auto input : args.subspan(1)) {
        int index{};
        if (!number(input, index) || index < 1 || static_cast<std::size_t>(index) > doc.shapes.size())
            return fail("invalid shape index.");
        indices.push_back(index - 1);
    }
    std::ranges::sort(indices);
    if (std::adjacent_find(indices.begin(), indices.end()) != indices.end()) return fail("duplicate shape index.");
    if (command == L"stack") {
        constexpr std::wstring_view modes[]{L"front", L"forward", L"backward", L"back"};
        const auto match = std::ranges::find(modes, mode);
        if (match == std::end(modes)) return fail("invalid stacking direction.");
        const auto order = design::stack_order(doc, indices, static_cast<design::StackMove>(match - std::begin(modes)));
        if (!order.empty()) design::apply_stack_order(doc, order);
        return 0;
    }
    design::Arrangement arrangement{};
    if (command == L"distribute") {
        if (mode != L"horizontal" && mode != L"vertical") return fail("invalid distribution axis.");
        arrangement = mode == L"horizontal" ? design::Arrangement::distributeX : design::Arrangement::distributeY;
    } else {
        constexpr std::wstring_view modes[]{L"left", L"center", L"right", L"top", L"middle", L"bottom"};
        const auto match = std::ranges::find(modes, mode);
        if (match == std::end(modes)) return fail("invalid alignment.");
        arrangement = static_cast<design::Arrangement>(match - std::begin(modes));
    }
    switch (design::arrange_shapes(doc, indices, arrangement, command == L"align-board")) {
    case design::ArrangeResult::changed: case design::ArrangeResult::unchanged: return 0;
    case design::ArrangeResult::invalidSelection:
        return fail("alignment requires two movable objects or groups, board alignment an artboard and one movable selection, and distribution three movable objects or groups.");
    case design::ArrangeResult::tooCrowded: return fail("the selected span is too small to distribute without overlap.");
    case design::ArrangeResult::outsideCanvas: return fail("the resulting positions exceed the canvas coordinate range.");
    }
    return 1;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 1 || std::wstring_view(argv[1]) == L"--help") {
        std::cout << help;
        return output_status("cannot write help to stdout.");
    }
    const std::wstring_view command(argv[1]);
    if (command.starts_with(L"library-") && command != L"library-insert") {
        winrt::init_apartment();
        const int status = library_command(command, Args(argv+2,argc-2));
        winrt::uninit_apartment();
        return status;
    }
    if (command == L"components" && argc == 2) {
        for (const auto& entry : design::component_catalog())
            std::cout << winrt::to_string(entry.key) << '\t' << winrt::to_string(entry.title) << '\n';
        return output_status("cannot write the component catalog to stdout.");
    }
    if (command == L"icons" && argc == 2) {
        for (const auto& entry : design::icon_catalog())
            if (entry.icon != fw3::ui::ToolIcon::none)
                std::cout << winrt::to_string(entry.key) << '\t' << winrt::to_string(entry.label) << '\n';
        return output_status("cannot write the icon catalog to stdout.");
    }
    design::Document doc;
    if (command != L"new" || argc != 2) {
        if (argc < 3) return fail("a command and input document are required. See --help.");
        const bool fromStdin = std::wstring_view(argv[2]) == L"-";
        if (fromStdin && _setmode(_fileno(stdin), _O_BINARY) == -1)
            return fail("cannot read the document from stdin.");
        winrt::init_apartment();
        const bool loaded = fromStdin ? design::read(std::cin, doc) : design::load(argv[2], doc);
        if (loaded && (command == L"preview" || command == L"pdf" || command == L"print") && argc >= 4) {
            const auto args = Args(argv + 4, argc - 4);
            const int status = command == L"print" ? print_file(doc, argv[3], args) : preview(doc, argv[3], args, command == L"pdf");
            winrt::uninit_apartment();
            return status;
        }
        if (loaded && ((command == L"outline-text" && argc>=4) ||
                       (command == L"console" && argc>=4 && std::wstring_view(argv[3])==L"tv"))) {
            std::vector<int> indices;
            const int start = command == L"console" ? 4 : 3;
            for (int i=start; i<argc; ++i) {
                int value{};
                if (!number(argv[i],value) || value < 1) return fail("invalid text target.");
                indices.push_back(value-1);
            }
            Gdiplus::GdiplusStartupInput startup;
            ULONG_PTR token{};
            if (Gdiplus::GdiplusStartup(&token,&startup,nullptr)!=Gdiplus::Ok) return fail("graphics unavailable.");
            std::wstring error;
            {
                fw3::ui::Context ui;
                design::CanvasResources resources;
                design::BatchUndo before;
                if (!ui.update_resources(fw3::ui::baseDpi,fw3::ui::Theme::light)) error=L"graphics unavailable.";
                else error=design::outline_selection(doc,indices,ui,resources,before);
            }
            Gdiplus::GdiplusShutdown(token);
            winrt::uninit_apartment();
            if (!error.empty()) return fail(winrt::to_string(error).c_str());
            std::cout << design::json(doc);
            return output_status("cannot write document.");
        }
        if (loaded && command == L"library-insert") {
            design::Document item;
            design::Point center{};
            const bool ok = argc==6 && number(argv[4],center.x) && number(argv[5],center.y) &&
                design::library_read(argv[3],item) && item.shapes.size() <= design::maxShapes-doc.shapes.size() &&
                design::image_fill_fits(doc, {}, {}, item.shapes) && design::position_item(item,center);
            winrt::uninit_apartment();
            if (!ok) return fail("cannot insert library item. Check the name, center and document limits.");
            design::unique_names(doc,item.shapes);
            doc.shapes.insert(doc.shapes.end(), std::make_move_iterator(item.shapes.begin()), std::make_move_iterator(item.shapes.end()));
            std::cout << design::json(doc);
            return output_status("cannot write document.");
        }
        winrt::uninit_apartment();
        if (!loaded) return fail("cannot read a valid FW3 Design JSON document.");
        if (command==L"nodes" && argc==4) {
            int index{};
            if (!number(argv[3],index) || index<1 || static_cast<size_t>(index)>doc.shapes.size())
                return fail("invalid shape index.");
            const auto paths=design::nodes(doc.shapes[index-1]);
            if (paths.empty()) return fail("select a closed shape.");
            std::cout<<std::setprecision(15)<<"{\"unit\":\"DIP\",\"contours\":[";
            auto point=[](design::Point p){
                auto dip=[](double n){return std::round(n*1e6)/1e6+0.;};
                std::cout<<'['<<dip(p.x)<<','<<dip(p.y)<<']';
            };
            for (size_t i=0;i<paths.size();++i) {
                std::cout<<(i?",[":"[");
                for (size_t j=0;j<paths[i].size();++j) {
                    const auto& k=paths[i][j];
                    if (j) std::cout<<',';
                    std::cout<<"{\"point\":";point(k.p);
                    std::cout<<",\"in\":";point(k.in);
                    std::cout<<",\"out\":";point(k.out);
                    std::cout<<'}';
                }
                std::cout<<']';
            }
            std::cout<<"]}\n";
            return output_status("cannot write nodes.");
        }
        if (command == L"layers" && (argc == 3 || argc == 4)) {
            const std::wstring_view query = argc == 4 ? argv[3] : L"";
            if (!design::valid_annotation(query, design::maxLabelLength)) return fail("invalid layer query.");
            design::write_layers(std::cout, doc, query);
            return output_status("cannot write layers to stdout.");
        }
        if (command == L"route" && argc == 4) {
            int index{};
            if (!number(argv[3], index) || index < 1 || static_cast<std::size_t>(index) > doc.shapes.size() ||
                !doc.shapes[index - 1].connector) return fail("invalid connector index.");
            const auto drawings = design::route_connectors(doc, design::ConnectorTargets(doc));
            const auto& drawing = drawings[index - 1];
            std::cout << std::fixed << std::setprecision(1) << "{\"points\":[";
            bool first = true;
            for (const auto p : drawing.route.points) {
                std::cout << (first ? "" : ",") << '[' << design::round_dip(p.x) << ',' << design::round_dip(p.y) << ']';
                first = false;
            }
            std::cout << std::defaultfloat << std::setprecision(17) << "],\"jumps\":[";
            first = true;
            for (std::size_t i = 0; i < drawing.jumps.size(); ++i)
                for (const auto jump : drawing.jumps[i]) {
                    std::cout << (first ? "" : ",") << "{\"segment\":" << i + 1 << ",\"distance\":" << jump.distance
                        << ",\"radius\":" << jump.radius << ",\"over\":" << (jump.over ? "true" : "false") << '}';
                    first = false;
                }
            std::cout << "]}\n";
            return output_status("cannot write route to stdout.");
        }
        if (command == L"handoff" && argc == 3) {
            if (doc.shapes.empty() && !doc.artboard) return fail("there are no shapes or artboard to hand off.");
            std::cout << design::handoff_prompt(doc);
            return output_status("cannot write the prompt to stdout.");
        }
        std::optional<design::Document> prior;
        if (design::linked(doc) && command!=L"read" && command!=L"write") prior=doc;
        if (command == L"write" && argc == 4) {
            const auto contents = design::save_and_serialize(argv[3], doc);
            if (!contents) return fail("cannot save the destination.");
            std::cout << *contents;
            return output_status("cannot write JSON to stdout.");
        } else if (command == L"merge") {
            if (const int status = merge(Args(argv + 3, argc - 3), doc)) return status;
        } else if (command == L"console" && argc >= 4) {
            std::vector<int> indices;
            for (const auto token : Args(argv + 4, argc - 4)) {
                int index{};
                if (!number(token, index) || index < 1 || static_cast<std::size_t>(index) > doc.shapes.size())
                    return fail("invalid console target shape.");
                indices.push_back(index - 1);
            }
            if (design::tool_command(argv[3])) {
                design::BatchUndo before;
                auto error=design::run_tool(doc,indices,argv[3],before);
                if (!error.empty()) return fail(winrt::to_string(error).c_str());
            } else {
            auto changes = design::prepare_console_edit(doc, indices, argv[3]);
            if (changes.status == design::ConsoleStatus::placementChoices) {
                std::cout << std::setprecision(15) << "{\"recommended\":" << changes.choices[changes.recommended].count
                          << ",\"choices\":[";
                bool first = true;
                for (const auto& c : changes.choices) {
                    std::cout << (first ? "" : ",") << "{\"count\":" << c.count;
                    if (changes.tread)
                        std::cout << ",\"thicknessDip\":" << changes.tread->thickness << ",\"blockDip\":" << c.block
                                  << ",\"gapDip\":" << c.gap;
                    else std::cout << ",\"innerDiameterDip\":" << c.inner << ",\"ballDiameterDip\":" << c.ball;
                    std::cout << "}";
                    first = false;
                }
                std::cout << "]}\n";
                return output_status("cannot write placement choices.");
            }
            if (changes.status != design::ConsoleStatus::ready && changes.status != design::ConsoleStatus::unchanged) {
                const auto message = winrt::to_string(design::console_status_text(changes.status));
                return fail(message.c_str());
            }
            for (std::size_t i = 0; i < changes.indices.size(); ++i)
                doc.shapes[changes.indices[i]] = std::move(changes.shapes[i]);
            for (auto& shape : changes.additions) doc.shapes.push_back(std::move(shape));
            }
        } else if (command == L"align" || command == L"align-board" || command == L"distribute" || command == L"stack") {
            if (const int status = arrange(command, Args(argv + 3, argc - 3), doc)) return status;
        } else if (!(command == L"read" && argc == 3) && !edit(command, Args(argv + 3, argc - 3), doc)) {
            return fail("invalid command or arguments. See --help.");
        }
        if (prior) {
            design::Changes effects;
            auto error=design::propagate(doc,*prior,effects);
            if (!error.empty()) return fail(winrt::to_string(error).c_str());
        }
    }
    std::cout << design::json(doc);
    return output_status("cannot write JSON to stdout.");
}
