#pragma once

#include "Fw3ToolIcon.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <array>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace fw3::ui {

[[nodiscard]] bool confirm_recycle(HWND owner, const wchar_t* name);

inline constexpr UINT baseDpi = 96;

namespace space {
inline constexpr int xs = 4;
inline constexpr int sm = 8;
inline constexpr int md = 12;
inline constexpr int lg = 16;
inline constexpr int xl = 24;
inline constexpr int page = 32;
inline constexpr int control = 32;
}

namespace metrics {
inline constexpr int captionText = 12;
inline constexpr int bodyText = 12;
inline constexpr int titleText = 18;
inline constexpr int commandIcon = 16;
inline constexpr int fileIcon = 16;
inline constexpr int detailsRow = 28;
inline constexpr int detailsHeader = 26;
inline constexpr int dialogActionWidth = 76;
inline constexpr int dialogActionHeight = 28;
inline constexpr int navigationRow = 32;
inline constexpr int treeRow = 18;
inline constexpr int toolbarButton = 28;
inline constexpr int toolbarRow = 36;
inline constexpr int activeBarHeight = 2;
inline constexpr int activeBarGap = 3;
inline constexpr int toolbarFieldResizeGrip = 12;
inline constexpr int paneDivider = 6;
inline constexpr int compactToolbarControl = 24;
inline constexpr int verticalScrollbarWidth = 12;
inline constexpr int horizontalScrollbarHeight = 16;
inline constexpr int controlCorner = 5;
inline constexpr int floatingToolbarHeader = 30;
inline constexpr int floatingToolbarGap = 3;
}

enum class Theme { light, dark };
enum class Type { caption, body, strong, title, smallCaption, fineCaption };
enum class Button { secondary, primary };
enum class ButtonIconPlacement { centered, leading };
enum class ToolLabel { besideIcon, iconOnly, menu, toggle, segment, iconMenu, colorSegment, colorMenu, outlined, colorChip, colorIcon, gridCell, navigation, outlinedIcon, flatOutlined };
enum class Status { normal, positive, error };

struct Palette {
    COLORREF canvas, surface, subtle, text, muted, line, border;
    COLORREF accent, accentHover, accentPressed, onAccent, focus;
    COLORREF hover, pressed, disabledText, positive, error, filterBand;
};

// Call before creating any HWND when the application has no DPI manifest.
[[nodiscard]] bool enable_per_monitor_dpi() noexcept;
[[nodiscard]] constexpr int scale(int dip, UINT dpi) noexcept {
    const auto product = static_cast<long long>(dip) * dpi;
    return static_cast<int>((product + (product < 0 ? -48 : 48)) / baseDpi);
}

// A window owns its resources. Keep this alive until its child HWNDs are destroyed.
class Context final {
public:
    Context() = default;
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    // Apply new fonts to child controls before discarding the previous handles.
    [[nodiscard]] bool update_resources(UINT dpi, Theme theme, int bodyTextSize = metrics::bodyText) noexcept;
    [[nodiscard]] bool update_media_resources(UINT dpi, Theme theme) noexcept;
    void release_previous_fonts() noexcept;
    void apply_window_theme(HWND window) const noexcept;
    [[nodiscard]] UINT dpi() const noexcept { return dpi_; }
    [[nodiscard]] int body_text_size() const noexcept { return bodyTextSize_; }
    [[nodiscard]] int px(int dip) const noexcept { return scale(dip, dpi_); }
    [[nodiscard]] int dip(int pixels) const noexcept { return MulDiv(pixels, baseDpi, dpi_); }
    [[nodiscard]] bool high_contrast() const noexcept { return highContrast_; }
    [[nodiscard]] Theme theme() const noexcept { return theme_; }
    [[nodiscard]] const Palette& colors() const noexcept { return colors_; }
    [[nodiscard]] RECT rect(int left, int top, int right, int bottom) const noexcept;
    [[nodiscard]] HFONT font(Type type = Type::body) const noexcept;
    [[nodiscard]] HBRUSH surface_brush() const noexcept { return surface_; }

    void set_font(HWND control, Type type = Type::body) const noexcept;
    void text(HDC dc, RECT area, const wchar_t* value, Type type, COLORREF color,
              UINT format = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX) const noexcept;
    [[nodiscard]] COLORREF status_color(Status status) const noexcept;

private:
    UINT dpi_ = baseDpi;
    int bodyTextSize_ = metrics::bodyText;
    Theme theme_ = Theme::light;
    bool highContrast_ = false;
    Palette colors_{};
    struct Fonts;
    std::shared_ptr<const Fonts> fonts_, previousFonts_;
    bool update_palette(UINT dpi, Theme theme, int bodyTextSize, Palette palette) noexcept;
    HBRUSH surface_ = nullptr;
};

