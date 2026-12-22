#include "Fw3Ui.hpp"
#include "Fw3Tabs.hpp"
#include "Fw3Data.hpp"
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwchar>
#include <string_view>

#pragma comment(lib, "shell32.lib")

namespace {

namespace ui = fw3::ui;
namespace space = fw3::ui::space;
namespace metrics = fw3::ui::metrics;

constexpr wchar_t windowClass[] = L"FW3.UI.Core.Preview";
constexpr int initialWidth = 840, initialHeight = 560;
constexpr int minimumWidth = 680, minimumHeight = 520;
constexpr UINT_PTR workTimer = 1;
constexpr int searchTop = 135, tableTop = 183;
enum Control { themeId = 100, searchLabelId, searchId, clearId, filesId, progressId, workId,
               focusSearchId, headingId, countId, workLabelId, workStateId };

struct File {
    const wchar_t* name;
    const wchar_t* type;
    const wchar_t* size;
    unsigned kib;
};

constexpr File files[]{
    {L"가이드.pdf", L"PDF", L"284 KB", 284},
    {L"디자인 시안.png", L"PNG", L"1.2 MB", 1200},
    {L"문서 백업.zip", L"ZIP", L"8.4 MB", 8400},
    {L"변경 이력.txt", L"TXT", L"4 KB", 4},
    {L"사진 모음.7z", L"7Z", L"42.8 MB", 42800},
    {L"프로젝트 목록.csv", L"CSV", L"16 KB", 16},
};

struct Layout {
    int width, height;
    [[nodiscard]] int right() const noexcept { return width - space::page; }
    [[nodiscard]] int work_top() const noexcept { return height - 100; }
    [[nodiscard]] int list_bottom() const noexcept { return work_top() - space::xl; }
    [[nodiscard]] RECT input(const ui::Context& c) const noexcept {
        return c.rect(space::page, searchTop, right() - 104, searchTop + space::control);
    }
};

class Preview {
public:
    HWND window = nullptr;
    HWND search = nullptr;

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) noexcept;
    int verify() noexcept;

private:
    ui::Context core;
    ui::Theme theme = ui::Theme::light;
    HWND themeButton = nullptr, label = nullptr, clear = nullptr, list = nullptr;
    HWND heading = nullptr, countLabel = nullptr, workLabel = nullptr, workState = nullptr;
    HWND progress = nullptr, work = nullptr;
    ui::DetailImages fileIcons;
    UINT iconDpi = 0;
    int sortColumn = 0;
    int columnWidths[3]{0, 112, 114};
    bool ascending = true;
    bool running = false;
    int percent = 0;
    int visibleFiles = 0;
    ULONGLONG started = 0;
    const wchar_t* workStatus = L"대기 중";
    ui::Status workTone = ui::Status::normal;

    [[nodiscard]] Layout dimensions() const noexcept;
    LRESULT message(UINT message, WPARAM wp, LPARAM lp) noexcept;
    bool create_controls() noexcept;
    HWND child(DWORD style, const wchar_t* klass, const wchar_t* text, Control id) const noexcept;
    void update_style() noexcept;
    void update_icons() noexcept;
    void layout(Layout grid) noexcept;
    void render(HDC dc) const noexcept;
    void update_files() noexcept;
    void sort_by(int column) noexcept;
    void focus_search() const noexcept;
    void toggle_theme() noexcept;
    void toggle_work() noexcept;
    void set_work(int value, const wchar_t* status, ui::Status tone) noexcept;
    void stop_work(bool done) noexcept;
};

Layout Preview::dimensions() const noexcept {
    RECT client{};
    GetClientRect(window, &client);
    return {core.dip(client.right), core.dip(client.bottom)};
}

HWND Preview::child(DWORD style, const wchar_t* klass, const wchar_t* text, Control id) const noexcept {
    return CreateWindowExW(0, klass, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                           window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
}

bool Preview::create_controls() noexcept {
    themeButton = child(WS_TABSTOP, WC_BUTTONW, L"어두운 테마", themeId);
    heading = child(SS_LEFT | SS_CENTERIMAGE, WC_STATICW, L"파일 작업", headingId);
    label = child(WS_GROUP | SS_LEFT | SS_CENTERIMAGE, WC_STATICW, L"파일 이름 검색", searchLabelId);
    search = child(WS_TABSTOP | ES_AUTOHSCROLL, WC_EDITW, L"", searchId);
    clear = child(WS_TABSTOP | BS_OWNERDRAW, WC_BUTTONW, L"지우기", clearId);
    list = child(WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS,
                 WC_LISTVIEWW, L"", filesId);
    countLabel = child(SS_RIGHT | SS_CENTERIMAGE, WC_STATICW, L"", countId);
    workLabel = child(SS_LEFT | SS_CENTERIMAGE, WC_STATICW, L"작업 미리보기", workLabelId);
    workState = child(SS_LEFT | SS_CENTERIMAGE, WC_STATICW, workStatus, workStateId);
    progress = child(PBS_SMOOTH, PROGRESS_CLASSW, L"", progressId);
    work = child(WS_TABSTOP | BS_OWNERDRAW, WC_BUTTONW, L"작업 실행", workId);
    if (!themeButton || !heading || !label || !search || !clear || !list || !countLabel ||
        !workLabel || !workState || !progress || !work) return false;
    if (!ui::style_tool_button(themeButton, core, ui::ToolIcon::theme) ||
        !ui::style_button(clear, ui::Button::secondary) ||
        !ui::style_button(work, ui::Button::primary)) return false;

    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    const wchar_t* names[]{L"이름", L"형식", L"크기"};
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_FMT;
        column.pszText = const_cast<wchar_t*>(names[i]);
        column.fmt = i == 2 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        if (ListView_InsertColumn(list, i, &column) == -1) return false;
    }
    SendMessageW(search, EM_SETLIMITTEXT, 255, 0);
    SendMessageW(progress, PBM_SETRANGE32, 0, 100);
    update_style();
    ascending = false;
    sort_by(0);
    return true;
}

void Preview::update_icons() noexcept {
    if (iconDpi == core.dpi() || !fileIcons.reset(list, core.dpi())) return;
    const int icon = core.px(metrics::fileIcon);
    constexpr SHSTOCKICONID types[]{SIID_DOCNOASSOC, SIID_ZIPFILE};
    for (const auto type : types) {
        SHSTOCKICONINFO stock{};
        stock.cbSize = sizeof(stock);
        const UINT flags = SHGSI_ICON | (icon > metrics::fileIcon ? SHGSI_LARGEICON : SHGSI_SMALLICON);
        if (FAILED(SHGetStockIconInfo(type, flags, &stock))) break;
        const auto index = fileIcons.add(stock.hIcon);
        DestroyIcon(stock.hIcon);
        if (index < 0) break;
    }
    iconDpi = core.dpi();
}

