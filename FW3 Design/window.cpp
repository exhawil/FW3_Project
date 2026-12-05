#include "canvas.hpp"
#include "Fw3ColorPicker.hpp"
#include "Fw3Save.hpp"
#include "resource.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <sstream>
#include <variant>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <winrt/base.h>

namespace {
namespace design = fw3::design;
namespace ui = fw3::ui;
namespace fs = std::filesystem;
using design::Document;
using design::CoordinateMode;
using design::Kind;
using design::Point;
using design::Shape;
using Icon = ui::ToolIcon;

constexpr wchar_t windowClass[] = L"FW3Design.Window";
constexpr wchar_t canvasClass[] = L"FW3Design.Canvas";
constexpr COMDLG_FILTERSPEC files[]{{L"FW3 Design JSON (*.json)", L"*.json"}, {L"모든 파일", L"*.*"}};
constexpr ui::SaveFormat saveFormats[]{{1, L"FW3 Design JSON", L"*.json", L"json"}};

enum Command { open = 200, save, insertLine, insertTriangle, insertSquare, insertCircle,
               transform, roundCorners, setGuides, copyJson, settings,
               rightTriangle, rectangle, resetShape, light, dark, erase, newDoc, saveAs,
               absoluteCoordinates, normalizedCoordinates, selectFill, selectStroke,
               copyShape, cutShape, pasteShape, undo, taller, shorter, narrower, wider,
               zoomOutButton, zoomResetButton, zoomInButton, mergeSelection,
               toggleHorizontalGuides, toggleVerticalGuides, multiLime, multiCyan, multiYellow, multiPink };

constexpr ui::MenuSwatch multiSwatches[]{{multiLime, design::defaultMultiSelectionArgb},
    {multiCyan, 0xff00ffff}, {multiYellow, 0xfffff200}, {multiPink, 0xffff39b5}};
constexpr const wchar_t* multiNames[]{L"형광 라임", L"형광 시안", L"형광 노랑", L"형광 분홍"};
static_assert(std::size(multiSwatches) == std::size(multiNames));

struct Tool {
    Command command;
    const wchar_t* label;
    Icon icon;
    int width;
    bool menu = false;
};

constexpr Tool tools[] = {
    {open, L"열기", Icon::folder, 28}, {save, L"저장", Icon::save, 28},
    {insertLine, L"직선", Icon::shapeLine, 28}, {insertTriangle, L"정삼각형", Icon::shapeTriangle, 28},
    {insertSquare, L"정사각형", Icon::shapeSquare, 28}, {insertCircle, L"원", Icon::shapeCircle, 28},
    {transform, L"형태 변환", Icon::shapeTool, 100, true},
    {roundCorners, L"둥글기", Icon::angleGuide, 78},
    {mergeSelection, L"도형 합치기", Icon::layerMerge, 109},
    {setGuides, L"가이드 설정", Icon::grid, 102},
    {selectFill, L"채우기 색", Icon::fillBucket, 86},
    {selectStroke, L"외곽선 색", Icon::palette, 86},
    {copyJson, L"JSON 복사", Icon::clipboard, 100},
    {settings, L"설정", Icon::settings, 28},
    {zoomOutButton, L"화면 축소", Icon::zoomOut, 28},
    {zoomResetButton, L"100%", Icon::none, 58},
    {zoomInButton, L"화면 확대", Icon::zoomIn, 28}
};

constexpr double minZoom = .2, maxZoom = 5.0, wheelZoom = 1.15;

struct Options {
    ui::DialogAppearance appearance;
    bool guide, canSet, canClear;
    int first, second;
};

struct ColorOptions {
    ui::DialogAppearance appearance;
    ui::ColorPicker picker;
    const wchar_t* title;
    std::uint32_t initial;
    std::optional<std::uint32_t> result;
};

INT_PTR CALLBACK color_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* options = reinterpret_cast<ColorOptions*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        options = reinterpret_cast<ColorOptions*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        auto& appearance = options->appearance;
        appearance.apply(hwnd, GetDpiForWindow(hwnd));
        SetWindowTextW(hwnd, options->title);
        if (!options->picker.create(hwnd, hwnd, appearance.core, IDC_PICKER)) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        options->picker.add_quick_colors();
        options->picker.set_color(options->initial);
        RECT area{};
        GetClientRect(hwnd, &area);
        RECT footer{0, 219, 0, 219};
        MapDialogRect(hwnd, &footer);
        options->picker.place({0, 0, area.right, footer.top});
        const auto firstButton = GetDlgItem(hwnd, IDC_DEFAULT_COLOR);
        SetWindowPos(options->picker.window(), GetWindow(firstButton, GW_HWNDPREV), 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetFocus(options->picker.window());
        return FALSE;
    }
    if (msg != WM_COMMAND || !options) return FALSE;
    switch (LOWORD(wp)) {
    case IDOK:
        // Losing focus commits a typed HEX value in the shared picker.
        SetFocus(GetDlgItem(hwnd, IDOK));
        options->result = options->picker.color();
        EndDialog(hwnd, IDOK);
        return TRUE;
    case IDC_DEFAULT_COLOR:
        options->result.reset();
        EndDialog(hwnd, IDOK);
        return TRUE;
    case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
    default: return FALSE;
    }
}

std::optional<int> read_integer(HWND dialog, int id) {
    const auto edit = GetDlgItem(dialog, id);
    const int length = GetWindowTextLengthW(edit);
    wchar_t text[6]{};
    if (length <= 0 || length >= static_cast<int>(ARRAYSIZE(text)) ||
        GetWindowTextW(edit, text, ARRAYSIZE(text)) != length) return {};
    int value = 0;
    for (int i = 0; i < length; ++i) {
        if (text[i] < L'0' || text[i] > L'9') return {};
        value = value * 10 + (text[i] - L'0');
    }
    if (value > design::maxGap) return {};
    return value;
}