enum class IndicatorTone { red, orange, yellow, violet, green };
inline void paint_indicator(HDC dc, const Context& ui, POINT center, IndicatorTone tone, COLORREF foreground) noexcept {
    const bool dark = ui.theme() == Theme::dark;
    COLORREF color = foreground;
    if (!ui.high_contrast()) {
        switch (tone) {
            case IndicatorTone::red: color = ui.colors().error; break;
            case IndicatorTone::orange: color = dark ? RGB(255,155,80) : RGB(199,78,0); break;
            case IndicatorTone::yellow: color = dark ? RGB(255,220,83) : RGB(164,126,0); break;
            case IndicatorTone::violet: color = dark ? RGB(201,159,255) : RGB(121,65,191); break;
            case IndicatorTone::green: color = ui.colors().positive; break;
        }
    }
    const int r = ui.px(4);
    const auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
    const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto previous = SetDCBrushColor(dc, color);
    Ellipse(dc, center.x-r, center.y-r, center.x+r+1, center.y+r+1);
    SetDCBrushColor(dc, previous);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}

void fill(HDC dc, RECT area, COLORREF color) noexcept;
bool copy_text(HWND owner, std::wstring_view text) noexcept;
void frame(HDC dc, RECT area, COLORREF color, int thickness) noexcept;
[[nodiscard]] bool style_content_frame(HWND control, const Context& ui) noexcept;
// The caller owns the returned icon.
[[nodiscard]] HICON copy_grayscale_icon(HICON icon) noexcept;
enum class DeviceKind { computer, phone };
enum class DeviceLogo { none, windows, linux, android };
void paint_device_tile(HDC dc, RECT area, const Context& ui, DeviceKind device, bool online,
                       bool selected, bool focused, bool dropTarget, bool favorite = false, bool hasGames = false,
                       DeviceLogo logo = DeviceLogo::none) noexcept;
struct DeviceTileRows { RECT name, version, wireless, approval; };
[[nodiscard]] DeviceTileRows device_tile_rows(RECT icon, const Context& ui) noexcept;
void paint_device_tile_row(HDC dc, RECT area, const Context& ui, const wchar_t* label,
                           const wchar_t* value, bool enabled) noexcept;
// A separate MSAA name leaves the visual caption and native keyboard behavior intact.
[[nodiscard]] bool set_accessible_name(HWND control, const wchar_t* name) noexcept;
[[nodiscard]] bool style_device_tile_toggle(HWND control, const Context& ui) noexcept;
void paint_color_swatch(HDC dc,RECT area,const Context& ui,DWORD argb) noexcept;
void place(HWND control, RECT area) noexcept;
struct WindowPlacement {
    HWND window;
    RECT bounds;
    int visibility{}; // 0 keeps visibility, positive shows and negative hides.
};
void place_windows(std::span<const WindowPlacement> items) noexcept;
void apply_dpi_rect(HWND window, const RECT& suggested) noexcept;
[[nodiscard]] SIZE window_size(HWND window, UINT dpi, int clientWidth, int clientHeight) noexcept;

// These adapters preserve the native Windows control and its accessibility provider.
[[nodiscard]] bool style_button(HWND control, Button role) noexcept;
[[nodiscard]] bool style_button(HWND control, Button role, ToolIcon icon,
                                ButtonIconPlacement placement = ButtonIconPlacement::centered) noexcept;
[[nodiscard]] bool draw_button(const Context& ui, const DRAWITEMSTRUCT& item) noexcept;
// Keeps the native button's click, checkbox, keyboard and accessibility behavior.
[[nodiscard]] bool style_tool_button(HWND control, const Context& ui, ToolIcon icon,
                                     ToolLabel label = ToolLabel::besideIcon, bool field = false) noexcept;