void Preview::update_style() noexcept {
    core.apply_window_theme(window);
    for (const HWND control : {themeButton, search, clear, work}) core.set_font(control);
    for (const HWND control : {label, workLabel}) core.set_font(control, ui::Type::strong);
    for (const HWND control : {countLabel, workState}) core.set_font(control, ui::Type::caption);
    core.set_font(heading, ui::Type::title);
    SendMessageW(search, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    (void)ui::style_list(core, list);
    update_icons();
    ui::style_compact_progress(core,progress);
    core.release_previous_fonts();
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void Preview::layout(Layout grid) noexcept {
    if (!work || !grid.width || !grid.height) return;
    const int right = grid.right();
    const int margin = space::page;
    const int bottom = grid.list_bottom();
    const int operation = grid.work_top();

    constexpr int top = (54 - metrics::toolbarButton) / 2;
    ui::place(themeButton, core.rect(right - 112, top, right, top + metrics::toolbarButton));
    ui::place(heading, core.rect(margin, 70, right, 100));
    ui::place(label, core.rect(margin, 109, margin + 240, 131));
    ui::place(countLabel, core.rect(right - 128, 109, right, 131));
    ui::place(search, core.rect(margin + space::sm + metrics::commandIcon + space::xs, searchTop + 8,
                               right - 104 - space::md, searchTop + space::control - 5));
    ui::place(clear, core.rect(right - 92, searchTop, right, searchTop + space::control));
    ui::place(list, core.rect(margin + 1, tableTop + 1, right - 1, bottom - 1));
    ui::place(workLabel, core.rect(margin + 16, operation + 11, right - 154, operation + 34));
    ui::place(workState, core.rect(margin + 16, operation + 35, right - 240, operation + 56));
    ui::place(progress, core.rect(margin + space::lg, operation + 65, right - 154, operation + 72));
    ui::place(work, core.rect(right - 132, operation + 26, right - 16, operation + 26 + space::control));

    const int tableWidth = core.px(right - 1) - core.px(margin + 1);
    const int typeWidth = core.px(columnWidths[1]), sizeWidth = core.px(columnWidths[2]);
    const int nameWidth = columnWidths[0] ? core.px(columnWidths[0]) :
        std::max(core.px(24), tableWidth - typeWidth - sizeWidth - core.px(3));
    ListView_SetColumnWidth(list, 0, nameWidth);
    ListView_SetColumnWidth(list, 1, typeWidth);
    ListView_SetColumnWidth(list, 2, sizeWidth);
    InvalidateRect(window, nullptr, FALSE);
}

void Preview::render(HDC dc) const noexcept {
    RECT client{};
    GetClientRect(window, &client);
    const auto grid = dimensions();
    const auto& c = core.colors();
    const int margin = space::page, right = grid.right(), y = grid.work_top();

    ui::fill(dc, client, c.canvas);
    ui::paint_toolbar(dc, core.rect(0, 0, grid.width, 54), core, {core.px(right - 120)});
    const auto mark = core.rect(margin, 15, margin + 36, 39);
    ui::fill(dc, mark, c.accent);
    core.text(dc, mark, L"FW3", ui::Type::caption, c.onAccent, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    core.text(dc, core.rect(margin + 48, 15, right - 130, 39), L"UI Core", ui::Type::strong, c.text);

    const auto input = grid.input(core);
    const bool focused = GetFocus() == search;
    ui::paint_toolbar_field(dc,input,core,focused,true);
    const auto table = core.rect(margin, tableTop, right, grid.list_bottom());
    ui::fill(dc, table, c.surface);
    ui::frame(dc, table, c.line, core.px(1));

    const auto card = core.rect(margin, y, right, y + 84);
    ui::fill(dc, card, c.surface);
    ui::frame(dc, card, c.line, core.px(1));
    wchar_t percentText[12]{};
    swprintf_s(percentText, L"%d%%", percent);
    core.text(dc, core.rect(right - 229, y + 35, right - 154, y + 56), percentText, ui::Type::caption, c.muted,
              DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}

void Preview::update_files() noexcept {
    wchar_t query[256]{};
    GetWindowTextW(search, query, static_cast<int>(std::size(query)));
    EnableWindow(clear, *query != L'\0');
    std::array<const File*, std::size(files)> matches{};
    size_t count = 0;
    for (const auto& file : files) {
        if (!*query || FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | NORM_IGNORECASE,
                                      file.name, -1, query, -1, nullptr, nullptr, nullptr, 0) >= 0)
            matches[count++] = &file;
    }
    const auto compare = [](const wchar_t* a, const wchar_t* b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a, -1, b, -1, nullptr, nullptr, 0) - CSTR_EQUAL;
    };
    std::sort(matches.begin(), matches.begin() + count, [&](const File* a, const File* b) {
        int order = 0;
        if (sortColumn == 1) order = compare(a->type, b->type);
        if (sortColumn == 2) order = (a->kib > b->kib) - (a->kib < b->kib);
        if (!order) order = compare(a->name, b->name);
        return ascending ? order < 0 : order > 0;
    });
    ListView_DeleteAllItems(list);
    for (size_t i = 0; i < count; ++i) {
        LVITEMW item{};
        item.mask = LVIF_TEXT | LVIF_IMAGE;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<wchar_t*>(matches[i]->name);
        const std::wstring_view type = matches[i]->type;
        item.iImage = type == L"ZIP" || type == L"7Z" ? 1 : 0;
        const int row = ListView_InsertItem(list, &item);
        if (row < 0) continue;
        ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(matches[i]->type));
        ListView_SetItemText(list, row, 2, const_cast<wchar_t*>(matches[i]->size));
    }
    visibleFiles = ListView_GetItemCount(list);
    wchar_t countText[32]{};
    swprintf_s(countText, L"%d개 항목", visibleFiles);
    SetWindowTextW(countLabel, countText);
}

void Preview::sort_by(int column) noexcept {
    if (column < 0 || column > 2) return;
    ascending = column == sortColumn ? !ascending : true;
    sortColumn = column;
    const auto header = ListView_GetHeader(list);
    for (int i = 0; i < 3; ++i) {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        if (!Header_GetItem(header, i, &item)) continue;
        item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == sortColumn) item.fmt |= ascending ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(header, i, &item);
    }
    update_files();
}

void Preview::focus_search() const noexcept {
    SetFocus(search);
    SendMessageW(search, EM_SETSEL, 0, -1);
}

void Preview::toggle_theme() noexcept {
    const auto next = theme == ui::Theme::light ? ui::Theme::dark : ui::Theme::light;
    if (!core.update_resources(core.dpi(), next)) return;
    theme = next;
    SetWindowTextW(themeButton, theme == ui::Theme::dark ? L"밝은 테마" : L"어두운 테마");
    update_style();
}

void Preview::toggle_work() noexcept {
    if (running) {
        stop_work(false);
    } else if (SetTimer(window, workTimer, 36, nullptr)) {
        running = true;
        started = GetTickCount64();
        SetWindowTextW(work, L"취소");
        set_work(0, L"처리 중", ui::Status::normal);
    }
}

void Preview::set_work(int value, const wchar_t* status, ui::Status tone) noexcept {
    percent = value;
    workTone = tone;
    if (std::wstring_view(workStatus) != status) {
        workStatus = status;
        SetWindowTextW(workState, status);
    }
    SendMessageW(progress, PBM_SETPOS, value, 0);
    const auto grid = dimensions();
    const auto area = core.rect(grid.right() - 229, grid.work_top() + 35, grid.right() - 154, grid.work_top() + 56);
    InvalidateRect(window, &area, FALSE);
}

void Preview::stop_work(bool done) noexcept {
    KillTimer(window, workTimer);
    running = false;
    SetWindowTextW(work, L"작업 실행");
    if (done) set_work(100, L"완료", ui::Status::positive);
    else set_work(0, L"취소됨", ui::Status::normal);
}