INT_PTR CALLBACK options_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* options = reinterpret_cast<Options*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        options = reinterpret_cast<Options*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        options->appearance.apply(hwnd, GetDpiForWindow(hwnd));
        if (options->guide) {
            SetDlgItemInt(hwnd, IDC_HORIZONTAL, options->first, FALSE);
            SetDlgItemInt(hwnd, IDC_VERTICAL, options->second, FALSE);
            EnableWindow(GetDlgItem(hwnd, IDC_CLEAR), options->canClear);
            if (!options->canSet) {
                EnableWindow(GetDlgItem(hwnd, IDOK), FALSE);
                EnableWindow(GetDlgItem(hwnd, IDC_HORIZONTAL), FALSE);
                EnableWindow(GetDlgItem(hwnd, IDC_VERTICAL), FALSE);
                SetDlgItemTextW(hwnd, IDC_ERROR, L"기준으로 쓸 사각형을 먼저 선택하세요.");
            }
        } else {
            SetDlgItemInt(hwnd, IDC_RADIUS, options->first, FALSE);
        }
        return TRUE;
    }
    if (msg != WM_COMMAND || !options) return FALSE;
    const int id = LOWORD(wp);
    if (id == IDCANCEL || (id == IDC_CLEAR && options->guide && options->canClear)) {
        EndDialog(hwnd, id);
        return TRUE;
    }
    if (id != IDOK || (options->guide && !options->canSet)) return FALSE;
    const auto a = read_integer(hwnd, options->guide ? IDC_HORIZONTAL : IDC_RADIUS);
    const auto b = options->guide ? read_integer(hwnd, IDC_VERTICAL) : std::optional{0};
    if (!a || !b) {
        SetDlgItemTextW(hwnd, IDC_ERROR, L"0부터 10000까지의 정수를 입력하세요.");
        return TRUE;
    }
    options->first = *a;
    options->second = *b;
    EndDialog(hwnd, IDOK);
    return TRUE;
}

fs::path settings_folder() {
    PWSTR documents = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return {};
    const auto folder = fs::path(documents) / L"FW3 Data" / L"FW3 Design";
    CoTaskMemFree(documents);
    std::error_code error;
    fs::create_directories(folder, error);
    return error ? fs::path{} : folder;
}

class Window {
public:
    explicit Window(HINSTANCE instance) : instance(instance) {}
    bool create(int show, const fs::path& initial);
    HWND hwnd{};

private:
    enum class Drag { none, shape, handle, pan };
    enum class ShapeAction { inserted, removed, edited };
    struct ShapeUndo { ShapeAction action; int index; Shape shape; };
    struct BatchUndo { std::vector<std::pair<int, Shape>> removed; int merged = -1; };
    using Edit = std::variant<ShapeUndo, std::optional<design::Guides>, CoordinateMode, BatchUndo>;
    struct UndoEntry { Edit before; int selection; std::vector<int> additional; std::uint64_t revision; };

    HINSTANCE instance;
    HWND canvas{}, status{};
    ui::Context appearance;
    ui::ToolbarLayout toolbar;
    ui::Theme theme{};
    design::GuideVisibility guideVisibility;
    unsigned multiSelectionColor{};
    std::array<HWND, std::size(tools)> buttons{};
    fs::path settingsFolder, docPath;
    std::wstring toolbarPath;
    Document doc;
    int toolbarHeight{}, selected = -1, handle = -1, hovered = -1;
    int copySource = -1;
    int preCopySelection = -1;
    bool copyMoved{};
    std::vector<int> additional, preCopyAdditional;
    int horizontalGap = 24, verticalGap = 32;
    std::deque<UndoEntry> history;
    std::uint64_t revision{}, savedRevision{}, nextRevision{};
    double zoom = 1.0;
    bool trackingMouse{};
    Point offset{}, start{}, panOrigin{};
    Drag drag = Drag::none;
    design::DragAxis dragAxis = design::DragAxis::free;
    Shape original;
    std::optional<Point> snapped;

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK canvas_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT window_message(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT canvas_message(UINT msg, WPARAM wp, LPARAM lp);
    HWND button(Command command) const;
    int width(Command command) const;
    void controls();
    void apply_theme(UINT dpi);
    void layout();
    void update(const wchar_t* notice = nullptr);
    void remember(Edit before, int selectionBefore, std::span<const int> additionalBefore = {});
    void undo_edit();
    void reset_view();
    void command(Command action);
    void insert(Kind kind);
    void resize_selection(Command action);
    void convert(Command action);
    void choose_transform();
    void choose_settings();
    void options(bool guide);
    void choose_color(bool fill);
    bool copy_selection();
    void paste_selection();
    void remove_selection();
    std::vector<int> selection_indices() const;
    void toggle_selection(int index);
    void merge_selected();
    bool confirm_changes();
    void open_file(const fs::path& path);
    void choose_file();
    bool save_file(bool as);
    double view_scale() const;
    Point at(LPARAM lp) const;
    void wheel(WPARAM wp, LPARAM lp);
    void zoom_to(double factor, POINT pivot);
    void invalidate_shape(const Shape& shape) const;
    int hit_at(Point point, int ignored = -1, bool insideOnly = false) const;
    int hit_handle(const Shape& shape, Point point) const;
    void set_hover(int index);
    void hover_at(LPARAM lp);
    void begin_drag(LPARAM lp, bool pan, WPARAM keys = 0);
    void move_drag(LPARAM lp);
    void end_drag(bool cancel);
};

bool Window::create(int show, const fs::path& initial) {
    const HICON icon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_DESIGN));
    const HCURSOR arrow = LoadCursorW(nullptr, IDC_ARROW);
    WNDCLASSEXW frame{sizeof(frame)};
    frame.lpfnWndProc = window_proc;
    frame.hInstance = instance;
    frame.hIcon = icon;
    frame.hCursor = arrow;
    frame.lpszClassName = windowClass;
    auto drawing = frame;
    drawing.lpfnWndProc = canvas_proc;
    drawing.hIcon = nullptr;
    drawing.lpszClassName = canvasClass;
    if (!RegisterClassExW(&frame) || !RegisterClassExW(&drawing)) return false;
    settingsFolder = settings_folder();
    if (!settingsFolder.empty()) {
        toolbarPath = (settingsFolder / L"toolbar.bin").native();
        const auto settingsPath = settingsFolder / L"settings.ini";
        if (GetPrivateProfileIntW(L"Window", L"Dark", 0, settingsPath.c_str()))
            theme = ui::Theme::dark;
        guideVisibility.horizontal = GetPrivateProfileIntW(L"View", L"HorizontalGuides", 1, settingsPath.c_str()) != 0;
        guideVisibility.vertical = GetPrivateProfileIntW(L"View", L"VerticalGuides", 1, settingsPath.c_str()) != 0;
        const auto savedColor = GetPrivateProfileIntW(L"View", L"MultiSelectionColor", 0, settingsPath.c_str());
        if (savedColor < std::size(multiSwatches)) multiSelectionColor = savedColor;
    }
    const auto dpi = GetDpiForSystem();
    hwnd = CreateWindowExW(0, windowClass, L"FW3 Design", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(1050, dpi), ui::scale(710, dpi),
                           nullptr, nullptr, instance, this);
    if (!hwnd) return false;
    ShowWindow(hwnd, show);
    if (!initial.empty()) open_file(initial);
    return true;
}

LRESULT CALLBACK Window::window_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->hwnd = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->window_message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

LRESULT CALLBACK Window::canvas_proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->canvas = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->canvas_message(msg, wp, lp) : DefWindowProcW(window, msg, wp, lp);
}

