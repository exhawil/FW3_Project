#include "Fw3Capture.hpp"
#include <algorithm>
#include <cmath>

namespace fw3::ui {
namespace {
constexpr DWORD mask = 0x80000000;

DWORD opaque(COLORREF color) noexcept {
    return 0xff000000 | (DWORD(GetRValue(color)) << 16) | (DWORD(GetGValue(color)) << 8) | GetBValue(color);
}

void fill_pixels(DWORD* pixels, SIZE size, RECT rect, DWORD color) noexcept {
    const RECT bounds{0, 0, size.cx, size.cy};
    if (!IntersectRect(&rect, &rect, &bounds)) return;
    for (auto row = rect.top; row < rect.bottom; ++row)
        std::fill_n(pixels + size_t(row) * size.cx + rect.left, rect.right - rect.left, color);
}

POINT corner_point(RECT r, int index) noexcept {
    return {index & 1 ? r.right : r.left, index & 2 ? r.bottom : r.top};
}

void draw_pixel_grid(DWORD* pixels, SIZE size, const CapturePlane& plane, const Context& ui) noexcept {
    const double left = plane.originX - plane.viewport.left, top = plane.originY - plane.viewport.top;
    const double pitch = plane.scale;
    const auto thickness = std::clamp(int(pitch / 3), 1, std::max(1, ui.px(1)));
    const auto paint = [&](RECT line) {
        const RECT bounds{0, 0, size.cx, size.cy};
        if (!IntersectRect(&line, &line, &bounds)) return;
        for (auto y = line.top; y < line.bottom; ++y) {
            auto* pixel = pixels + size_t(y) * size.cx + line.left;
            for (auto x = line.left; x < line.right; ++x, ++pixel) {
                if (*pixel == 0) *pixel = 0x30303030;
                else if (*pixel == mask) *pixel = 0x98303030;
            }
        }
    };
    const LONG x1 = std::lround(left), x2 = std::lround(left + plane.image.cx * pitch);
    const LONG y1 = std::lround(top), y2 = std::lround(top + plane.image.cy * pitch);
    const auto first_column = std::max(0L, static_cast<LONG>(std::ceil(-left / pitch)));
    const auto last_column = std::min(plane.image.cx, static_cast<LONG>(std::floor((size.cx - left) / pitch)));
    for (auto column = first_column; column <= last_column; ++column) {
        const auto x = std::lround(left + column * pitch);
        paint({x, y1, x + thickness, y2});
    }
    const auto first_row = std::max(0L, static_cast<LONG>(std::ceil(-top / pitch)));
    const auto last_row = std::min(plane.image.cy, static_cast<LONG>(std::floor((size.cy - top) / pitch)));
    for (auto row = first_row; row <= last_row; ++row) {
        const auto y = std::lround(top + row * pitch);
        paint({x1, y, x2, y + thickness});
    }
}

constexpr int thresholdId = 100, labelId = 101, unitId = 102, hintId = 103;

struct GridDialog {
    DialogAppearance appearance;
    UINT percentTenths;
};

bool parse_grid_percent(const wchar_t* text, UINT& tenths) noexcept {
    UINT whole = 0, fraction = 0;
    bool digit = false;
    while (*text >= L'0' && *text <= L'9') {
        digit = true;
        whole = whole * 10 + (*text++ - L'0');
        if (whole > 100) return false;
    }
    if (*text == L'.') {
        ++text;
        if (*text < L'0' || *text > L'9') return false;
        digit = true;
        fraction = *text++ - L'0';
    }
    tenths = whole * 10 + fraction;
    return digit && !*text && tenths <= 1000;
}

void layout_grid_dialog(HWND hwnd, const Context& ui) noexcept {
    place(GetDlgItem(hwnd, labelId), ui.rect(16, 13, 294, 33));
    place(GetDlgItem(hwnd, thresholdId), ui.rect(16, 41, 88, 67));
    place(GetDlgItem(hwnd, unitId), ui.rect(97, 45, 119, 63));
    place(GetDlgItem(hwnd, hintId), ui.rect(123, 45, 294, 63));
    place(GetDlgItem(hwnd, IDOK), ui.rect(132, 83, 208, 113));
    place(GetDlgItem(hwnd, IDCANCEL), ui.rect(218, 83, 294, 113));
}

INT_PTR CALLBACK grid_dialog(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) noexcept {
    auto* dialog = reinterpret_cast<GridDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
    if (message == WM_INITDIALOG) {
        dialog = reinterpret_cast<GridDialog*>(lp);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(dialog));
        const auto control = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD extended = 0) {
            return CreateWindowExW(extended, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, hwnd,
                                   reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        };
        wchar_t current[8]{};
        if (dialog->percentTenths % 10)
            swprintf_s(current, L"%u.%u", dialog->percentTenths / 10, dialog->percentTenths % 10);
        else swprintf_s(current, L"%u", dialog->percentTenths / 10);
        const auto edit = control(L"EDIT", current, WS_TABSTOP | ES_AUTOHSCROLL, thresholdId);
        const auto ok = control(L"BUTTON", L"적용", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK);
        const auto cancel = control(L"BUTTON", L"취소", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
        if (!edit || !ok || !cancel ||
            !control(L"STATIC", L"표시 기준 (캡처 화면 너비 대비)", 0, labelId) ||
            !control(L"STATIC", L"%", 0, unitId) ||
            !control(L"STATIC", L"0을 입력하면 격자를 끕니다.", 0, hintId)) {
            EndDialog(hwnd, -1);
            return TRUE;
        }
        SendMessageW(edit, EM_SETLIMITTEXT, 5, 0);
        const auto dpi = GetDpiForWindow(hwnd);
        dialog->appearance.apply(hwnd, dpi);
        style_dialog_field(edit, dialog->appearance.core);
        (void)style_button(ok, Button::primary);
        (void)style_button(cancel, Button::secondary);
        const auto size = window_size(hwnd, dpi, 310, 128);
        RECT position{};
        GetWindowRect(GetWindow(hwnd, GW_OWNER), &position);
        SetWindowPos(hwnd, nullptr, (position.left + position.right - size.cx) / 2,
                     (position.top + position.bottom - size.cy) / 2, size.cx, size.cy, SWP_NOZORDER | SWP_NOACTIVATE);
        layout_grid_dialog(hwnd, dialog->appearance.core);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (!dialog) return FALSE;
    switch (message) {
    case WM_DPICHANGED:
        apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp));
        dialog->appearance.apply(hwnd, HIWORD(wp));
        layout_grid_dialog(hwnd, dialog->appearance.core);
        return TRUE;
    case WM_DRAWITEM: return draw_button(dialog->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) {
            wchar_t text[8]{};
            GetDlgItemTextW(hwnd, thresholdId, text, static_cast<int>(std::size(text)));
            UINT value = 0;
            if (!parse_grid_percent(text, value)) {
                MessageBoxW(hwnd, L"0부터 100 사이의 값을 소수점 한 자리까지 입력하세요.",
                            L"캡처 픽셀 격자", MB_OK | MB_ICONERROR);
                SetFocus(GetDlgItem(hwnd, thresholdId));
                return TRUE;
            }
            dialog->percentTenths = value;
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

HRESULT choose_capture_grid(HWND owner, Theme theme, UINT& percentTenths) noexcept {
#pragma pack(push, 2)
    struct Template {
        DLGTEMPLATE dialog;
        WORD menu, windowClass;
        wchar_t title[16];
    };
#pragma pack(pop)
    alignas(DWORD) const Template layout{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME,
                                        0, 0, 0, 0, 230, 90}, 0, 0, L"캡처 픽셀 격자"};
    GridDialog dialog{DialogAppearance(theme), std::min(percentTenths, 1000u)};
    const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.dialog, owner,
                                                grid_dialog, reinterpret_cast<LPARAM>(&dialog));
    if (result == IDCANCEL) return S_FALSE;
    if (result != IDOK) return E_FAIL;
    percentTenths = dialog.percentTenths;
    return S_OK;
}

RegionCapture::~RegionCapture() { end(); }

bool RegionCapture::begin(HWND owner) noexcept {
    if (overlay_) return true;
    overlay_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                               L"STATIC", L"FW3 영역 캡처", WS_POPUP, 0, 0, 0, 0, owner,
                               nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!overlay_) return false;
    owner_ = owner;
    return true;
}

void RegionCapture::free_surface() noexcept {
    if (original_) SelectObject(dc_, original_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
    dc_ = nullptr;
    bitmap_ = nullptr;
    original_ = nullptr;
    pixels_ = nullptr;
    rendered_ = false;
    size_ = {};
}

void RegionCapture::end() noexcept {
    if (!overlay_) return;
    release_pointer();
    DestroyWindow(overlay_);
    overlay_ = owner_ = nullptr;
    free_surface();
    anchor_ = end_ = {};
    hot_ = busy_ = false;
}

RECT RegionCapture::selection() const noexcept {
    if (anchor_.x == end_.x || anchor_.y == end_.y) return {};
    return {std::lround(std::min(anchor_.x, end_.x)), std::lround(std::min(anchor_.y, end_.y)),
            std::lround(std::max(anchor_.x, end_.x)), std::lround(std::max(anchor_.y, end_.y))};
}

RECT RegionCapture::project(const CapturePlane& plane) const noexcept {
    const auto crop = selection();
    if (IsRectEmpty(&crop)) return {};
    return {std::lround(plane.originX + crop.left * plane.scale), std::lround(plane.originY + crop.top * plane.scale),
            std::lround(plane.originX + crop.right * plane.scale), std::lround(plane.originY + crop.bottom * plane.scale)};
}

RECT RegionCapture::button(const Context& ui, RECT viewport) noexcept {
    const auto right = viewport.right - ui.px(12), top = viewport.top + ui.px(12);
    return {std::max(viewport.left, right - ui.px(112)), top, right, std::min(viewport.bottom, top + ui.px(36))};
}

bool RegionCapture::update(const Context& ui, const CapturePlane& plane) noexcept {
    if (!overlay_) return false;
    const auto& area = plane.viewport;
    SIZE size{area.right - area.left, area.bottom - area.top};
    if (IsIconic(owner_) || size.cx <= 0 || size.cy <= 0) {
        ShowWindow(overlay_, SW_HIDE);
        return true;
    }
    POINT screen{area.left, area.top};
    if (!ClientToScreen(owner_, &screen)) return false;
    RECT hole = project(plane), action = button(ui, area);
    OffsetRect(&hole, -area.left, -area.top);
    OffsetRect(&action, -area.left, -area.top);
    const auto& colors = ui.colors();
    const auto crop = selection();
    const auto accent = hot_ ? colors.accentHover : colors.accent;
    const auto gridScale = plane.gridPercentTenths && plane.scale >= size.cx * (plane.gridPercentTenths / 1000.0)
        ? plane.scale : 0;
    const auto gridX = gridScale ? plane.originX : 0, gridY = gridScale ? plane.originY : 0;
    if (rendered_ && size.cx == size_.cx && size.cy == size_.cy && EqualRect(&hole, &previousHole_) &&
        EqualRect(&action, &previousButton_) && hot_ == lastHot_ && accent_ == accent &&
        text_ == colors.onAccent && disabled_ == colors.disabledText &&
        gridScale == gridScale_ && gridX == gridX_ && gridY == gridY_) {
        if (screen.x != screen_.x || screen.y != screen_.y)
            SetWindowPos(overlay_, nullptr, screen.x, screen.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        screen_ = screen;
        if (!IsWindowVisible(overlay_)) ShowWindow(overlay_, SW_SHOWNOACTIVATE);
        return true;
    }
    if (!bitmap_ || size.cx != size_.cx || size.cy != size_.cy) {
        free_surface();
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size.cx;
        info.bmiHeader.biHeight = -size.cy;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* pixels = nullptr;
        dc_ = CreateCompatibleDC(nullptr);
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!dc_ || !bitmap_) { free_surface(); return false; }
        pixels_ = static_cast<DWORD*>(pixels);
        original_ = SelectObject(dc_, bitmap_);
        size_ = size;
    }
    std::fill_n(pixels_, size_t(size.cx) * size.cy, mask);
    if (!IsRectEmpty(&hole)) {
        const auto stroke = std::max(1, ui.px(1));
        RECT outline = hole;
        InflateRect(&outline, stroke, stroke);
        fill_pixels(pixels_, size, outline, opaque(colors.accent));
        fill_pixels(pixels_, size, hole, 0);
    }
    if (gridScale) draw_pixel_grid(pixels_, size, plane, ui);
    if (!IsRectEmpty(&hole)) {
        const auto stroke = std::max(1, ui.px(1)), radius = ui.px(4);
        for (int i = 0; i < 4; ++i) {
            const auto point = corner_point(hole, i);
            fill_pixels(pixels_, size, {point.x - radius, point.y - radius, point.x + radius, point.y + radius},
                        opaque(colors.accent));
            const auto inner = radius - stroke;
            fill_pixels(pixels_, size, {point.x - inner, point.y - inner, point.x + inner, point.y + inner},
                        opaque(colors.onAccent));
        }
    }
    if (!IsRectEmpty(&action)) {
        const bool enabled = !busy_ && !IsRectEmpty(&crop);
        fill_pixels(pixels_, size, action, opaque(enabled ? accent : colors.surface));
        ui.text(dc_, action, busy_ ? L"저장 중…" : L"캡처 완료", Type::strong,
                enabled ? colors.onAccent : colors.disabledText,
                DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        GdiFlush();
        for (auto y = action.top; y < action.bottom; ++y)
            for (auto x = action.left; x < action.right; ++x)
                pixels_[size_t(y) * size.cx + x] |= 0xff000000;
    }
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(overlay_, nullptr, &screen, &size, dc_, &origin, 0, &blend, ULW_ALPHA)) return false;
    if (!IsWindowVisible(overlay_)) ShowWindow(overlay_, SW_SHOWNOACTIVATE);
    rendered_ = true;
    previousHole_ = hole;
    previousButton_ = action;
    screen_ = screen;
    lastHot_ = hot_;
    accent_ = accent;
    text_ = colors.onAccent;
    disabled_ = colors.disabledText;
    gridScale_ = gridScale;
    gridX_ = gridX;
    gridY_ = gridY;
    return true;
}

RegionCapture::Point RegionCapture::image_point(POINT point, const CapturePlane& plane) noexcept {
    return {std::clamp((point.x - plane.originX) / plane.scale, 0.0, double(plane.image.cx)),
            std::clamp((point.y - plane.originY) / plane.scale, 0.0, double(plane.image.cy))};
}

int RegionCapture::hit_corner(POINT point, const Context& ui, const CapturePlane& plane) const noexcept {
    const auto box = project(plane);
    if (IsRectEmpty(&box)) return -1;
    int closest = -1;
    long best = LONG_MAX;
    for (int i = 0; i < 4; ++i) {
        const auto corner = corner_point(box, i);
        const auto dx = std::abs(point.x - corner.x), dy = std::abs(point.y - corner.y);
        if (dx <= ui.px(10) && dy <= ui.px(10) && dx + dy < best) {
            best = dx + dy;
            closest = i;
        }
    }
    return closest;
}

void RegionCapture::press(POINT point, const Context& ui, const CapturePlane& plane) noexcept {
    if (busy_ || plane.scale <= 0) return;
    auto action = button(ui, plane.viewport);
    if (PtInRect(&action, point)) {
        if (const auto crop = selection(); !IsRectEmpty(&crop)) pointer_ = Pointer::button;
    } else if (PtInRect(&plane.viewport, point)) {
        const auto local = image_point(point, plane);
        corner_ = hit_corner(point, ui, plane);
        if (corner_ < 0) {
            pointer_ = Pointer::selection;
            anchor_ = end_ = local;
            offset_ = {};
        } else {
            pointer_ = Pointer::corner;
            const auto crop = selection();
            const auto from = corner_point(crop, corner_), opposite = corner_point(crop, corner_ ^ 3);
            anchor_ = {double(opposite.x), double(opposite.y)};
            end_ = {double(from.x), double(from.y)};
            offset_ = {end_.x - local.x, end_.y - local.y};
        }
    }
    if (pointer_ != Pointer::idle) SetCapture(owner_);
}

void RegionCapture::move(POINT point, const Context& ui, const CapturePlane& plane) noexcept {
    const auto action = button(ui, plane.viewport);
    hot_ = PtInRect(&action, point) != FALSE;
    if (pointer_ != Pointer::selection && pointer_ != Pointer::corner) return;
    const auto local = image_point(point, plane);
    end_ = {std::clamp(local.x + offset_.x, 0.0, double(plane.image.cx)),
            std::clamp(local.y + offset_.y, 0.0, double(plane.image.cy))};
}

bool RegionCapture::release(POINT point, const Context& ui, const CapturePlane& plane) noexcept {
    move(point, ui, plane);
    const bool complete = pointer_ == Pointer::button && hot_;
    release_pointer();
    return complete;
}

void RegionCapture::release_pointer() noexcept {
    pointer_ = Pointer::idle;
    corner_ = -1;
    if (owner_ && GetCapture() == owner_) ReleaseCapture();
}

void RegionCapture::reflect_selection(SIZE image, bool horizontal) noexcept {
    release_pointer();
    if (horizontal) {
        anchor_.x = image.cx - anchor_.x;
        end_.x = image.cx - end_.x;
    } else {
        anchor_.y = image.cy - anchor_.y;
        end_.y = image.cy - end_.y;
    }
}

bool RegionCapture::cursor(POINT point, const Context& ui, const CapturePlane& plane) const noexcept {
    if (!PtInRect(&plane.viewport, point) && pointer_ == Pointer::idle) return false;
    const auto action = button(ui, plane.viewport);
    auto cursor = IDC_CROSS;
    const auto corner = pointer_ == Pointer::corner ? corner_ : hit_corner(point, ui, plane);
    if (pointer_ == Pointer::button || (pointer_ == Pointer::idle && PtInRect(&action, point))) cursor = IDC_HAND;
    else if (corner >= 0 && pointer_ != Pointer::selection)
        cursor = corner == 0 || corner == 3 ? IDC_SIZENWSE : IDC_SIZENESW;
    SetCursor(LoadCursorW(nullptr, cursor));
    return true;
}
} // namespace fw3::ui