LRESULT Preview::message(UINT message, WPARAM wp, LPARAM lp) noexcept {
    switch (message) {
    case WM_CREATE:
        return core.update_resources(GetDpiForWindow(window), theme) && create_controls() ? 0 : -1;
    case WM_GETMINMAXINFO: {
        const auto dpi = GetDpiForWindow(window);
        const auto size = ui::window_size(window, dpi ? dpi : ui::baseDpi, minimumWidth, minimumHeight);
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {size.cx, size.cy};
        return 0;
    }
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) layout(dimensions());
        return 0;
    case WM_DPICHANGED:
        if (core.update_resources(HIWORD(wp), theme)) update_style();
        ui::apply_dpi_rect(window, *reinterpret_cast<const RECT*>(lp));
        layout(dimensions());
        return 0;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
        if (work && core.update_resources(core.dpi(), theme)) {
            // Keep child theme settings stable while handling a theme notification.
            core.apply_window_theme(window);
            (void)ui::style_list(core, list);

            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN: {
        const auto area = dimensions().input(core);
        const POINT cursor{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (PtInRect(&area, cursor)) { SetFocus(search); return 0; }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        render(dc);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DRAWITEM:
        if (ui::draw_button(core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_CTLCOLOREDIT:
        return reinterpret_cast<LRESULT>(ui::edit_colors(core, reinterpret_cast<HDC>(wp)));
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto control = reinterpret_cast<HWND>(lp);
        const auto& colors = core.colors();
        const auto foreground = control == workState ? core.status_color(workTone) :
                                control == countLabel ? colors.muted : colors.text;
        const auto background = control == workLabel || control == workState ? colors.surface : colors.canvas;
        SetTextColor(dc, foreground);
        SetBkColor(dc, background);
        SetDCBrushColor(dc, background);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_NOTIFY: {
        const auto* note = reinterpret_cast<const NMHDR*>(lp);
        if (ui::report_column_resize(core, list, *note, columnWidths, std::size(columnWidths))) return 0;
        if (note->hwndFrom != list) break;
        if (note->code == LVN_COLUMNCLICK) sort_by(reinterpret_cast<const NMLISTVIEW*>(lp)->iSubItem);
        if (note->code == LVN_GETEMPTYMARKUP) {
            auto& empty = *reinterpret_cast<NMLVEMPTYMARKUP*>(lp);
            empty.dwFlags = EMF_CENTERED;
            lstrcpynW(empty.szMarkup, L"검색 결과가 없습니다.", static_cast<int>(std::size(empty.szMarkup)));
            return TRUE;
        }
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case searchId:
            if (HIWORD(wp) == EN_CHANGE) update_files();
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) {
                const auto area = dimensions().input(core);
                InvalidateRect(window, &area, FALSE);
            }
            return 0;
        case focusSearchId: focus_search(); return 0;
        case themeId: toggle_theme(); return 0;
        case clearId: focus_search(); SetWindowTextW(search, L""); return 0;
        case workId: toggle_work(); return 0;
        }
        break;
    case WM_TIMER:
        if (wp == workTimer && running) {
            const auto elapsed = GetTickCount64() - started;
            if (elapsed >= 2400) stop_work(true);
            else set_work(static_cast<int>(elapsed / 24), L"처리 중", ui::Status::normal);
            return 0;
        }
        break;
    case WM_DESTROY:
        KillTimer(window, workTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

LRESULT CALLBACK Preview::window_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) noexcept {
    if (message == WM_NCCREATE) {
        auto* preview = static_cast<Preview*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        preview->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(preview));
    }
    auto* preview = reinterpret_cast<Preview*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return preview ? preview->message(message, wp, lp) : DefWindowProcW(hwnd, message, wp, lp);
}

bool verify_grip(const ui::Context& core) noexcept {
    const auto dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    const RECT area{0,0,ui::ToolbarLayout::grip_width(core),core.px(32)};
    const auto bitmap = CreateBitmap(area.right,area.bottom,1,1,nullptr);
    const auto original = bitmap ? SelectObject(dc,bitmap) : nullptr;
    bool matches = false;
    if (original && original != HGDI_ERROR) {
        ui::fill(dc,area,RGB(0,0,0));
        ui::ToolbarLayout::paint_grip(dc,area,core,RGB(255,255,255));
        const LONG dot = core.px(2);
        const LONG step = core.px(4);
        matches = true;
        for (LONG y = 0; y < area.bottom && matches; ++y) {
            const LONG dy = y - (area.bottom - dot + 1) / 2;
            const bool row = (dy >= -step && dy < -step + dot) || (dy >= 0 && dy < dot) ||
                             (dy >= step && dy < step + dot);
            for (LONG x = 0; x < area.right; ++x) {
                const LONG dx = x - (area.right - dot + 1) / 2;
                const auto expected = row && dx >= 0 && dx < dot ? RGB(255,255,255) : RGB(0,0,0);
                if (GetPixel(dc,x,y) != expected) { matches = false; break; }
            }
        }
        SelectObject(dc,original);
    }
    if (bitmap) DeleteObject(bitmap);
    DeleteDC(dc);
    return matches;
}

bool verify_toolbar_frame(HWND parent, const ui::Context& core) noexcept {
    if (core.high_contrast()) return true; // System contrast keeps a permanent frame.
    const auto row = core.rect(0, 0, 160, ui::metrics::toolbarRow);
    const auto host = CreateWindowW(WC_STATICW, L"", WS_CHILD, 0, 0, row.right, row.bottom,
                                    parent, nullptr, nullptr, nullptr);
    if (!host) return false;
    ui::ToolbarLayout toolbar;
    toolbar.attach(host, core, nullptr);
    toolbar.place(row, {{{nullptr, 96}}});
    const RECT group = toolbar.group(0);
    const auto screen = GetDC(host);
    const auto dc = CreateCompatibleDC(screen);
    const auto bitmap = CreateCompatibleBitmap(screen, row.right, row.bottom);
    const auto original = dc && bitmap ? SelectObject(dc, bitmap) : nullptr;
    bool ok = false;
    if (original && original != HGDI_ERROR) {
        const auto edge = [&] {
            ui::paint_toolbar(dc, row, core, {});
            toolbar.paint(dc);
            return GetPixel(dc, (group.left + group.right) / 2, group.top);
        };
        const auto idle = edge();
        SendMessageW(host, WM_MOUSEMOVE, 0, MAKELPARAM(group.left + core.px(3), row.bottom / 2));
        const auto hover = edge();
        SendMessageW(host, WM_MOUSELEAVE, 0, 0);
        ok = idle == core.colors().subtle && hover != idle && edge() == idle;
        const auto field = core.rect(0,0,100,24);
        for (bool focus : {false,true}) {
            ui::paint_toolbar_field(dc,field,core,focus,false);
            const auto outline = GetPixel(dc,field.right/2,0);
            ok &= outline != core.colors().surface && outline != CLR_INVALID;
            for (int y=0; y<field.bottom/2; ++y) {
                for (int x=0; x<field.right/2; ++x) {
                    const auto pixel = GetPixel(dc,x,y);
                    ok &= pixel == GetPixel(dc,field.right-1-x,y) && pixel == GetPixel(dc,x,field.bottom-1-y);
                }
            }
        }
        const auto button = CreateWindowW(WC_BUTTONW,L"Mode",WS_CHILD|WS_VISIBLE|BS_CHECKBOX,
            0,0,row.right,row.bottom,host,nullptr,nullptr,nullptr);
        ok &= button && ui::style_tool_button(button,core,ui::ToolIcon::none,ui::ToolLabel::segment);
        if (button) {
            const auto render = [&](bool checked) {
                Button_SetCheck(button,checked ? BST_CHECKED : BST_UNCHECKED);
                SendMessageW(button,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
            };
            render(true);
            const int barTop = row.bottom-core.px(metrics::activeBarHeight);
            for (int y=barTop-core.px(metrics::activeBarGap);y<row.bottom;++y) {
                const auto color = y<barTop ? core.colors().subtle : core.colors().accent;
                ok &= GetPixel(dc,0,y)==color && GetPixel(dc,row.right-1,y)==color;
            }
            for (bool fieldStyle : {false,true}) {
                ok &= ui::style_tool_button(button,core,ui::ToolIcon::none,ui::ToolLabel::toggle,fieldStyle);
                const int left = core.px(fieldStyle ? 6 : space::xs);
                const int width = core.px(23);
                const int center = core.px(3)+core.px(7)/2;
                for (bool checked : {false,true}) {
                    render(checked);
                    const auto track = GetPixel(dc,left+width/2,row.bottom/2);
                    const auto dot = GetPixel(dc,left+(checked ? width-center : center),row.bottom/2);
                    ok &= track==(checked ? core.colors().accent : core.colors().surface);
                    ok &= dot==(checked ? core.colors().onAccent : core.colors().muted);
                }
            }
            DestroyWindow(button);
        }
        SelectObject(dc, original);
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    ReleaseDC(host, screen);
    DestroyWindow(host);
    return ok;
}

bool verify_document_tabs(HWND parent, const ui::Context& core) noexcept {
    ui::Tabs tabs;
    if (!tabs.create(parent,GetModuleHandleW(nullptr),940,core)) return false;
    const auto hwnd = tabs.window();
    const int width = core.px(340), height = core.px(ui::tab_strip_height);
    ui::place(hwnd,{0,0,width,height});
    const auto screen = GetDC(hwnd);
    const auto dc = CreateCompatibleDC(screen);
    const auto bitmap = CreateCompatibleBitmap(screen,width,height);
    const auto old = dc && bitmap ? SelectObject(dc,bitmap) : nullptr;
    const bool ok = old && old != HGDI_ERROR && [&] {
        if (!tabs.insert(0,L"Document") || !tabs.insert(1,L"Second")) return false;
        tabs.select(0);
        RECT tab{};
        if (!TabCtrl_GetItemRect(hwnd,0,&tab)) return false;
        const auto paint = [&] { SendMessageW(hwnd,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT); };
        const int x = tab.right-core.px(10)-core.px(20)/2;
        const int barTop = height-core.px(metrics::activeBarHeight);
        const int faceBottom = barTop-core.px(metrics::activeBarGap);
        const int faceHeight = faceBottom-core.px(space::xs/2);
        const int y = core.px(space::xs/2)+faceHeight/2;
        const auto point = MAKELPARAM(x,y);
        if (!core.high_contrast()) {
            for (auto status : {ui::TabStatus::modified,ui::TabStatus::saved}) {
                tabs.update(0,L"Document",status);
                paint();
                for (int row=faceBottom; row<height; ++row) {
                    const auto expected = row<barTop ? core.colors().canvas : core.colors().accent;
                    if (GetPixel(dc,tab.left,row)!=expected || GetPixel(dc,x,row)!=expected ||
                        GetPixel(dc,tab.right-1,row)!=expected) return false;
                }
                const auto color = status == ui::TabStatus::saved ? core.colors().positive : core.colors().error;
                const int right = tab.right-core.px(1), top = core.px(space::xs/2)+core.px(1);
                const int y0 = core.px(space::xs/2);
                if (GetPixel(dc,tab.right-1,y0) != GetPixel(dc,tab.right-core.px(16),y0) ||
                    GetPixel(dc,tab.left,y0) != core.colors().canvas ||
                    GetPixel(dc,right-1,top) != color ||
                    GetPixel(dc,right-core.px(6),top+core.px(6)) == color) return false;
            }
            const int edge = x-core.px(9);
            const auto face = GetPixel(dc,edge,y);
            SendMessageW(hwnd,WM_MOUSEMOVE,0,point);
            paint();
            if (GetPixel(dc,edge,y) != face) return false;
            const int size = core.px(ui::metrics::commandIcon);
            const int left = tab.right-core.px(10)-core.px(20)+(core.px(20)-size)/2;
            const int top = core.px(space::xs/2)+(faceHeight-core.px(20))/2+
                            (core.px(20)-size)/2;
            bool ink = false;
            for (int j=0; j<size; ++j) for (int i=0; i<size; ++i) {
                const auto pixel = GetPixel(dc,left+i,top+j);
                ink |= pixel != face;
                if (pixel != GetPixel(dc,left+size-1-i,top+j) ||
                    pixel != GetPixel(dc,left+i,top+size-1-j)) return false;
            }
            if (!ink) return false;
        }
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,point);
        if (GetCapture() != hwnd || !tabs.insert(0,L"Inserted") || GetCapture() == hwnd) return false;
        tabs.select(0);
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,point);
        if (GetCapture() != hwnd) return false;
        SendMessageW(hwnd,WM_CANCELMODE,0,0);
        return GetCapture() != hwnd;
    }();
    if (old && old != HGDI_ERROR) SelectObject(dc,old);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    ReleaseDC(hwnd,screen);
    DestroyWindow(hwnd);
    return ok;
}

int Preview::verify() noexcept {
    if (visibleFiles != static_cast<int>(std::size(files))) return 10;
    SetWindowTextW(search, L"zip");
    if (visibleFiles != 1 || !IsWindowEnabled(clear)) return 11;
    SetWindowTextW(search, L"없는 파일");
    if (visibleFiles != 0) return 12;
    SetWindowTextW(search, L"");
    if (visibleFiles != static_cast<int>(std::size(files)) || IsWindowEnabled(clear)) return 13;
    sort_by(2);
    wchar_t name[40]{};
    ListView_GetItemText(list, 0, 0, name, static_cast<int>(std::size(name)));
    if (std::wstring_view(name) != L"변경 이력.txt") return 14;
    toggle_work();
    if (!running) return 15;
    set_work(41, L"처리 중", ui::Status::normal);
    if (SendMessageW(progress, PBM_GETPOS, 0, 0) != 41) return 16;
    toggle_work();
    if (running || percent != 0) return 17;
    SendMessageW(themeButton, BM_CLICK, 0, 0);
    if (theme != ui::Theme::dark) return 18;

    constexpr UINT dpis[]{96, 120, 144, 168, 192, 240, 288};
    for (const auto dpi : dpis) {
        ui::Context light;
        if (!light.update_resources(dpi, ui::Theme::light) || !verify_toolbar_frame(window, light)) return 47;
        if (!core.update_resources(dpi, theme)) return 20;
        if (!verify_toolbar_frame(window, core)) return 48;
        if (!verify_document_tabs(window,light) || !verify_document_tabs(window,core)) return 49;
        if (!verify_grip(core)) return 45;
        update_style();
        for (const Layout grid : {Layout{minimumWidth, minimumHeight}, Layout{initialWidth, initialHeight}}) {
            layout(grid);
            const auto bounds = [&](HWND control) {
                RECT r{};
                GetWindowRect(control, &r);
                MapWindowPoints(HWND_DESKTOP, window, reinterpret_cast<POINT*>(&r), 2);
                return r;
            };
            const auto searchBounds = bounds(search);
            const auto input = grid.input(core);
            const auto clearBounds = bounds(clear);
            const auto listBounds = bounds(list);
            const auto barBounds = bounds(progress);
            const auto buttonBounds = bounds(work);
            const auto themeBounds = bounds(themeButton);
            constexpr int themeTop = (54 - metrics::toolbarButton) / 2;
            if (themeBounds.top != core.px(themeTop) ||
                themeBounds.bottom != core.px(themeTop + metrics::toolbarButton) ||
                themeBounds.right != core.px(grid.right())) return 27;
            if (searchBounds.left <= input.left || searchBounds.right >= input.right ||
                searchBounds.top <= input.top || searchBounds.bottom >= input.bottom) return 21;
            if (clearBounds.left <= input.right || clearBounds.right != core.px(grid.right()) ||
                listBounds.top <= clearBounds.bottom || listBounds.bottom >= barBounds.top ||
                barBounds.right >= buttonBounds.left || buttonBounds.bottom >= core.px(grid.height)) return 22;
        }
        LOGFONTW font{};
        if (!GetObjectW(core.font(), sizeof(font), &font) || font.lfHeight != -ui::scale(metrics::bodyText, dpi)) return 23;
        RECT first{}, second{}, header{};
        if (!ListView_GetItemRect(list, 0, &first, LVIR_BOUNDS) ||
            !ListView_GetItemRect(list, 1, &second, LVIR_BOUNDS) ||
            second.top - first.top != core.px(metrics::detailsRow)) return 24;
        if (!GetWindowRect(ListView_GetHeader(list), &header) ||
            header.bottom - header.top != core.px(metrics::detailsHeader)) return 25;
        int icon{}, slot{};
        if (!ImageList_GetIconSize(fileIcons.get(), &icon, &slot) || icon != core.px(metrics::fileIcon) ||
            ImageList_GetImageCount(fileIcons.get()) != 2) return 26;

        ui::ToolbarLayout toolbar;
        const auto host = CreateWindowW(WC_STATICW, L"", WS_CHILD, 0, 0, 0, 0, window, nullptr, nullptr, nullptr);
        if (!host) return 28;
        toolbar.attach(host, core, L"FW3 UiPreview\\Verification");
        const ui::ToolbarLayout::Group command{{nullptr, 100}};
        const ui::ToolbarLayout::Group searchGroup{{nullptr, 120}, {nullptr, 28}};
        toolbar.place(core.rect(40, 4, 180, 32), {command, command, {}, command, searchGroup},
                      core.px(8), core.px(275));
        const bool wrapped = toolbar.rows() == 3 && toolbar.group(1).left == core.px(8) &&
            toolbar.item(4, 0).top == core.px(4) + core.px(72) &&
            toolbar.group(4).right <= core.px(275);
        toolbar.place(core.rect(40, 4, 680, 32), {command, command, {}, command, searchGroup},
                      core.px(8), core.px(680));
        const bool wide = toolbar.rows() == 1 && toolbar.item(4, 0).top == core.px(4);
        toolbar.place(core.rect(40, 76, 180, 104), {command, command, {}, command, searchGroup},
                      core.px(8), core.px(275), true);
        const auto last = toolbar.group(4);
        const bool bottom = toolbar.rows() == 3 && last.bottom == core.px(104) + core.px(2);
        // Some hosts supply the whole toolbar row, including its separator.
        const auto button = CreateWindowW(WC_BUTTONW,L"",WS_CHILD,0,0,0,0,host,nullptr,nullptr,nullptr);
        const int row = core.px(metrics::toolbarRow);
        bool contained = button != nullptr;
        for (const bool docked : {false,true}) {
            toolbar.place({0,row,core.px(150),2*row}, {command,{{button,118}}},0,core.px(150),docked);
            RECT actual{};
            GetWindowRect(button,&actual);
            MapWindowPoints(HWND_DESKTOP,host,reinterpret_cast<POINT*>(&actual),2);
            const auto group = toolbar.group(1), item = toolbar.item(1,0);
            const auto top = docked ? row : 2*row;
            contained = contained && toolbar.rows() == 2 && EqualRect(&actual,&item) &&
                item.bottom-item.top == core.px(metrics::toolbarButton) &&
                group.top >= top+core.px(1) && group.bottom <= top+row-core.px(1);
        }
        DestroyWindow(host);
        if (!contained) return 46;
        if (!wrapped || !wide || !bottom) return 29;
    }
    wchar_t tempPath[MAX_PATH]{};
    struct PreferenceFile {
        wchar_t path[MAX_PATH]{};
        ~PreferenceFile() { if (path[0]) DeleteFileW(path); }
    } preference;
    const auto length = GetTempPathW(MAX_PATH,tempPath);
    if (!length || length >= MAX_PATH || !GetTempFileNameW(tempPath,L"fw3",0,preference.path)) return 42;
    const auto file = CreateFileW(preference.path,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,0,nullptr);
    if (file == INVALID_HANDLE_VALUE) return 42;
    const DWORD saved[]{3,0,1,2,4,5,6,7,1000};
    DWORD written{};
    const bool seeded = WriteFile(file,saved,sizeof(saved),&written,nullptr) && written == sizeof(saved);
    CloseHandle(file);
    if (!seeded) return 42;

    ui::ToolbarLayout toolbar;
    const auto host = CreateWindowW(WC_STATICW,L"",WS_CHILD,0,0,0,0,window,nullptr,nullptr,nullptr);
    if (!host) return 43;
    toolbar.attach_file(host,core,preference.path);
    const auto area = core.rect(8,4,440,32);
    const ui::ToolbarLayout::Group command{{nullptr,80}};
    toolbar.place(area,{command,command,command,command});
    const bool restored = toolbar.group(3).left < toolbar.group(0).left;
    toolbar.place(area,{command,command});
    const auto hidden = toolbar.group(3);
    const bool visibleOrder = toolbar.group(0).left < toolbar.group(1).left && IsRectEmpty(&hidden);
    toolbar.place(area,{command,command,command,command});
    const bool preserved = toolbar.group(3).left < toolbar.group(0).left;
    toolbar.place(area,{command,command});
    const auto first = toolbar.group(0);
    const auto second = toolbar.group(1);
    const auto y = (first.top + first.bottom) / 2;
    SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(first.left + core.px(3),y));
    SendMessageW(host,WM_LBUTTONUP,0,MAKELPARAM(second.right - 1,y));
    toolbar.place(area,{command,command,command,command});
    const bool reordered = toolbar.group(3).left < toolbar.group(1).left &&
        toolbar.group(1).left < toolbar.group(0).left;
    DestroyWindow(host);
    return restored && visibleOrder && preserved && reordered ? 0 : 44;
}

// Exercise the native modal menu loop and its queued dismissal input without
// injecting desktop input or moving the user's cursor.
struct MenuCheck {
    ui::Context core;
    HWND button{}, other{}, replay{};
    UINT press{};
    bool posted{}, timedOut{};
    int opened{}, exited{};

    static LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR, DWORD_PTR data) noexcept {
        auto& check = *reinterpret_cast<MenuCheck*>(data);
        if (msg == WM_COMMAND && HWND(lp) == check.button && HIWORD(wp) == BN_CLICKED) {
            const auto menu = CreatePopupMenu();
            if (!menu) return 0;
            AppendMenuW(menu,MF_STRING,1,L"Menu test");
            RECT anchor{};
            GetWindowRect(check.button,&anchor);
            ++check.opened;
            if (SetTimer(hwnd,1,1000,nullptr)) {
                ui::track_popup_menu(check.core,menu,TPM_LEFTALIGN,anchor.left,anchor.bottom,hwnd);
                KillTimer(hwnd,1);
            }
            DestroyMenu(menu);
            return 0;
        }
        if (msg == WM_ENTERIDLE && wp == MSGF_MENU && !check.posted) {
            check.posted = true;
            if (check.replay && check.press == WM_LBUTTONDOWN)
                PostMessageW(check.replay,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(5,5));
            else EndMenu();
        }
        if (msg == WM_TIMER && wp == 1) {
            check.timedOut = true;
            EndMenu();
        }
        if (msg == WM_EXITMENULOOP) {
            ++check.exited;
            // A double-click is classified on dispatch to the button.
            if (check.replay && check.press == WM_LBUTTONDBLCLK)
                PostMessageW(check.replay,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(5,5));
        }
        return DefSubclassProc(hwnd,msg,wp,lp);
    }
};

int verify_menu() {
    MenuCheck check;
    const auto host = CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP,
        40,40,200,48,nullptr,nullptr,nullptr,nullptr);
    if (!host) return 60;
    const auto run = [&]() -> int {
        if (!check.core.update_resources(GetDpiForWindow(host),ui::Theme::light) ||
            !SetWindowSubclass(host,MenuCheck::procedure,1,reinterpret_cast<DWORD_PTR>(&check))) return 61;
        const auto make = [&](int x) {
            return CreateWindowW(WC_BUTTONW,L"Menu",WS_CHILD|WS_VISIBLE,x,4,88,36,host,nullptr,nullptr,nullptr);
        };
        check.button = make(4);
        check.other = make(100);
        if (!check.other || !ui::style_tool_button(check.button,check.core,ui::ToolIcon::settings,
                                                   ui::ToolLabel::menu)) return 62;
        if (!ui::style_tool_button(check.other,check.core,ui::ToolIcon::folder,ui::ToolLabel::iconOnly)) return 66;
        const auto tip = reinterpret_cast<HWND>(GetPropW(host,L"FW3.Core.Tooltips"));
        const auto matches = [&](std::wstring_view expected) {
            wchar_t text[256]{};
            TTTOOLINFOW info{sizeof(info)};
            info.hwnd = host;
            info.uId = reinterpret_cast<UINT_PTR>(check.other);
            info.uFlags = TTF_IDISHWND;
            info.lpszText = text;
            SendMessageW(tip,TTM_GETTEXTW,std::size(text),reinterpret_cast<LPARAM>(&info));
            return expected == text && SendMessageW(tip,TTM_GETTOOLCOUNT,0,0) == 1;
        };
        if (!tip || !matches(L"Menu")) return 67;
        SetWindowTextW(check.other,L"&Open && edit");
        if (!matches(L"Open & edit")) return 68;
        ui::add_tooltip(check.other,L"Open (Ctrl+O)");
        if (!ui::style_tool_button(check.other,check.core,ui::ToolIcon::folder,ui::ToolLabel::iconMenu) ||
            !matches(L"Open (Ctrl+O)")) return 69;
        ShowWindow(host,SW_SHOWNOACTIVATE);
        for (auto target : {check.button,check.other,HWND{}}) {
            for (auto press : {WM_LBUTTONDOWN,WM_LBUTTONDBLCLK}) {
                check.replay = target;
                check.press = press;
                check.posted = false;
                SendMessageW(check.button,BM_CLICK,0,0);
                if (check.timedOut || !check.posted) return 65;
                MSG pending{};
                const bool queued = PeekMessageW(&pending,nullptr,WM_LBUTTONDOWN,WM_LBUTTONDBLCLK,PM_REMOVE) != FALSE;
                if (queued != (target == check.other) ||
                    (queued && (pending.hwnd != check.other || pending.message != check.press))) return 70 + check.opened;
            }
        }
        return check.opened == 6 && check.exited == 6 ? 0 : 64;
    };
    const int result = run();
    DestroyWindow(host);
    return result;
}

int verify_tool_paint() {
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,160,75,nullptr,nullptr,nullptr,nullptr);
    if(!host) return 30;
    ui::Context appearance;
    auto button=CreateWindowW(WC_BUTTONW,L"Toggle",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_AUTOCHECKBOX,
        8,8,130,48,host,nullptr,nullptr,nullptr);
    if(!button||!appearance.update_resources(GetDpiForWindow(host),ui::Theme::dark)||
       !ui::style_tool_button(button,appearance,ui::ToolIcon::settings,ui::ToolLabel::toggle,true)) {
        DestroyWindow(host);
        return 31;
    }
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto pixels=[&] {
        const auto dc=GetDC(button);
        std::uint64_t hash=0;
        if(dc) {
            GdiFlush();
            RECT r{};
            GetClientRect(button,&r);
            for(int y=3;y<r.bottom-3;y+=3) for(int x=3;x<r.right-3;x+=3)
                hash=hash*1099511628211ull+GetPixel(dc,x,y);
            ReleaseDC(button,dc);
        }
        return hash;
    };
    bool drewEarly=false;
    const auto verify=[&](auto mutate,bool changes=true) {
        InvalidateRect(button,nullptr,FALSE);
        UpdateWindow(button);
        const auto before=pixels();
        mutate();
        const bool deferred=before&&pixels()==before;
        UpdateWindow(button);
        drewEarly|=!deferred;
        return deferred&&(!changes||pixels()!=before);
    };
    int result=0;
    if(!verify([&]{SendMessageW(button,BM_SETCHECK,BST_CHECKED,0);})) result=32;
    else if(!verify([&]{EnableWindow(button,FALSE);})) result=33;
    else if(!verify([&]{EnableWindow(button,TRUE);})) result=34;
    else if(!verify([&]{SendMessageW(button,BM_SETSTATE,TRUE,0);})) result=35;
    else if(!verify([&]{SetWindowTextW(button,L"Updated");})) result=36;
    else if(SendMessageW(button,BM_GETCHECK,0,0)!=BST_CHECKED) result=37;
    else if(!verify([&]{SendMessageW(button,WM_THEMECHANGED,0,0);},false)) result=39;
    else if(!verify([&]{SendMessageW(button,BM_SETSTATE,FALSE,0);})) result=40;
    else if(!verify([&]{SendMessageW(button,BM_CLICK,0,0);})) result=41;
    else if(SendMessageW(button,BM_GETCHECK,0,0)!=BST_UNCHECKED) result=42;
    else if(GetUpdateRect(button,nullptr,FALSE)) result=43;
    else {
        SendMessageW(button,BM_SETCHECK,BST_UNCHECKED,0);
        SendMessageW(button,BM_SETSTATE,FALSE,0);
        SetWindowTextW(button,L"Updated");
        if(GetUpdateRect(button,nullptr,FALSE)) result=44;
    }
    ShowWindow(button,SW_HIDE);
    SetWindowTextW(button,L"Hidden");
    EnableWindow(button,FALSE);
    if(!result&&IsWindowVisible(button)) result=38;
    DestroyWindow(button);
    ui::DialogAppearance dialog(ui::Theme::dark);
    button=CreateWindowW(WC_COMBOBOXW,L"",WS_CHILD|WS_VISIBLE|CBS_DROPDOWNLIST,
                         8,8,130,100,host,nullptr,nullptr,nullptr);
    if (!button) result=80;
    if (!result) {
        dialog.apply(host,GetDpiForWindow(host));
        SendMessageW(button,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"First"));
        SendMessageW(button,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Second"));
        SendMessageW(button,CB_SETCURSEL,0,0);
        if (!dialog.core.high_contrast()) {
            UpdateWindow(button);
            const auto before = pixels();
            SendMessageW(button,CB_SETCURSEL,1,0);
            const auto immediate = pixels();
            UpdateWindow(button);
            const auto after = pixels();
            // A combo can synchronously finish painting on focus changes.
            // No intermediate native frame may be exposed.
            if (!before || before == after || (immediate != before && immediate != after)) result=81;
        }
    }
    DestroyWindow(host);
    return result+(drewEarly?100:0);
}