HWND Window::button(Command action) const {
    const auto tool = std::ranges::find(tools, action, &Tool::command);
    return buttons[tool - std::begin(tools)];
}

int Window::width(Command action) const { return std::ranges::find(tools, action, &Tool::command)->width; }

void Window::controls() {
    for (std::size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        buttons[i] = CreateWindowExW(0, L"BUTTON", tool.label, WS_VISIBLE | WS_CHILD | WS_TABSTOP,
                                     0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(tool.command)),
                                     instance, nullptr);
        ui::add_tooltip(buttons[i], tool.command == zoomResetButton ? L"배율을 100%로 재설정" : tool.label);
    }
    canvas = CreateWindowExW(0, canvasClass, L"도형 캔버스", WS_VISIBLE | WS_CHILD | WS_TABSTOP,
                             0, 0, 0, 0, hwnd, nullptr, instance, this);
    status = CreateWindowExW(0, L"STATIC", L"", WS_VISIBLE | WS_CHILD | SS_CENTERIMAGE | SS_NOPREFIX,
                             0, 0, 0, 0, hwnd, nullptr, instance, nullptr);
    toolbar.attach_file(hwnd, appearance, toolbarPath.empty() ? nullptr : toolbarPath.c_str());
    apply_theme(GetDpiForWindow(hwnd));
    update();
}

void Window::apply_theme(UINT dpi) {
    (void)appearance.update_resources(dpi, theme);
    appearance.apply_window_theme(hwnd);
    for (std::size_t i = 0; i < std::size(tools); ++i) {
        const auto& tool = tools[i];
        const auto form = tool.menu ? ui::ToolLabel::menu
                                    : tool.width == 28 ? ui::ToolLabel::iconOnly : ui::ToolLabel::besideIcon;
        (void)ui::style_tool_button(buttons[i], appearance, tool.icon, form);
    }
    appearance.set_font(status);
    appearance.release_previous_fonts();
    layout();
    InvalidateRect(hwnd, nullptr, FALSE);
    InvalidateRect(canvas, nullptr, FALSE);
}

void Window::layout() {
    if (!status) return;
    RECT r{};
    GetClientRect(hwnd, &r);
    const auto px = [this](int dip) { return appearance.px(dip); };
    const int top = px(ui::space::xs), margin = px(ui::space::sm);
    const int row = px(ui::metrics::toolbarRow), side = px(ui::metrics::toolbarButton);
    ui::place(button(open), {margin, top, margin + side, top + side});
    ui::place(button(save), {margin + side, top, margin + 2 * side, top + side});
    ui::place(button(settings), {r.right - margin - side, top, r.right - margin, top + side});
    const auto item = [this](Command id) { return ui::ToolbarLayout::Button{button(id), width(id)}; };
    toolbar.place({margin + 2 * side + top, top, r.right - margin - side - top, top + side},
                  {{item(insertLine), item(insertTriangle), item(insertSquare), item(insertCircle)},
                   {item(transform), item(roundCorners), item(mergeSelection)}, {item(selectFill), item(selectStroke)},
                   {item(setGuides)}, {item(copyJson)}},
                  margin, r.right - margin);
    toolbarHeight = static_cast<int>(toolbar.rows()) * row;
    const LONG statusTop = std::max<LONG>(toolbarHeight, r.bottom - row);
    const LONG statusRight = r.right - margin - 2 * side - px(width(zoomResetButton));
    ui::place(canvas, {0, toolbarHeight, r.right, statusTop});
    ui::place(status, {margin, statusTop + 1, statusRight - margin, r.bottom - 1});
    const LONG controlsTop = statusTop + (row - side) / 2;
    const auto zoomRect = [&](LONG left, int width) { return RECT{left, controlsTop, left + width, controlsTop + side}; };
    ui::place(button(zoomOutButton), zoomRect(statusRight, side));
    ui::place(button(zoomResetButton), zoomRect(statusRight + side, px(width(zoomResetButton))));
    ui::place(button(zoomInButton), zoomRect(r.right - margin - side, side));
    InvalidateRect(hwnd, nullptr, FALSE);
    InvalidateRect(canvas, nullptr, FALSE);
}

void Window::update(const wchar_t* notice) {
    const auto filename = docPath.empty() ? std::wstring(L"제목 없음") : docPath.filename().wstring();
    SetWindowTextW(hwnd, (filename + (revision != savedRevision ? L" *" : L"") + L" — FW3 Design").c_str());
    const auto kind = selected >= 0 ? std::optional{doc.shapes[selected].kind} : std::nullopt;
    ui::set_tool_button_enabled(button(transform), additional.empty() && kind &&
                               *kind != Kind::line && *kind != Kind::compound);
    ui::set_tool_button_enabled(button(roundCorners), additional.empty() && kind && design::is_polygon(*kind));
    ui::set_tool_button_enabled(button(setGuides), additional.empty() && (doc.guides || kind == Kind::quadrilateral));
    ui::set_tool_button_enabled(button(selectFill), additional.empty() && kind && kind != Kind::line);
    ui::set_tool_button_enabled(button(selectStroke), additional.empty() && kind.has_value());
    ui::set_tool_button_enabled(button(mergeSelection), !additional.empty() &&
                               design::can_merge(doc.shapes[selected]) && std::ranges::all_of(additional, [&](int index) {
                                   return design::can_merge(doc.shapes[index]);
                               }));
    ui::set_tool_button_enabled(button(zoomOutButton), zoom > minZoom);
    ui::set_tool_button_enabled(button(zoomInButton), zoom < maxZoom);
    SetWindowTextW(button(zoomResetButton), (std::to_wstring(std::lround(zoom * 100)) + L"%").c_str());
    if (notice) {
        SetWindowTextW(status, notice);
    } else {
        std::wstring line = L"도형 " + std::to_wstring(doc.shapes.size());
        if (doc.guides) {
            line += L"   ·   가로선 " + std::to_wstring(doc.guides->horizontalGap);
            line += L"   /   세로선 " + std::to_wstring(doc.guides->verticalGap);
        }
        if (!additional.empty()) line += L"   ·   " + std::to_wstring(additional.size() + 1) + L"개 선택";
        else if (kind) line += L"   ·   Ctrl+클릭: 다중 선택   /   Ctrl+드래그: 복제";
        SetWindowTextW(status, line.c_str());
    }
    InvalidateRect(canvas, nullptr, FALSE);
}

void Window::remember(Edit before, int selectionBefore, std::span<const int> additionalBefore) {
    constexpr std::size_t historyLimit = 128;
    history.push_back({std::move(before), selectionBefore,
                       {additionalBefore.begin(), additionalBefore.end()}, revision});
    if (history.size() > historyLimit) history.pop_front();
    revision = ++nextRevision;
}

