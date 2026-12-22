#include "Fw3Preview.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

#pragma comment(lib, "msimg32.lib")

namespace fw3::ui {
PreviewPane::~PreviewPane() {
    if (window_) DestroyWindow(window_);
    reset();
}

bool PreviewPane::create(HWND parent, const Context& ui, const wchar_t* settingsKey) noexcept {
    ui_ = &ui;
    settingsKey_ = settingsKey;
    if (settingsKey_) {
        int saved[2]{};
        if (read_setting_data(settingsKey_, L"PreviewColumnWidths", saved, sizeof(saved)))
            for (size_t i = 0; i < 2; ++i) if (saved[i] >= 24 && saved[i] <= 10000) columnWidths_[i] = saved[i];
    }
    window_ = CreateWindowExW(WS_EX_CONTROLPARENT, WC_STATICW, L"미리 보기", WS_CHILD | WS_CLIPCHILDREN,
        0, 0, 0, 0, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_) return false;
    if (SetWindowSubclass(window_, subclass, 1, reinterpret_cast<DWORD_PTR>(this))) return true;
    DestroyWindow(window_);
    window_ = nullptr;
    return false;
}

void PreviewPane::reset() noexcept {
    if (picture_) DeleteObject(picture_);
    picture_ = nullptr;
    entries_ = {};
    total_ = 0;
    if (list_) {
        ShowWindow(list_, SW_HIDE);
        ListView_SetItemCountEx(list_, 0, 0);
    }
}

void PreviewPane::layout() noexcept {
    if (!list_ || !window_) return;
    RECT bounds{};
    GetClientRect(window_, &bounds);
    const auto margin = ui_->px(space::xs);
    const auto width = std::max(0L, bounds.right - 2 * margin);
    MoveWindow(list_, margin, margin, width,
               std::max(0L, bounds.bottom - margin - ui_->px(26)), TRUE);
    const auto size = columnWidths_[1] ? ui_->px(columnWidths_[1]) : std::min<LONG>(width / 3, ui_->px(110));
    const auto name = columnWidths_[0] ? ui_->px(columnWidths_[0]) :
        width - size - ((*ui_).high_contrast() ? GetSystemMetricsForDpi(SM_CXVSCROLL, ui_->dpi()) : 0);
    if (ListView_GetColumnWidth(list_, 0) != std::max(1L, name)) ListView_SetColumnWidth(list_, 0, std::max(1L, name));
    if (ListView_GetColumnWidth(list_, 1) != std::max(1L, size)) ListView_SetColumnWidth(list_, 1, std::max(1L, size));
}

void PreviewPane::refresh() noexcept {
    if (list_) {
        ui_->set_font(list_);
        (void)style_list(*ui_, list_);
    }
    layout();
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void PreviewPane::message(const wchar_t* text) noexcept {
    reset();
    text_ = text;
    refresh();
}

void PreviewPane::image(const PreviewImage& frame) noexcept {
    reset();
    if (!frame.width || !frame.height || size_t(frame.width) * frame.height != frame.pixels.size()) {
        message(L"이미지를 표시할 수 없습니다.");
        return;
    }
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = frame.width;
    header.biHeight = -static_cast<LONG>(frame.height);
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    void* pixels = nullptr;
    picture_ = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!picture_) { message(L"이미지를 표시할 수 없습니다."); return; }
    std::memcpy(pixels, frame.pixels.data(), frame.pixels.size() * sizeof(std::uint32_t));
    dimensions_ = {static_cast<LONG>(frame.width), static_cast<LONG>(frame.height)};
    alpha_ = frame.alpha;
    refresh();
}

void PreviewPane::archive(std::vector<PreviewEntry> entries, size_t total) noexcept {
    reset();
    if (!total) { message(L"빈 압축 파일입니다."); return; }
    if (!list_) {
        list_ = CreateWindowExW(0, WC_LISTVIEWW, L"압축 파일 내용",
            WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            0, 0, 0, 0, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!list_) { message(L"압축 목록을 표시할 수 없습니다."); return; }
        ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_FMT;
        column.pszText = const_cast<wchar_t*>(L"이름");
        ListView_InsertColumn(list_, 0, &column);
        column.fmt = LVCFMT_RIGHT;
        column.pszText = const_cast<wchar_t*>(L"크기 (B)");
        ListView_InsertColumn(list_, 1, &column);
    }
    entries_ = std::move(entries);
    total_ = total;
    ListView_SetItemCountEx(list_, static_cast<int>(entries_.size()), 0);
    refresh();
    ShowWindow(list_, SW_SHOWNA);
}

void PreviewPane::paint(HDC dc) const noexcept {
    RECT area{};
    GetClientRect(window_, &area);
    const auto& c = ui_->colors();
    fill(dc, area, c.surface);
    frame(dc, area, c.line, std::max(1, ui_->px(1)));
    if (picture_) {
        InflateRect(&area, -ui_->px(space::sm), -ui_->px(space::sm));
        if (IsRectEmpty(&area)) return;
        const auto ratio = std::min(double(area.right - area.left) / dimensions_.cx,
                                    double(area.bottom - area.top) / dimensions_.cy);
        const auto width = std::max(1L, std::lround(dimensions_.cx * ratio));
        const auto height = std::max(1L, std::lround(dimensions_.cy * ratio));
        const auto x = area.left + (area.right - area.left - width) / 2;
        const auto y = area.top + (area.bottom - area.top - height) / 2;
        const auto source = CreateCompatibleDC(dc);
        if (!source) return;
        const auto old = SelectObject(source, picture_);
        if (alpha_) {
            constexpr BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(dc, x, y, width, height, source, 0, 0, dimensions_.cx, dimensions_.cy, blend);
        } else {
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchBlt(dc, x, y, width, height, source, 0, 0, dimensions_.cx, dimensions_.cy, SRCCOPY);
        }
        SelectObject(source, old);
        DeleteDC(source);
        return;
    }
    if (total_) {
        wchar_t count[80]{};
        if (entries_.size() < total_) swprintf_s(count, L"%zu개 표시 / 전체 %zu개", entries_.size(), total_);
        else swprintf_s(count, L"%zu개 항목", total_);
        ui_->text(dc, {ui_->px(space::sm), area.bottom - ui_->px(24), area.right, area.bottom},
                  count, Type::caption, c.muted);
    } else {
        InflateRect(&area, -ui_->px(space::sm), 0);
        ui_->text(dc, area, text_, Type::body, c.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

LRESULT CALLBACK PreviewPane::subclass(HWND window, UINT msg, WPARAM wp, LPARAM lp,
                                       UINT_PTR id, DWORD_PTR ref) noexcept {
    auto& pane = *reinterpret_cast<PreviewPane*>(ref);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        pane.paint(dc);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_PRINTCLIENT: pane.paint(reinterpret_cast<HDC>(wp)); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: pane.layout(); InvalidateRect(window, nullptr, FALSE); break;
    case WM_NOTIFY: {
        const auto notice = reinterpret_cast<NMHDR*>(lp);
        if (report_column_resize(*pane.ui_, pane.list_, *notice, pane.columnWidths_, 2)) {
            if (pane.settingsKey_)
                write_setting_data(pane.settingsKey_, L"PreviewColumnWidths", pane.columnWidths_, sizeof(pane.columnWidths_));
            return 0;
        }
        if (notice->hwndFrom != pane.list_ || notice->code != LVN_GETDISPINFOW) break;
        auto& cell = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
        if (!(cell.mask & LVIF_TEXT) || static_cast<size_t>(cell.iItem) >= pane.entries_.size()) break;
        const auto& entry = pane.entries_[cell.iItem];
        if (cell.iSubItem == 0) lstrcpynW(cell.pszText, entry.name.c_str(), cell.cchTextMax);
        else {
            wchar_t size[32]{};
            if (!entry.directory) swprintf_s(size, L"%llu", static_cast<unsigned long long>(entry.bytes));
            lstrcpynW(cell.pszText, size, cell.cchTextMax);
        }
        return 0;
    }
    case WM_NCDESTROY:
        pane.window_ = pane.list_ = nullptr;
        RemoveWindowSubclass(window, subclass, id);
        break;
    }
    return DefSubclassProc(window, msg, wp, lp);
}
}