struct DividerProbe {
    bool horizontal{};
    int starts{}, moves{}, commits{}, cancels{}, delta{};
    static LRESULT CALLBACK proc(HWND owner,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
        if (msg == WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code == ui::pane_resize) {
            auto& probe = *reinterpret_cast<DividerProbe*>(data);
            const auto& event = *reinterpret_cast<const ui::PaneResize*>(lp);
            switch (event.phase) {
            case ui::PaneDrag::begin: ++probe.starts; break;
            case ui::PaneDrag::move: ++probe.moves; break;
            case ui::PaneDrag::commit: ++probe.commits; break;
            case ui::PaneDrag::cancel: ++probe.cancels; break;
            }
            probe.delta = event.delta;
            const auto d = event.delta;
            ui::place(event.header.hwndFrom,probe.horizontal ? RECT{180,42+d,216,48+d} : RECT{180+d,42,186+d,78});
            return 0;
        }
        return DefSubclassProc(owner,msg,wp,lp);
    }
};

int verify_controls(HWND host,const ui::Context& core) {
    const auto frame = RegisterWindowMessageW(L"FW3.UI.Core.AnimationFrame");
    const auto dispatch = [frame](HWND window) {
        const auto start = GetTickCount64();
        MSG msg{};
        while (GetTickCount64()-start < 600) {
            if (PeekMessageW(&msg,window,frame,frame,PM_REMOVE)) {
                DispatchMessageW(&msg);
                UpdateWindow(window);
                return true;
            }
            Sleep(1);
        }
        return false;
    };
    for (const auto direction : {ui::DividerDirection::vertical,ui::DividerDirection::horizontal}) {
        DividerProbe probe{direction == ui::DividerDirection::horizontal};
        const auto bar = ui::create_pane_divider(host,core,direction);
        if (!bar || !SetWindowSubclass(host,DividerProbe::proc,1,reinterpret_cast<DWORD_PTR>(&probe))) return 120;
        ui::place(bar,probe.horizontal ? RECT{180,42,216,48} : RECT{180,42,186,78});
        const auto point = [&](int d) { return probe.horizontal ? MAKELPARAM(6,2+d) : MAKELPARAM(2+d,6); };
        UpdateWindow(bar);
        const auto dc = GetDC(bar);
        const bool grip = GetPixel(dc,probe.horizontal?18:2,probe.horizontal?2:18) == core.colors().muted;
        ReleaseDC(bar,dc);
        SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,point(0));
        for (int i=1;i<=120;++i) SendMessageW(bar,WM_MOUSEMOVE,MK_LBUTTON,point(i/5));
        const bool coalesced = dispatch(bar) && probe.moves == 1 && probe.delta == 24;
        SendMessageW(bar,WM_MOUSEMOVE,MK_LBUTTON,point(28));
        SendMessageW(bar,WM_LBUTTONUP,0,point(-40));
        const bool committed = probe.delta == -16 && probe.commits == 1 && GetCapture() != bar;
        SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,point(0));
        SendMessageW(bar,WM_MOUSEMOVE,MK_LBUTTON,point(32));
        SendMessageW(bar,WM_CANCELMODE,0,0);
        RemoveWindowSubclass(host,DividerProbe::proc,1);
        DestroyWindow(bar);
        if (!grip || !coalesced || !committed || probe.starts!=2 || probe.cancels!=1 || probe.delta) return 121;
    }

    for (const auto kind : {ui::TabKind::documents,ui::TabKind::sections}) {
        ui::Tabs tabs;
        if (!tabs.create(host,GetModuleHandleW(nullptr),991,core,kind)) return 122;
        const auto hwnd = tabs.window();
        struct Close { HWND w; ~Close() { DestroyWindow(w); } } close{hwnd};
        ui::place(hwnd,{0,40,510,74});
        for (int i=0;i<3;++i) if (!tabs.insert(i,L"Tab")) return 123;
        tabs.select(0);
        UpdateWindow(hwnd);
        RECT first{},last{};
        TabCtrl_GetItemRect(hwnd,0,&first);
        TabCtrl_GetItemRect(hwnd,2,&last);
        const int y = kind==ui::TabKind::documents ? ui::tab_strip_height-1 : last.bottom-1;
        const auto left = [&] {
            const auto dc = GetDC(hwnd);
            int x=0;
            while (x<510 && GetPixel(dc,x,y)!=core.colors().accent) ++x;
            ReleaseDC(hwnd,dc);
            return x;
        };
        if (left()!=first.left) return 124;
        const auto point = MAKELPARAM(last.left+16,last.top+10);
        SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessageW(hwnd,WM_LBUTTONUP,0,point);
        UpdateWindow(hwnd);
        if (tabs.selected()!=2) return 125;
        if (!core.high_contrast() && ui::detail::BarSlide::enabled()) {
            Sleep(45);
            if (!dispatch(hwnd)) return 126;
            const int mid = left();
            if (mid<=first.left || mid>=last.left) return 127;
            tabs.select(0);
            UpdateWindow(hwnd);
            if (left()!=mid) return 128;
            Sleep(170);
            // A frame for the previous target may already have been posted.
            for (int i=0; i<2 && left()!=first.left; ++i) if (!dispatch(hwnd)) return 129;
            if (left()!=first.left) return 129;
        } else if (left()!=last.left) return 130;
    }
    return 0;
}