void Window::undo_edit() {
    if (history.empty()) return;
    auto entry = std::move(history.back());
    history.pop_back();
    if (const auto* step = std::get_if<ShapeUndo>(&entry.before)) {
        auto where = doc.shapes.begin() + step->index;
        switch (step->action) {
        case ShapeAction::inserted: doc.shapes.erase(where); break;
        case ShapeAction::removed: doc.shapes.insert(where, step->shape); break;
        case ShapeAction::edited: *where = step->shape; break;
        }
    } else if (const auto* guides = std::get_if<std::optional<design::Guides>>(&entry.before)) {
        doc.guides = *guides;
    } else if (auto* batch = std::get_if<BatchUndo>(&entry.before)) {
        if (batch->merged >= 0) doc.shapes.erase(doc.shapes.begin() + batch->merged);
        for (auto& [index, shape] : batch->removed)
            doc.shapes.insert(doc.shapes.begin() + index, std::move(shape));
    } else {
        doc.coordinates = std::get<CoordinateMode>(entry.before);
    }
    revision = entry.revision;
    selected = entry.selection;
    additional = std::move(entry.additional);
    hovered = -1;
    update();
}

void Window::reset_view() {
    selected = -1;
    additional.clear();
    hovered = -1;
    offset = {};
    zoom = 1.0;
    history.clear();
    revision = savedRevision = nextRevision = 0;
    horizontalGap = doc.guides ? doc.guides->horizontalGap : 24;
    verticalGap = doc.guides ? doc.guides->verticalGap : 32;
    update();
}

void Window::insert(Kind kind) {
    if (doc.shapes.size() >= design::maxShapes) return;
    RECT r{};
    GetClientRect(canvas, &r);
    const double width = r.right / view_scale(), height = r.bottom / view_scale();
    const double stagger = static_cast<double>(doc.shapes.size() % 6) * 19;
    const Point p{std::max(20.0, width / 2 - 83 + stagger) - offset.x,
                  std::max(20.0, height / 2 - 83 + stagger) - offset.y};
    auto shape = design::make_shape(kind, p);
    if (!design::valid(shape)) return;
    remember(ShapeUndo{ShapeAction::inserted, static_cast<int>(doc.shapes.size()), {}}, selected, additional);
    doc.shapes.push_back(shape);
    selected = static_cast<int>(doc.shapes.size()) - 1;
    additional.clear();
    SetFocus(canvas);
    update();
}

void Window::resize_selection(Command action) {
    if (selected < 0 || !additional.empty()) return;
    auto& shape = doc.shapes[selected];
    const auto before = shape;
    if (design::resize(shape, action == taller || action == shorter, action == taller || action == wider ? 1 : -1)) {
        remember(ShapeUndo{ShapeAction::edited, selected, before}, selected);
        update();
    }
}

void Window::convert(Command action) {
    if (selected < 0) return;
    auto& s = doc.shapes[selected];
    const auto b = design::bounds(s);
    const auto width = std::max(2.0, b.right - b.left), height = std::max(2.0, b.bottom - b.top);
    Shape result = s;
    if (action == resetShape) {
        result = design::make_shape(s.kind, {b.left, b.top}, width);
        result.radius = s.radius;
        result.fillColor = s.fillColor;
        result.strokeColor = s.strokeColor;
    } else if (action == rightTriangle && s.kind == Kind::triangle) {
        result.points = {Point{b.left, b.top}, Point{b.left + width, b.top + height}, Point{b.left, b.top + height}};
    } else if (action == rectangle && s.kind == Kind::quadrilateral) {
        const auto h = std::abs(width - height) < 1 ? height * .62 : height;
        result.points = {Point{b.left, b.top}, Point{b.left + width, b.top},
                         Point{b.left + width, b.top + h}, Point{b.left, b.top + h}};
    }
    if (!design::valid(result) || result.points == s.points) return;
    remember(ShapeUndo{ShapeAction::edited, selected, s}, selected);
    s = result;
    update();
}

void Window::choose_transform() {
    if (selected < 0) return;
    const auto kind = doc.shapes[selected].kind;
    if (kind == Kind::line || kind == Kind::compound) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (kind == Kind::triangle) AppendMenuW(menu, MF_STRING, rightTriangle, L"직삼각형으로");
    if (kind == Kind::quadrilateral) AppendMenuW(menu, MF_STRING, rectangle, L"직사각형으로");
    const wchar_t* reset = kind == Kind::triangle ? L"정삼각형으로" : kind == Kind::quadrilateral ? L"정사각형으로" : L"원으로";
    AppendMenuW(menu, MF_STRING, resetShape, reset);
    RECT r{};
    GetWindowRect(button(transform), &r);
    const auto action = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD | TPM_LEFTALIGN, r.left, r.bottom, hwnd, {}, button(transform));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::choose_settings() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, newDoc, L"새 문서\tCtrl+N");
    AppendMenuW(menu, MF_STRING, saveAs, L"다른 이름으로 저장\tCtrl+Shift+S");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, absoluteCoordinates, L"JSON 절대 좌표 (DIP)");
    AppendMenuW(menu, MF_STRING, normalizedCoordinates, L"JSON 비율 좌표 (0~1)");
    CheckMenuRadioItem(menu, absoluteCoordinates, normalizedCoordinates,
                       doc.coordinates == CoordinateMode::absolute ? absoluteCoordinates : normalizedCoordinates,
                       MF_BYCOMMAND);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (guideVisibility.horizontal ? MF_CHECKED : 0), toggleHorizontalGuides, L"가로 가이드 표시\tZ");
    AppendMenuW(menu, MF_STRING | (guideVisibility.vertical ? MF_CHECKED : 0), toggleVerticalGuides, L"세로 가이드 표시\tX");
    if (const auto palette = CreatePopupMenu()) {
        for (std::size_t i = 0; i < std::size(multiSwatches); ++i)
            AppendMenuW(palette, MF_STRING, multiSwatches[i].command, multiNames[i]);
        CheckMenuRadioItem(palette, multiLime, multiPink, multiSwatches[multiSelectionColor].command, MF_BYCOMMAND);
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(palette), L"다중 선택 강조색"))
            DestroyMenu(palette);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (theme == ui::Theme::light ? MF_CHECKED : 0), light, L"밝은 테마");
    AppendMenuW(menu, MF_STRING | (theme == ui::Theme::dark ? MF_CHECKED : 0), dark, L"어두운 테마");
    RECT r{};
    GetWindowRect(button(settings), &r);
    const auto action = ui::track_popup_menu_swatches(appearance, menu, TPM_RETURNCMD | TPM_RIGHTALIGN,
                                                      r.right, r.bottom, hwnd, multiSwatches, button(settings));
    DestroyMenu(menu);
    if (action) command(static_cast<Command>(action));
}