void set_tool_button_active(HWND control, bool active) noexcept;
void set_tool_button_enabled(HWND control, bool enabled) noexcept;
void set_tool_button_swatch(HWND control,DWORD argb) noexcept;
void add_tooltip(HWND control, const wchar_t* text) noexcept;
void update_tooltip(HWND control, const wchar_t* text) noexcept;
void draw_tool_icon(HDC dc,const Context& ui,ToolIcon icon,POINT origin,COLORREF color) noexcept;
[[nodiscard]] inline HICON load_tray_icon(HINSTANCE module, UINT resource) noexcept {
    return static_cast<HICON>(LoadImageW(module, MAKEINTRESOURCEW(resource), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
}
inline constexpr int toolIconPathSize = 256;
// Records a GDI path at toolIconPathSize. GetPath retrieves its curves without flattening them.
[[nodiscard]] bool trace_tool_icon_path(HDC dc, ToolIcon icon, bool interior = false) noexcept;
[[nodiscard]] HIMAGELIST make_tool_images(HWND owner, const Context& ui, std::span<const ToolIcon> icons,
                                          int height = metrics::commandIcon, bool selectedImages = false) noexcept;
// Separator positions are in pixels in the same coordinate space as area.
void paint_toolbar(HDC dc, RECT area, const Context& ui, std::initializer_list<int> separators,
                   bool bottomDocked = false) noexcept;
void paint_toolbar_separator(HDC dc, RECT row, const Context& ui, int x) noexcept;
[[nodiscard]] RECT floating_toolbar_bounds(RECT viewport,POINT anchor,SIZE size,const Context& ui,
                                          bool followAnchor=true,const RECT* avoid=nullptr) noexcept;
void paint_floating_toolbar(HDC dc,RECT area,const Context& ui,const wchar_t* title,int actionsWidth) noexcept;
void paint_toolbar_field(HDC dc, RECT area, const Context& ui, bool focused, bool searchIcon) noexcept;
[[nodiscard]] RECT toolbar_field_resize_grip(const Context& ui, RECT field) noexcept;
void paint_toolbar_field_resize_grip(HDC dc, RECT grip, const Context& ui) noexcept;
inline constexpr UINT pane_resize = static_cast<UINT>(-861);
enum class DividerDirection { vertical, horizontal };
enum class PaneDrag { begin, move, commit, cancel };
struct PaneResize {
    NMHDR header;
    PaneDrag phase;
    int delta; // Movement in DIP since begin, perpendicular to the divider.
};
[[nodiscard]] bool is_pane_divider(HWND control) noexcept;
[[nodiscard]] HWND create_pane_divider(HWND parent, const Context& ui, DividerDirection direction) noexcept;

namespace detail {
HWND shared_tooltip(HWND owner) noexcept;
struct BarSlide {
    RECT from{}, to{}, current{};
    ULONGLONG started{};
    UINT_PTR frameToken{};
    bool start(HWND target, RECT origin, RECT destination) noexcept;
    bool advance(HWND target, LPARAM available) noexcept;
    static bool enabled() noexcept;
    static UINT message() noexcept;
};
}

class PaneFrameRequest final {
public:
    // While a frame is pending, keep the most recent pointer position.
    [[nodiscard]] bool request(HWND owner, UINT message, int x) noexcept;
    [[nodiscard]] std::optional<int> take(WPARAM token) noexcept;
    [[nodiscard]] bool pending() const noexcept { return token_ != 0; }
    void cancel() noexcept { token_ = 0; }

private:
    UINT_PTR token_{};
    int x_{};
};

class PaneLayoutPaint final {
public:
    explicit PaneLayoutPaint(HWND pane) noexcept;
    ~PaneLayoutPaint();
    PaneLayoutPaint(const PaneLayoutPaint&) = delete;
    PaneLayoutPaint& operator=(const PaneLayoutPaint&) = delete;

    void repaint(const RECT& bounds) const noexcept;

private:
    friend void place(HWND, RECT) noexcept;
    friend void place_windows(std::span<const WindowPlacement>) noexcept;
    static bool unchanged(HWND control, HWND parent, const RECT& area) noexcept;
    static void position(HWND control, const RECT& area, UINT flags) noexcept;
    void include(HWND control) noexcept;
    RECT damage_{};
    bool clipped_{};
    bool stationary_{};
    HRGN pieces_{};
    PaneLayoutPaint* root_;
    HWND owner_;
    PaneLayoutPaint* previous_;
    HWND pane_;
    HDC dc_;
};

class HorizontalDrag final {
public:
    [[nodiscard]] bool begin(HWND owner, int x) noexcept;
    [[nodiscard]] int delta(const Context& ui, int x) const noexcept { return ui.dip(x - x_); }
    void end() noexcept;
private:
    HWND owner_ = nullptr;
    int x_ = 0;
};
[[nodiscard]] HBRUSH toolbar_edit_colors(const Context& ui,HDC dc,HWND edit) noexcept;
void paint_thumbnail_tile(HDC dc, HDC bitmapDc, RECT square, RECT label, const Context& ui,
                          HBITMAP bitmap, SIZE bitmapSize, bool alpha, const wchar_t* name, bool selected) noexcept;
// Tool button commands bind their own dismissal click. Pass a trigger only
// for a separate visual anchor or a menu opened outside button dispatch.
struct MenuIcon { UINT command; ToolIcon icon; };
struct MenuSwatch { UINT command; DWORD argb; };
UINT track_popup_menu_swatches(const Context& ui, HMENU menu, UINT flags, int x, int y, HWND owner,
                               std::span<const MenuSwatch> swatches, HWND trigger = nullptr) noexcept;
UINT track_popup_menu(const Context& ui, HMENU menu, UINT flags, int x, int y, HWND owner,
                      std::initializer_list<MenuIcon> icons = {}, HWND trigger = nullptr) noexcept;

DWORD read_setting(const wchar_t* key, const wchar_t* name, DWORD fallback) noexcept;
bool write_setting(const wchar_t* key, const wchar_t* name, DWORD value) noexcept;
bool read_setting_data(const wchar_t* key, const wchar_t* name, void* data, DWORD size) noexcept;
bool write_setting_data(const wchar_t* key, const wchar_t* name, const void* data, DWORD size) noexcept;
bool read_setting_text(const wchar_t* key, const wchar_t* name, wchar_t* value, DWORD size) noexcept;
bool write_setting_text(const wchar_t* key, const wchar_t* name, const wchar_t* value) noexcept;
// All main windows go through prepare_window, including hidden controllers.
// show_window does this automatically. A null profile skips placement persistence.
void show_window(HWND window, const wchar_t* profile, int show = SW_SHOW) noexcept;
int prepare_window(HWND window, const wchar_t* profile, int show) noexcept;
void flush_window_placement(HWND window) noexcept;

inline constexpr UINT toolbar_rows_changed = WM_APP + 60;

class ToolbarLayout final {
public:
    struct Button { HWND window; int width; RECT inset{}; };
    using Group = std::initializer_list<Button>;

    void attach(HWND owner, const Context& ui, const wchar_t* settingsKey) noexcept;
    // Both attach methods copy the name. The app creates the parent directory.
    void attach_file(HWND owner, const Context& ui, const wchar_t* settingsFile, DWORD defaultPosition = 1000) noexcept;
    // Width in pixels used by the handle, padding and gaps of a group with visible items.
    [[nodiscard]] static int group_overhead(const Context& ui, int visibleItems) noexcept;
    [[nodiscard]] static int grip_width(const Context& ui) noexcept;
    static void paint_grip(HDC dc, RECT area, const Context& ui, COLORREF color) noexcept;
    // Pass button bounds or a full toolbarRow to center standard-height buttons inside the row.
    // Button widths are in DIPs. A nonzero groupsPerRow fixes row breaks and fits each row to its available width.
    void place(RECT area, std::initializer_list<Group> groups, LONG rowLeft = 0,
               LONG rowRight = 0, bool bottomDocked = false, unsigned groupsPerRow = 0) noexcept;
    void place_dynamic(RECT area, std::span<const std::span<const Button>> groups, LONG rowLeft,
                       LONG rowRight, bool bottomDocked=false, unsigned groupsPerRow=0) noexcept;
    [[nodiscard]] RECT group(unsigned index) const noexcept;
    [[nodiscard]] RECT item(unsigned groupIndex, unsigned itemIndex) const noexcept;
    [[nodiscard]] unsigned rows() const noexcept { return rows_; }
    [[nodiscard]] unsigned rows_for_width(int firstWidth,int followingWidth) const noexcept;
    void paint(HDC dc) const noexcept;
private:
    static constexpr unsigned capacity = 8;
    struct Preference { DWORD order[capacity]{0, 1, 2, 3, 4, 5, 6, 7}; DWORD position = 1000; };
    struct Controls { Button buttons[capacity]; unsigned count; };
    Preference layout_, previous_;
    Controls controls_[capacity]{};
    HWND owner_{};
    const Context* ui_{};
    std::wstring settings_;
    bool settingsFile_{};
    RECT area_{}, positions_[capacity]{}, origin_[capacity]{}, targets_[capacity]{};
    RECT departure_[capacity]{}, arrival_[capacity]{};
    UINT_PTR frameToken_{};
    ULONGLONG started_{};
    unsigned count_{}, rows_ = 1, groupsPerRow_{};
    LONG rowLeft_{}, rowRight_{};
    bool animate_ = true, bottomDocked_{};
    int dragging_ = -1, hot_ = -1, grabOffset_{};
    POINT lastPointer_{};

    [[nodiscard]] RECT occupied_area() const noexcept;
    [[nodiscard]] int group_width(unsigned index) const noexcept;
    [[nodiscard]] std::array<DWORD,capacity> active_order() const noexcept;
    [[nodiscard]] LONG group_x(unsigned index,int offset) const noexcept;
    [[nodiscard]] int hit(POINT point) const noexcept;
    [[nodiscard]] HWND row_target(HWND source,bool up,bool query) const noexcept;
    [[nodiscard]] unsigned flow_groups(RECT area,LONG rowLeft,LONG rowRight,RECT* targets) const noexcept;
    void calculate_targets() noexcept;
    void place_buttons(bool immediate, RECT previousArea, const RECT* previous = nullptr) const noexcept;
    void redraw(bool immediate, const RECT& dirty) const noexcept;
    void stop_animation() noexcept;
    void start_animation(unsigned movingGroup) noexcept;
    void plan_animation(unsigned movingGroup) noexcept;
    void animate_frame(bool ready) noexcept;
    void set_hot(int group) noexcept;
    void move(POINT point) noexcept;
    void finish(bool save) noexcept;
    static bool attached(HWND host, const ToolbarLayout* layout) noexcept;
    void attach_impl(HWND owner, const Context& ui, const wchar_t* settings, bool file) noexcept;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR) noexcept;
};
[[nodiscard]] HBRUSH edit_colors(const Context& ui, HDC dc) noexcept;
// Read full precision thumb positions for both overlay and system scroll events.
[[nodiscard]] int scroll_track_position(HWND target, int bar, const SCROLLINFO& info) noexcept;
[[nodiscard]] bool style_scrollbars(const Context& ui, HWND control) noexcept;
// Right edge for row content and hit testing, even when the thumb is hidden.
// Backgrounds and separators still span the full client.
[[nodiscard]] LONG scroll_content_right(const Context& ui,HWND control,LONG right) noexcept;
// Standalone scroll surface for custom, owner-drawn content. The parent owns
// the child window. Keep the context and accessible name alive with it.
class VerticalScrollbar final {
public:
    VerticalScrollbar(HWND parent,const Context& ui,const wchar_t* name) noexcept
        : parent_(parent),ui_(ui),name_(name) {}
    VerticalScrollbar(const VerticalScrollbar&)=delete;
    VerticalScrollbar& operator=(const VerticalScrollbar&)=delete;
    [[nodiscard]] RECT content(RECT viewport) const noexcept;
    void layout(RECT viewport,int maximum,int position) noexcept;
    void hide() noexcept;
    void set_position(int position) noexcept;
    [[nodiscard]] std::optional<int> destination(HWND source,UINT command,int line) const noexcept;
private:
    HWND parent_,window_{};
    const Context& ui_;
    const wchar_t* name_;
};
[[nodiscard]] bool style_list(const Context& ui, HWND control) noexcept;
// Usable column width, reserving the scrollbar gutter only once.
[[nodiscard]] int report_width(const Context& ui,HWND list) noexcept;
void set_report_alert_column(HWND control, int column) noexcept;
// Records a user-resized report column in DIPs.
bool report_column_resize(const Context& ui, HWND list, const NMHDR& notice,
                          int* widths, size_t count) noexcept;
void insert_report_group(HWND list, int id, const wchar_t* title, bool collapsed = false) noexcept;
[[nodiscard]] LRESULT draw_report_groups(const Context& ui, const NMLVCUSTOMDRAW& draw) noexcept;
[[nodiscard]] LRESULT emphasize_report_row(const Context& ui, NMLVCUSTOMDRAW& draw) noexcept;
inline constexpr int summary_row_height = 42;
[[nodiscard]] LRESULT draw_report_summary(const Context& ui, const NMLVCUSTOMDRAW& draw,
                                        const wchar_t* title, const wchar_t* detail, int trailing = 0) noexcept;
// Report controls own the data order. This handles column clicks and header indicators.
class ReportSort final {
public:
    int column = 0;
    bool ascending = true;
    [[nodiscard]] bool click(HWND list, const NMHDR& notification) noexcept;
    void show(HWND list) const noexcept;
};
void style_tree(const Context& ui, HWND control, int rowHeightPercent = 100, int indentPercent = 100) noexcept;
HTREEITEM hit_test_tree(HWND control, TVHITTESTINFO& hit) noexcept;
[[nodiscard]] bool tree_label_rect(HWND control, HTREEITEM item, RECT& bounds) noexcept;
// name is the accessible label and must outlive the progress control.
void style_progress(const Context& ui, HWND control, const wchar_t* name) noexcept;

// Single-line edits retain a copy of the label, unit and accessible name.
// For externally drawn labels pass name to identify the edit to assistive technology.
void style_dialog_field(HWND edit,const Context& ui,const wchar_t* unit = nullptr,const wchar_t* name = nullptr) noexcept;
void style_dialog_combo(HWND combo,const Context& ui) noexcept;
void style_dialog_number(HWND edit,const Context& ui,const wchar_t* unit,int minimum,int maximum,const wchar_t* name = nullptr) noexcept;
void style_toolbar_number(HWND edit,const Context& ui,const wchar_t* label,const wchar_t* unit,
                          int minimum,int maximum,bool tenths=false) noexcept;
bool parse_decimal_tenths(std::wstring_view text,int& result) noexcept;
void style_toolbar_edit(HWND edit,const Context& ui,const wchar_t* label) noexcept;
void style_dialog_label(HWND label,const Context& ui,ToolIcon icon,Type type = Type::body) noexcept;
void layout_dialog_actions(const Context& ui, RECT bounds, std::span<const HWND> leading,
                           std::span<const HWND> trailing) noexcept;
[[nodiscard]] int details_header_height(const Context& ui) noexcept;
void paint_section_header(HDC dc, RECT bounds, const Context& ui, const wchar_t* title,
                          bool filterBand = false) noexcept;
void paint_status_bar(HDC dc, RECT bounds, const Context& ui) noexcept;
[[nodiscard]] HBRUSH status_bar_colors(const Context& ui,HDC dc) noexcept;
inline constexpr COLORREF documentPaper = RGB(255,255,255);
[[nodiscard]] HBRUSH document_edit_colors(HDC dc) noexcept;
enum class TreeRowStyle { normal, heading, dividerAbove };
enum class TreeInsertMark { none, before, after };
[[nodiscard]] int tree_drop_preview_width(const Context& ui,HWND tree,const wchar_t* label,int image) noexcept;
[[nodiscard]] RECT tree_drop_preview_rect(const Context& ui,HWND tree,HTREEITEM target,
                                          TreeInsertMark insert,int width) noexcept;
void draw_tree_drop_preview(const Context& ui,HDC dc,HWND tree,RECT area,
                            const wchar_t* label,int image) noexcept;
[[nodiscard]] LRESULT draw_tree_selection(const Context& ui, NMTVCUSTOMDRAW& draw,
                                          TreeRowStyle style = TreeRowStyle::normal,
                                          const wchar_t* title = nullptr,const wchar_t* trailing = nullptr,
                                          TreeInsertMark insert = TreeInsertMark::none,
                                          ToolIcon trailingWarning = ToolIcon::none) noexcept;
void match_dialog_combo_height(HWND combo,HWND field) noexcept;
void align_dialog_slider(HWND slider,HWND field) noexcept;

// Keep this object alive until the dialog and its native controls are destroyed.
class DialogAppearance final {
public:
    explicit DialogAppearance(Theme selected, int errorControl = 0) noexcept
        : theme(selected), errorControl_(errorControl) {}
    void apply(HWND dialog, UINT dpi) noexcept;

    Context core;
    Theme theme;
private:
    int errorControl_;
    unsigned applied_{};
    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                                      UINT_PTR id, DWORD_PTR ref) noexcept;
};

// An app can share these images with a native report list using LVS_SHAREIMAGELISTS.
class DetailImages final {
public:
    DetailImages() = default;
    ~DetailImages();
    DetailImages(const DetailImages&) = delete;
    DetailImages& operator=(const DetailImages&) = delete;
    [[nodiscard]] bool reset(HWND list, UINT dpi, int row = metrics::detailsRow) noexcept;
    [[nodiscard]] bool reset_icons(HWND list, UINT dpi, int iconDip = 32) noexcept;
    [[nodiscard]] int add(HICON source) const noexcept;
    [[nodiscard]] HIMAGELIST get() const noexcept { return images_; }
private:
    HIMAGELIST images_ = nullptr;
    int icon_ = 0, slot_ = 0;
    bool reset_size(HWND list, int icon, int slot, int kind) noexcept;
};

} // namespace fw3::ui