int verify_frames() {
    const auto host = CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
                                      40,40,520,80,nullptr,nullptr,nullptr,nullptr);
    if (!host) return 90;
    ui::Context core;
    const auto run = [&]() -> int {
        if (!core.update_resources(96,ui::Theme::dark)) return 91;
        constexpr UINT first = WM_APP + 500;
        std::array<ui::PaneFrameRequest,32> requests{};
        for (UINT i=0; i<requests.size(); ++i) {
            if (!requests[i].request(host,first+i,-1) || !requests[i].request(host,first+i,int(i))) return 92;
        }
        requests[0].cancel();
        if (!requests[0].request(host,first,0)) return 93;
        HWND buttons[3]{};
        for (int i=0; i<3; ++i) {
            buttons[i] = CreateWindowW(WC_BUTTONW,L"Mode",WS_CHILD|WS_VISIBLE,
                100*i,0,100,34,host,nullptr,nullptr,nullptr);
            if (!buttons[i] || !ui::style_tool_button(buttons[i],core,ui::ToolIcon::none,
                                                       ui::ToolLabel::segment)) return 94;
        }
        ui::set_tool_button_active(buttons[0],true);
        ShowWindow(host,SW_SHOWNOACTIVATE);
        RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
        const auto select = [&](int index) {
            for (int i=0; i<3; ++i) ui::set_tool_button_active(buttons[i],i==index);
        };
        select(1);
        Sleep(50); // Stall only this test thread. Retarget before dispatching its queued frame.
        select(2);
        const auto frame = RegisterWindowMessageW(L"FW3.UI.Core.AnimationFrame");
        const auto start = GetTickCount64();
        unsigned received = 0, cancelled = 0;
        bool idle = false;
        while (GetTickCount64()-start < 1500) {
            MSG message{};
            while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
                if (message.hwnd == host && message.message >= first && message.message < first+requests.size()) {
                    const auto index = message.message-first;
                    const auto x = requests[index].take(message.wParam);
                    if (!x && index == 0) ++cancelled;
                    else if (x && *x == int(index) && !requests[index].take(message.wParam)) ++received;
                    else return 95;
                } else {
                    if (idle && message.message == frame) return 96;
                    DispatchMessageW(&message);
                }
            }
            if (received == requests.size() && cancelled == 1 && GetTickCount64()-start > 300) {
                if (idle) break;
                idle = true;
                Sleep(80);
            } else MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        }
        if (!idle) return 97;
        for (int i=0; i<3; ++i) {
            const auto dc = GetDC(buttons[i]);
            const auto color = GetPixel(dc,50,33);
            ReleaseDC(buttons[i],dc);
            if (color != (i == 2 ? core.colors().accent : core.colors().subtle)) return 98;
        }
        return verify_controls(host,core);
    };
    const int result = run();
    DestroyWindow(host);
    return result;
}