void Window::options(bool guide) {
    Shape* shape = selected < 0 ? nullptr : &doc.shapes[selected];
    if (!guide && (!shape || !design::is_polygon(shape->kind))) return;
    Options input{ui::DialogAppearance(theme, IDC_ERROR), guide, shape && shape->kind == Kind::quadrilateral,
                  doc.guides.has_value(), guide ? horizontalGap : shape->radius, verticalGap};
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(guide ? IDD_GUIDES : IDD_ROUND), hwnd,
                                        options_proc, reinterpret_cast<LPARAM>(&input));
    const auto oldGuides = doc.guides;
    if (result == IDC_CLEAR) {
        doc.guides.reset();
    } else if (result == IDOK) {
        if (guide) {
            if (!shape || !design::set_guides(doc, *shape, input.first, input.second)) {
                update(L"가이드의 기준 사각형은 너비와 높이가 각각 2 DIP 이상이어야 합니다.");
                return;
            }
            horizontalGap = input.first;
            verticalGap = input.second;
        } else {
            if (shape->radius == input.first) return;
            remember(ShapeUndo{ShapeAction::edited, selected, *shape}, selected);
            shape->radius = input.first;
        }
    } else {
        return;
    }
    if (guide) remember(oldGuides, selected);
    update();
}

void Window::choose_color(bool fill) {
    if (selected < 0) return;
    auto& shape = doc.shapes[selected];
    if (fill && shape.kind == Kind::line) return;
    auto& current = fill ? shape.fillColor : shape.strokeColor;
    const auto ink = appearance.colors().text;
    const auto fallback = 0xff000000u | (static_cast<unsigned>(GetRValue(ink)) << 16) |
        (static_cast<unsigned>(GetGValue(ink)) << 8) | GetBValue(ink);
    ColorOptions options{ui::DialogAppearance(theme), {}, fill ? L"채우기 색" : L"외곽선 색",
                         current.value_or(fallback), {}};
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_COLOR), hwnd, color_proc,
                        reinterpret_cast<LPARAM>(&options)) != IDOK || options.result == current) return;
    remember(ShapeUndo{ShapeAction::edited, selected, shape}, selected);
    current = options.result;
    update();
}

bool Window::copy_selection() {
    if (selected < 0) return false;
    Document fragment;
    fragment.coordinates = doc.coordinates;
    if (!additional.empty()) {
        update(L"복사하거나 잘라낼 도형 하나를 선택하세요.");
        return false;
    }
    fragment.shapes.push_back(doc.shapes[selected]);
    const bool copied = ui::copy_text(hwnd, winrt::to_hstring(design::json(fragment)));
    if (!copied) update(L"클립보드를 사용할 수 없습니다.");
    return copied;
}

void Window::paste_selection() {
    if (doc.shapes.size() >= design::maxShapes) return;
    if (!OpenClipboard(hwnd)) {
        update(L"클립보드를 사용할 수 없습니다.");
        return;
    }
    std::wstring clipboard;
    const auto data = GetClipboardData(CF_UNICODETEXT);
    if (data && GlobalSize(data) <= 4 * 1024 * 1024 * sizeof(wchar_t)) {
        const auto text = static_cast<const wchar_t*>(GlobalLock(data));
        if (text) {
            const auto end = text + GlobalSize(data) / sizeof(wchar_t);
            const auto terminator = std::find(text, end, L'\0');
            if (terminator != end) clipboard.assign(text, terminator);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    if (clipboard.empty()) return;
    Document fragment;
    std::istringstream in(winrt::to_string(clipboard));
    if (!design::read(in, fragment) || fragment.shapes.size() != 1) {
        update(L"클립보드에 붙여넣을 FW3 Design 도형이 없습니다.");
        return;
    }
    auto shape = fragment.shapes.front();
    design::move(shape, {16, 16});
    if (!design::valid(shape)) shape = fragment.shapes.front();
    remember(ShapeUndo{ShapeAction::inserted, static_cast<int>(doc.shapes.size()), {}}, selected, additional);
    doc.shapes.push_back(shape);
    selected = static_cast<int>(doc.shapes.size()) - 1;
    additional.clear();
    SetFocus(canvas);
    update();
}

void Window::remove_selection() {
    if (selected < 0) return;
    if (additional.empty()) {
        remember(ShapeUndo{ShapeAction::removed, selected, doc.shapes[selected]}, selected);
        doc.shapes.erase(doc.shapes.begin() + selected);
    } else {
        const auto indices = selection_indices();
        BatchUndo previous;
        for (const int index : indices) previous.removed.emplace_back(index, doc.shapes[index]);
        remember(std::move(previous), selected, additional);
        for (auto i = indices.rbegin(); i != indices.rend(); ++i) doc.shapes.erase(doc.shapes.begin() + *i);
    }
    selected = -1;
    additional.clear();
    hovered = -1;
    update();
}

std::vector<int> Window::selection_indices() const {
    auto indices = additional;
    if (selected >= 0) indices.push_back(selected);
    std::ranges::sort(indices);
    return indices;
}

void Window::toggle_selection(int index) {
    if (index == selected) {
        selected = additional.empty() ? -1 : additional.back();
        if (!additional.empty()) additional.pop_back();
    } else if (const auto old = std::ranges::find(additional, index); old != additional.end()) {
        additional.erase(old);
    } else {
        if (selected >= 0) additional.push_back(selected);
        selected = index;
    }
}

void Window::merge_selected() {
    const auto indices = selection_indices();
    if (indices.size() < 2) return;
    BatchUndo previous;
    for (const int index : indices) previous.removed.emplace_back(index, doc.shapes[index]);
    previous.merged = indices.back() - static_cast<int>(indices.size()) + 1;
    switch (design::merge_shapes(doc, indices)) {
    case design::MergeResult::unsupported:
        update(L"삼각형, 사각형, 이미 합친 도형을 선택하세요.");
        return;
    case design::MergeResult::disconnected:
        update(L"선택한 도형이 모두 맞닿은 꼭짓점을 통해 이어져야 합니다.");
        return;
    case design::MergeResult::geometryError:
        update(L"선택한 도형의 외곽선을 만들 수 없습니다.");
        return;
    case design::MergeResult::success: break;
    }
    const int merged = previous.merged;
    remember(std::move(previous), selected, additional);
    selected = merged;
    additional.clear();
    hovered = -1;
    SetFocus(canvas);
    update(L"선택한 도형을 하나로 합쳤습니다.");
}

bool Window::confirm_changes() {
    if (revision == savedRevision) return true;
    const auto answer = MessageBoxW(hwnd, L"현재 디자인의 변경 내용을 저장할까요?", L"FW3 Design",
                                    MB_YESNOCANCEL | MB_ICONQUESTION);
    return answer == IDNO || (answer == IDYES && save_file(false));
}

void Window::open_file(const fs::path& path) {
    Document loaded;
    if (!design::load(path, loaded)) {
        ui::show_save_error(hwnd, L"FW3 Design JSON 파일을 열 수 없습니다.");
        return;
    }
    doc = std::move(loaded);
    docPath = path;
    reset_view();
}

void Window::choose_file() {
    if (!confirm_changes()) return;
    winrt::com_ptr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.put())))) return;
    dialog->SetFileTypes(ARRAYSIZE(files), files);
    dialog->SetOptions(FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST);
    if (FAILED(dialog->Show(hwnd))) return;
    winrt::com_ptr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.put()))) return;
    PWSTR path = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        const fs::path file(path);
        CoTaskMemFree(path);
        open_file(file);
    }
}

