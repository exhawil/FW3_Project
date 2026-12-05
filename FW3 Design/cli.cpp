#include "design.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <winrt/base.h>

namespace {
namespace design = fw3::design;
using Args = std::span<wchar_t*>;

constexpr auto help =
    "FW3 Design - edit a design through JSON\n"
    "  fw3design-cli new\n"
    "  fw3design-cli read FILE\n"
    "  fw3design-cli add FILE line|triangle|quadrilateral|ellipse X Y SIZE\n"
    "  fw3design-cli handle FILE SHAPE ANCHOR X Y\n"
    "  fw3design-cli round FILE SHAPE AMOUNT\n"
    "  fw3design-cli move FILE SHAPE DX DY\n"
    "  fw3design-cli duplicate FILE SHAPE DX DY\n"
    "  fw3design-cli merge FILE SHAPE SHAPE [SHAPE ...]\n"
    "  fw3design-cli resize FILE SHAPE width|height DELTA\n"
    "  fw3design-cli color FILE SHAPE fill|stroke '#RRGGBB[AA]'|default\n"
    "  fw3design-cli coordinates FILE absolute|normalized\n"
    "  fw3design-cli snap FILE SHAPE ANCHOR X Y\n"
    "  fw3design-cli guides FILE SHAPE HORIZONTAL_GAP VERTICAL_GAP\n"
    "  fw3design-cli clear-guides FILE\n"
    "  fw3design-cli delete FILE SHAPE\n"
    "  fw3design-cli write SOURCE DESTINATION\n"
    "Commands emit JSON on stdout. write also saves DESTINATION. Use - for stdin.\n"
    "Shape and anchor indices start at 1. Geometry command inputs are in absolute DIP.\n"
    "Ellipse anchors: left, top, right, bottom.\n"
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

bool edit(std::wstring_view command, Args args, design::Document& doc) {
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
        const auto shape = design::make_shape(*kind, p, size);
        if (!design::valid(shape)) return false;
        doc.shapes.push_back(shape);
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
    if (command == L"delete" && args.size() == 1) {
        doc.shapes.erase(doc.shapes.begin() + i);
        return true;
    }
    if (command == L"round" && args.size() == 2)
        return design::is_polygon(s.kind) && number(args[1], s.radius) && design::valid(s);
    if (command == L"color" && args.size() == 3) {
        const std::wstring_view part(args[1]), value(args[2]);
        if (part != L"stroke" && (part != L"fill" || s.kind == design::Kind::line)) return false;
        const auto color = design::parse_color(winrt::to_string(value));
        if (value != L"default" && !color) return false;
        (part == L"fill" ? s.fillColor : s.strokeColor) = color;
        return true;
    }
    if (command == L"resize" && args.size() == 3) {
        const std::wstring_view dimension(args[1]);
        double change = 0;
        return (dimension == L"width" || dimension == L"height") && number(args[2], change) &&
               design::resize(s, dimension == L"height", change);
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
    if (command == L"duplicate" && args.size() == 3 && doc.shapes.size() < design::maxShapes &&
        number(args[1], p.x) && number(args[2], p.y)) {
        auto copy = s;
        design::move(copy, p);
        if (!design::valid(copy)) return false;
        doc.shapes.push_back(copy);
        return true;
    }
    int anchor = 0;
    if ((command != L"handle" && command != L"snap") || args.size() != 4 ||
        !number(args[1], anchor) || anchor < 1 || anchor > design::anchor_count(s.kind) ||
        !number(args[2], p.x) || !number(args[3], p.y)) return false;
    --anchor;
    if (command == L"handle") {
        design::move_handle(s, anchor, p);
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
    case design::MergeResult::unsupported: return fail("merge requires distinct triangle, quadrilateral or compound shape indices.");
    case design::MergeResult::disconnected: return fail("all selected shapes must be connected through shared vertices.");
    case design::MergeResult::geometryError: return fail("the combined outline could not be created.");
    }
    return 1;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 1 || std::wstring_view(argv[1]) == L"--help") {
        std::cout << help;
        return 0;
    }
    const std::wstring_view command(argv[1]);
    design::Document doc;
    if (command != L"new" || argc != 2) {
        if (argc < 3) return fail("a command and input document are required. See --help.");
        winrt::init_apartment();
        const bool loaded = std::wstring_view(argv[2]) == L"-" ? design::read(std::cin, doc) : design::load(argv[2], doc);
        winrt::uninit_apartment();
        if (!loaded) return fail("cannot read a valid FW3 Design JSON document.");
        if (command == L"write" && argc == 4) {
            if (!design::save(argv[3], doc)) return fail("cannot save the destination.");
        } else if (command == L"merge") {
            if (const int status = merge(Args(argv + 3, argc - 3), doc)) return status;
        } else if (!(command == L"read" && argc == 3) && !edit(command, Args(argv + 3, argc - 3), doc)) {
            return fail("invalid command or arguments. See --help.");
        }
    }
    std::cout << design::json(doc);
    return std::cout ? 0 : fail("cannot write JSON to stdout.");
}