int verify_scrollbars() {
    ui::Context core;
    const auto instance = GetModuleHandleW(nullptr);
    const auto host = CreateWindowW(WC_STATICW,L"",WS_POPUP,0,0,1024,768,nullptr,nullptr,instance,nullptr);
    if (!host) return 100;
    struct Cleanup { HWND window; ~Cleanup() { DestroyWindow(window); } } cleanup{host};
    for (const auto dpi : {96u,120u,144u,168u,192u,240u,288u}) {
        if (!core.update_resources(dpi,ui::Theme::dark)) return 101;
        for (bool horizontal : {false,true}) {
            const DWORD flags = horizontal ? WS_HSCROLL | LBS_MULTICOLUMN : WS_VSCROLL;
            const auto list = CreateWindowW(WC_LISTBOXW,L"",WS_CHILD|WS_VISIBLE|LBS_NOINTEGRALHEIGHT|flags,
                0,0,core.px(340),core.px(180),host,nullptr,instance,nullptr);
            if (!list || !ui::style_scrollbars(core,list)) return 102;
            if (horizontal) SendMessageW(list,LB_SETCOLUMNWIDTH,core.px(80),0);
            RECT empty{},full{};
            GetClientRect(list,&empty);
            SendMessageW(list,WM_SETREDRAW,FALSE,0);
            for (int i=0;i<300;++i) ListBox_AddString(list,L"item");
            SendMessageW(list,WM_SETREDRAW,TRUE,0);
            GetClientRect(list,&full);
            const auto bar=FindWindowExW(list,nullptr,L"FW3.UI.ScrollbarView",nullptr);
            if (core.high_contrast()) {
                if (bar) return 103;
            } else {
                RECT before{},after{};
                if (!bar || !EqualRect(&empty,&full) || !GetWindowRect(bar,&before)) return 104;
                if ((horizontal?before.bottom-before.top:before.right-before.left)!=core.px(16)) return 105;
                const int p=core.px(10);
                SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(p,p));
                SendMessageW(bar,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(full.right,full.bottom));
                SendMessageW(bar,WM_LBUTTONUP,0,MAKELPARAM(full.right,full.bottom));
                if (ListBox_GetTopIndex(list)<=0 || GetCapture()==bar ||
                    !GetWindowRect(bar,&after) || !EqualRect(&before,&after)) return 106;
                ListBox_ResetContent(list);
                GetClientRect(list,&after);
                if (!EqualRect(&empty,&after) || (GetWindowLongPtrW(bar,GWL_STYLE)&WS_VISIBLE)) return 107;
            }
            DestroyWindow(list);
        }
    }
    return 0;
}