bool Window::save_file(bool as) {
    auto path = docPath;
    if (as || path.empty()) {
        ui::SaveSelection selection;
        const ui::SaveDialogConfig config{saveFormats, nullptr};
        const auto folder = path.empty() ? fs::path{} : path.parent_path();
        const auto filename = path.empty() ? std::wstring(L"디자인") : path.stem().wstring();
        const auto result = ui::choose_save_file(hwnd, config, folder, filename.c_str(), selection);
        if (result == S_FALSE) return false;
        if (FAILED(result)) {
            ui::show_save_error(hwnd, L"저장할 파일을 선택할 수 없습니다.");
            return false;
        }
        path = selection.path;
    }
    if (!design::save(path, doc)) {
        ui::show_save_error(hwnd, L"디자인 파일을 저장할 수 없습니다.");
        return false;
    }
    docPath = std::move(path);
    savedRevision = revision;
    update(L"JSON 파일을 저장했습니다.");
    return true;
}

void Window::command(Command action) {
    if (action == toggleHorizontalGuides || action == toggleVerticalGuides) {
        const bool horizontal = action == toggleHorizontalGuides;
        auto& visible = horizontal ? guideVisibility.horizontal : guideVisibility.vertical;
        visible = !visible;
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"View", horizontal ? L"HorizontalGuides" : L"VerticalGuides",
                                       visible ? L"1" : L"0", (settingsFolder / L"settings.ini").c_str());
        update(horizontal ? (visible ? L"가로 가이드 표시" : L"가로 가이드 숨김")
                          : (visible ? L"세로 가이드 표시" : L"세로 가이드 숨김"));
        return;
    }
    if (drag != Drag::none) end_drag(false);
    switch (action) {
    case open: choose_file(); break;
    case save: case saveAs: (void)save_file(action == saveAs); break;
    case insertLine: case insertTriangle: case insertSquare: case insertCircle:
        insert(static_cast<Kind>(action - insertLine)); break;
    case transform: choose_transform(); break;
    case rightTriangle: case rectangle: case resetShape: convert(action); break;
    case roundCorners: options(false); break;
    case setGuides: options(true); break;
    case mergeSelection: merge_selected(); break;
    case selectFill: case selectStroke: choose_color(action == selectFill); break;
    case copyJson: {
        const auto copied = ui::copy_text(hwnd, winrt::to_hstring(design::json(doc)));
        update(copied ? L"디자인 JSON을 클립보드에 복사했습니다." : L"클립보드를 사용할 수 없습니다.");
        break;
    }
    case settings: choose_settings(); break;
    case multiLime: case multiCyan: case multiYellow: case multiPink:
        multiSelectionColor = static_cast<unsigned>(action - multiLime);
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"View", L"MultiSelectionColor", std::to_wstring(multiSelectionColor).c_str(),
                                       (settingsFolder / L"settings.ini").c_str());
        update();
        break;
    case absoluteCoordinates: case normalizedCoordinates: {
        const auto mode = action == absoluteCoordinates ? CoordinateMode::absolute : CoordinateMode::normalized;
        if (mode != doc.coordinates) {
            remember(doc.coordinates, selected, additional);
            doc.coordinates = mode;
            update(mode == CoordinateMode::normalized ? L"JSON 좌표: 비율 (0~1)" : L"JSON 좌표: 절대 (DIP)");
        }
        break;
    }
    case light: case dark:
        theme = action == dark ? ui::Theme::dark : ui::Theme::light;
        if (!settingsFolder.empty())
            WritePrivateProfileStringW(L"Window", L"Dark", action == dark ? L"1" : L"0", (settingsFolder / L"settings.ini").c_str());
        apply_theme(appearance.dpi());
        break;
    case erase: remove_selection(); break;
    case copyShape: (void)copy_selection(); break;
    case cutShape: if (copy_selection()) remove_selection(); break;
    case pasteShape: paste_selection(); break;
    case undo: undo_edit(); break;
    case taller: case shorter: case narrower: case wider: resize_selection(action); break;
    case zoomOutButton: case zoomResetButton: case zoomInButton: {
        RECT area{};
        GetClientRect(canvas, &area);
        const double factor = action == zoomResetButton ? 1.0
                            : action == zoomOutButton ? zoom / wheelZoom : zoom * wheelZoom;
        zoom_to(factor, {area.right / 2, area.bottom / 2});
        break;
    }
    case newDoc:
        if (confirm_changes()) {
            doc = {};
            docPath.clear();
            reset_view();
        }
        break;
    default: break;
    }
}

double Window::view_scale() const { return appearance.dpi() * zoom / ui::baseDpi; }

Point Window::at(LPARAM lp) const {
    const double scale = view_scale();
    return {GET_X_LPARAM(lp) / scale - offset.x, GET_Y_LPARAM(lp) / scale - offset.y};
}

void Window::wheel(WPARAM wp, LPARAM lp) {
    if (drag != Drag::none) return;
    POINT pivot{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    ScreenToClient(canvas, &pivot);
    RECT area{};
    GetClientRect(canvas, &area);
    if (!PtInRect(&area, pivot)) return;
    const double steps = static_cast<double>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
    zoom_to(zoom * std::pow(wheelZoom, steps), pivot);
}

void Window::zoom_to(double factor, POINT pivot) {
    const double next = std::clamp(factor, minZoom, maxZoom);
    if (next == zoom) return;
    const double before = view_scale();
    zoom = next;
    const double after = view_scale();
    offset.x += pivot.x / after - pivot.x / before;
    offset.y += pivot.y / after - pivot.y / before;
    update();
}

void Window::invalidate_shape(const Shape& shape) const {
    const auto b = design::bounds(shape);
    const auto scale = view_scale();
    const int bleed = appearance.px(10);
    const RECT rect{static_cast<LONG>(std::floor((b.left + offset.x) * scale)) - bleed,
                    static_cast<LONG>(std::floor((b.top + offset.y) * scale)) - bleed,
                    static_cast<LONG>(std::ceil((b.right + offset.x) * scale)) + bleed,
                    static_cast<LONG>(std::ceil((b.bottom + offset.y) * scale)) + bleed};
    InvalidateRect(canvas, &rect, FALSE);
}

int Window::hit_at(Point point, int ignored, bool insideOnly) const {
    for (int i = static_cast<int>(doc.shapes.size()) - 1; i >= 0; --i)
        if (i != ignored && design::hit_shape(doc.shapes[i], point, zoom, insideOnly)) return i;
    return -1;
}

int Window::hit_handle(const Shape& shape, Point point) const {
    for (int i = 0; i < design::anchor_count(shape.kind); ++i) {
        const auto p = design::anchor(shape, i);
        if (std::abs(p.x - point.x) <= 6 / zoom && std::abs(p.y - point.y) <= 6 / zoom) return i;
    }
    return -1;
}

void Window::set_hover(int index) {
    if (index == hovered) return;
    if (hovered >= 0) invalidate_shape(doc.shapes[hovered]);
    hovered = index;
    if (hovered >= 0) invalidate_shape(doc.shapes[hovered]);
}

void Window::hover_at(LPARAM lp) {
    RECT area{};
    GetClientRect(canvas, &area);
    if (drag == Drag::pan || !PtInRect(&area, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) {
        set_hover(-1);
        return;
    }
    if (!trackingMouse) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, canvas, 0};
        trackingMouse = TrackMouseEvent(&tracking) != FALSE;
    }
    set_hover(hit_at(at(lp), drag == Drag::none ? -1 : selected, true));
}

void Window::begin_drag(LPARAM lp, bool pan, WPARAM keys) {
    if (drag != Drag::none) return;
    SetFocus(canvas);
    start = at(lp);
    if (pan) {
        drag = Drag::pan;
        panOrigin = offset;
        SetCapture(canvas);
        return;
    }
    handle = selected < 0 ? -1 : hit_handle(doc.shapes[selected], start);
    const bool duplicate = (keys & MK_CONTROL) != 0;
    const int hit = handle >= 0 ? selected : hit_at(start);
    if (duplicate) {
        if (hit < 0) return;
        copySource = hit;
        copyMoved = false;
        preCopySelection = selected;
        preCopyAdditional = additional;
    } else {
        selected = hit;
        additional.clear();
        update();
        if (selected < 0) return;
    }
    original = doc.shapes[hit];
    drag = handle >= 0 && !duplicate && !(keys & MK_SHIFT) ? Drag::handle : Drag::shape;
    dragAxis = design::DragAxis::free;
    if (drag == Drag::handle && GetKeyState(VK_MENU) < 0) {
        dragAxis = original.kind != Kind::ellipse ? design::DragAxis::undecided
                 : handle % 2 == 0 ? design::DragAxis::horizontal : design::DragAxis::vertical;
    }
    if (handle < 0) {
        double nearest = HUGE_VAL;
        for (int i = 0; i < design::anchor_count(original.kind); ++i) {
            const auto a = design::anchor(original, i);
            const double distance = std::hypot(a.x - start.x, a.y - start.y);
            if (distance < nearest) {
                nearest = distance;
                handle = i;
            }
        }
    }
    SetCapture(canvas);
}

void Window::move_drag(LPARAM lp) {
    if (drag == Drag::none) return;
    const auto point = at(lp);
    if (drag == Drag::pan) {
        offset.x = std::clamp(offset.x + point.x - start.x, -1000000.0, 1000000.0);
        offset.y = std::clamp(offset.y + point.y - start.y, -1000000.0, 1000000.0);
        InvalidateRect(canvas, nullptr, FALSE);
    } else {
        if (copySource >= 0 && !copyMoved) {
            if (std::hypot(point.x - start.x, point.y - start.y) * zoom < 4) return;
            copyMoved = true;
            if (doc.shapes.size() >= design::maxShapes) {
                end_drag(true);
                update(L"도형을 더 추가할 수 없습니다.");
                return;
            }
            selected = copySource;
            additional.clear();
            update();
        }
        const auto delta = design::constrain_drag({point.x - start.x, point.y - start.y}, dragAxis);
        const auto a = design::anchor(original, handle);
        const Point target{a.x + delta.x, a.y + delta.y};
        const auto internal = hovered >= 0 ? std::optional{design::bounds(doc.shapes[hovered])} : std::nullopt;
        const bool canSnap = (doc.guides || internal) && (delta.x || delta.y);
        auto next = original;
        std::optional<Point> nextSnap;
        const auto closer = [](Point from, Point first, Point second) {
            return std::hypot(first.x - from.x, first.y - from.y) <= std::hypot(second.x - from.x, second.y - from.y);
        };
        if (drag == Drag::handle) {
            design::move_handle(next, handle, target);
            const auto free = next;
            const auto p = design::anchor(free, handle);
            if (canSnap) nextSnap = design::snap_handle(next, handle, doc.guides, dragAxis, 10 / zoom, internal);
            if ((delta.x || delta.y) && original.kind != Kind::ellipse && original.kind != Kind::compound) {
                const auto vertex = design::snap_to_vertex(doc.shapes, selected, p, dragAxis, 10 / zoom);
                const auto guided = design::anchor(next, handle);
                if (vertex && (guided == p || closer(p, *vertex, guided))) {
                    next = free;
                    design::move_handle(next, handle, *vertex);
                    nextSnap = vertex;
                }
            }
        } else {
            if (canSnap) nextSnap = design::snap_to_guides(doc.guides, internal, target, dragAxis, 10 / zoom);
            if (delta.x || delta.y) {
                const auto vertex = design::snap_to_vertex(doc.shapes, selected, target, dragAxis, 10 / zoom);
                if (vertex && (!nextSnap || closer(target, *vertex, *nextSnap))) nextSnap = vertex;
            }
            const auto destination = nextSnap.value_or(target);
            design::move(next, {destination.x - a.x, destination.y - a.y});
        }
        auto& current = doc.shapes[selected];
        if (!design::valid(next)) {
            next = current;
            nextSnap.reset();
        }
        if (copySource >= 0 && selected == copySource && next.points != original.points) {
            invalidate_shape(current);
            doc.shapes.push_back(next);
            selected = static_cast<int>(doc.shapes.size()) - 1;
            snapped = nextSnap;
            invalidate_shape(next);
        } else if (next.points != current.points || snapped != nextSnap) {
            invalidate_shape(current);
            current = next;
            snapped = nextSnap;
            invalidate_shape(current);
        }
    }
}