int verify_placement() {
    const auto profile = L"FW3 UI Core\\PlacementTest-" + std::to_wstring(GetCurrentProcessId());
    const auto folder = fw3::data::directory(profile.c_str());
    std::error_code error;
    if (folder.empty() || !std::filesystem::create_directories(folder, error)) return 50;
    struct Cleanup {
        std::filesystem::path folder;
        HWND window{};
        ~Cleanup() {
            if (window) DestroyWindow(window);
            std::error_code ignored;
            std::filesystem::remove(folder / L"WindowPlacement.bin", ignored);
            std::filesystem::remove(folder, ignored);
        }
    } test{folder};
    auto& window = test.window;
    auto open = [&](int show = SW_SHOW) {
        if (window) DestroyWindow(window);
        window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"FW3 Placement Test",
            WS_OVERLAPPEDWINDOW, 30, 40, 340, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window) return false;
        const auto child = CreateWindowW(L"STATIC", L"Ready", WS_VISIBLE | WS_CHILD,
            0, 0, 80, 20, window, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!child) return false;
        InvalidateRect(child, nullptr, TRUE);
        ui::show_window(window, profile.c_str(), show);
        // No message pump yet. The initial frame must include the children.
        return !IsWindowVisible(window) || IsIconic(window) ||
               (!GetUpdateRect(window, nullptr, FALSE) && !GetUpdateRect(child, nullptr, FALSE));
    };
    RECT expected{};
    auto restored = [&] {
        RECT actual{};
        return GetWindowRect(window, &actual) && EqualRect(&actual, &expected);
    };
    if (!open()) return 51;
    // STARTUPINFO can override the first ShowWindow call when invoked by a hidden test runner.
    if (!IsWindowVisible(window)) ShowWindow(window, SW_SHOWNOACTIVATE);
    if (!MoveWindow(window, 80, 90, 490, 310, FALSE) ||
        !GetWindowRect(window, &expected)) return 51;
    if (!open() || !restored()) return 52;
    ShowWindow(window, SW_HIDE);
    MoveWindow(window, 20, 30, 380, 250, FALSE);
    if (!open() || !restored()) return 53;
    SetWindowLongPtrW(window, GWL_STYLE, GetWindowLongPtrW(window, GWL_STYLE) & ~LONG_PTR(WS_OVERLAPPEDWINDOW));
    MoveWindow(window, 0, 0, 640, 480, FALSE);
    if (!open() || !restored()) return 54;
    ShowWindow(window, SW_MAXIMIZE);
    if (!open() || !IsZoomed(window)) return 55;
    ShowWindow(window, SW_RESTORE);
    if (!restored()) return 56;
    ShowWindow(window, SW_MINIMIZE);
    if (!open() || IsIconic(window) || !restored()) return 57;
    if (!open(SW_HIDE) || IsWindowVisible(window)) return 58;
    MoveWindow(window, 10, 15, 300, 250, FALSE);
    return open() && restored() ? 0 : 59;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command, int show) {
    if (!ui::enable_per_monitor_dpi()) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_TAB_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 2;
    if(std::wstring_view(command)==L"--verify-tool-paint") return verify_tool_paint();
    if(std::wstring_view(command)==L"--verify-menu") return verify_menu();
    if(std::wstring_view(command)==L"--verify-frames") return verify_frames();
    if(std::wstring_view(command)==L"--verify-scrollbars") return verify_scrollbars();
    if (std::wstring_view(command) == L"--verify-placement") return verify_placement();
    WNDCLASSW windowType{};
    windowType.hInstance = instance;
    windowType.lpszClassName = windowClass;
    windowType.lpfnWndProc = Preview::window_proc;
    windowType.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&windowType)) return 3;

    Preview preview;
    const auto window = CreateWindowExW(WS_EX_CONTROLPARENT, windowClass, L"FW3 UI Core",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 0, 0,
        nullptr, nullptr, instance, &preview);
    if (!window) return 4;
    const auto size = ui::window_size(window, GetDpiForWindow(window), initialWidth, initialHeight);
    SetWindowPos(window, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (std::wstring_view(command) == L"--verify") {
        const int result = preview.verify();
        DestroyWindow(window);
        return result;
    }

    ui::show_window(window, L"FW3 UI Core", show);
    SetFocus(preview.search);
    ACCEL binding{FVIRTKEY | FCONTROL, 'F', focusSearchId};
    const auto accelerator = CreateAcceleratorTableW(&binding, 1);
    MSG message{};
    int status = 0;
    while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (message.message == WM_KEYDOWN && message.hwnd == preview.search && message.wParam == VK_ESCAPE) {
            SetWindowTextW(preview.search, L"");
            continue;
        }
        if (accelerator && TranslateAcceleratorW(window, accelerator, &message)) continue;
        if (IsDialogMessageW(window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (accelerator) DestroyAcceleratorTable(accelerator);
    if (IsWindow(window)) DestroyWindow(window);
    return status < 0 ? 5 : static_cast<int>(message.wParam);
}