void Window::end_drag(bool cancel) {
    if (drag == Drag::none) return;
    if (drag == Drag::pan) {
        if (cancel) offset = panOrigin;
    } else if (copySource >= 0) {
        if (!copyMoved) {
            if (!cancel) toggle_selection(copySource);
        } else if (selected != copySource && selected >= 0) {
            if (cancel || doc.shapes[selected].points == original.points) {
                if (hovered == selected) hovered = -1;
                doc.shapes.pop_back();
                selected = preCopySelection;
                additional = std::move(preCopyAdditional);
            } else {
                remember(ShapeUndo{ShapeAction::inserted, selected, {}}, preCopySelection, preCopyAdditional);
            }
        } else {
            selected = preCopySelection;
            additional = std::move(preCopyAdditional);
        }
        copySource = -1;
        preCopyAdditional.clear();
    } else if (cancel) {
        doc.shapes[selected] = original;
    } else if (doc.shapes[selected].points != original.points) {
        remember(ShapeUndo{ShapeAction::edited, selected, original}, selected);
    }
    drag = Drag::none;
    snapped.reset();
    if (GetCapture() == canvas) ReleaseCapture();
    update();
}

LRESULT Window::window_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: controls(); return 0;
    case WM_SIZE: case ui::toolbar_rows_changed: layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto& info = *reinterpret_cast<MINMAXINFO*>(lp);
        const auto dpi = GetDpiForWindow(hwnd);
        info.ptMinTrackSize = {ui::scale(390, dpi), ui::scale(270, dpi)};
        return 0;
    }
    case WM_DPICHANGED:
        apply_theme(HIWORD(wp));
        ui::apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp));
        return 0;
    case WM_SETTINGCHANGE: case WM_THEMECHANGED:
        apply_theme(GetDpiForWindow(hwnd));
        return 0;
    case WM_COMMAND:
        if (!HIWORD(wp) || HIWORD(wp) == 1) command(static_cast<Command>(LOWORD(wp)));
        return 0;
    case WM_MOUSEWHEEL: wheel(wp, lp); return 0;
    case WM_DRAWITEM:
        if (ui::draw_button(appearance, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), appearance.colors().muted);
        SetBkColor(reinterpret_cast<HDC>(wp), appearance.colors().surface);
        return reinterpret_cast<LRESULT>(appearance.surface_brush());
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT p{};
        const auto dc = BeginPaint(hwnd, &p);
        RECT r{};
        GetClientRect(hwnd, &r);
        ui::paint_toolbar(dc, {0, 0, r.right, toolbarHeight}, appearance, {});
        toolbar.paint(dc);
        ui::paint_toolbar(dc, {0, r.bottom - appearance.px(ui::metrics::toolbarRow), r.right, r.bottom},
                          appearance, {}, true);
        EndPaint(hwnd, &p);
        return 0;
    }
    case WM_CLOSE:
        end_drag(false);
        if (confirm_changes()) DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Window::canvas_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT p{};
        const HDC dc = BeginPaint(canvas, &p);
        RECT area{};
        GetClientRect(canvas, &area);
        HDC bufferDc = nullptr;
        const auto buffer = BeginBufferedPaint(dc, &p.rcPaint, BPBF_TOPDOWNDIB, nullptr, &bufferDc);
        design::paint_canvas(buffer ? bufferDc : dc, area, p.rcPaint, appearance, doc, selected,
                             hovered, offset, zoom, snapped, additional, guideVisibility,
                             multiSwatches[multiSelectionColor].argb);
        if (buffer) EndBufferedPaint(buffer, TRUE);
        EndPaint(canvas, &p);
        return 0;
    }
    case WM_LBUTTONDOWN: begin_drag(lp, false, wp); return 0;
    case WM_MBUTTONDOWN: begin_drag(lp, true); return 0;
    case WM_MOUSEWHEEL: wheel(wp, lp); return 0;
    case WM_MOUSEMOVE: hover_at(lp); move_drag(lp); return 0;
    case WM_MOUSELEAVE: trackingMouse = false; set_hover(-1); return 0;
    case WM_LBUTTONUP: case WM_MBUTTONUP:
        if ((msg == WM_MBUTTONUP && drag == Drag::pan) ||
            (msg == WM_LBUTTONUP && (drag == Drag::shape || drag == Drag::handle))) {
            hover_at(lp);
            move_drag(lp);
            end_drag(false);
            hover_at(lp);
        }
        return 0;
    case WM_CAPTURECHANGED: end_drag(false); return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && drag != Drag::none) { end_drag(true); return 0; }
        break;
    }
    return DefWindowProcW(canvas, msg, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&common);
    BufferedPaintInit();
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR graphics = 0;
    if (Gdiplus::GdiplusStartup(&graphics, &startup, nullptr) != Gdiplus::Ok) {
        BufferedPaintUnInit();
        winrt::uninit_apartment();
        return 1;
    }
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    const fs::path initial = args && count > 1 ? fs::path(args[1]) : fs::path{};
    LocalFree(args);
    int exit = 1;
    {
        Window window(instance);
        if (window.create(show, initial)) {
            ACCEL shortcuts[]{{FVIRTKEY | FCONTROL, 'N', newDoc}, {FVIRTKEY | FCONTROL, 'O', open},
                {FVIRTKEY | FCONTROL, 'S', save}, {FVIRTKEY | FCONTROL | FSHIFT, 'S', saveAs},
                {FVIRTKEY | FCONTROL | FSHIFT, 'C', copyJson}, {FVIRTKEY | FCONTROL, 'C', copyShape},
                {FVIRTKEY | FCONTROL, 'X', cutShape}, {FVIRTKEY | FCONTROL, 'V', pasteShape},
                {FVIRTKEY | FCONTROL, 'Z', undo}, {FVIRTKEY, VK_DELETE, erase},
                {FVIRTKEY | FCONTROL, 'G', mergeSelection},
                {FVIRTKEY, 'Z', toggleHorizontalGuides}, {FVIRTKEY, 'X', toggleVerticalGuides},
                {FVIRTKEY | FSHIFT, VK_UP, taller}, {FVIRTKEY | FSHIFT, VK_DOWN, shorter},
                {FVIRTKEY | FSHIFT, VK_LEFT, narrower}, {FVIRTKEY | FSHIFT, VK_RIGHT, wider}};
            const auto accel = CreateAcceleratorTableW(shortcuts, ARRAYSIZE(shortcuts));
            MSG msg{};
            BOOL result;
            while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
                if (TranslateAcceleratorW(window.hwnd, accel, &msg)) continue;
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB && IsDialogMessageW(window.hwnd, &msg)) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            DestroyAcceleratorTable(accel);
            exit = result < 0 ? 1 : static_cast<int>(msg.wParam);
        }
    }
    Gdiplus::GdiplusShutdown(graphics);
    BufferedPaintUnInit();
    winrt::uninit_apartment();
    return exit;
}
