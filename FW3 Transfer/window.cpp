#include "transfer.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3Save.hpp"

#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace {

namespace lan = fw3::transfer;
namespace ui = fw3::ui;
using namespace std::chrono_literals;
constexpr wchar_t title[] = L"FW3 Transfer";
constexpr wchar_t className[] = L"FW3TransferWindow";
constexpr UINT dispatch = WM_APP + 1, trayEvent = WM_APP + 2, reopen = WM_APP + 3;
enum Command { openFile = 100, openFolder, cancelSend, settings, acceptFile, declineFile,
               trayOpen, trayExit, sendFolder = 110, peerView, listView, iconView,
               pauseSend, resumeSend, stopReceive, pauseReceive, resumeReceive };

struct Approval {
    std::mutex mutex;
    std::condition_variable_any changed;
    std::optional<bool> accepted;

    void reply(bool value) {
        std::lock_guard lock(mutex);
        if (!accepted) accepted = value;
        changed.notify_all();
    }
    bool wait(std::stop_token stop, const lan::ConnectionAlive& connected) {
        std::unique_lock lock(mutex);
        const auto deadline = std::chrono::steady_clock::now() + 90s;
        while (!accepted && !stop.stop_requested() &&
               std::chrono::steady_clock::now() < deadline && connected()) {
            changed.wait_for(lock, stop, 250ms, [&] { return accepted.has_value(); });
        }
        return !stop.stop_requested() && accepted.value_or(false);
    }
};

struct TransferLine {
    HWND item{}, bytes{}, rates{}, bar{};
    std::array<HWND, 3> actions{};
    std::shared_ptr<lan::Control> control;
    std::optional<lan::ProgressInfo> last;
    std::wstring activity;
    lan::TransferState state = lan::TransferState::running;
    ULONGLONG updated{};
};

struct PreferencesDialog {
    ui::DialogAppearance appearance;
    lan::fs::path folder;
    std::wstring name;
    bool autoAccept;
};

INT_PTR CALLBACK settings_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int nameField = 3001, automatic = 3002, themeField = 3003, errorLabel = 3004;
    auto* input = reinterpret_cast<PreferencesDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        input = reinterpret_cast<PreferencesDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(input));
        input->appearance.apply(dialog, GetDpiForWindow(dialog));
        const HWND edit = GetDlgItem(dialog, nameField);
        SetWindowTextW(edit, input->name.c_str());
        SendMessageW(edit, EM_SETLIMITTEXT, lan::maximumPcName, 0);
        const auto fallback = lan::default_pc_name();
        SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(fallback.c_str()));
        const HWND check = GetDlgItem(dialog, automatic);
        SendMessageW(check, BM_SETCHECK, input->autoAccept ? BST_CHECKED : BST_UNCHECKED, 0);
        (void)ui::style_tool_button(check, input->appearance.core, ui::ToolIcon::none, ui::ToolLabel::toggle);
        const HWND theme = GetDlgItem(dialog, themeField);
        SendMessageW(theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"밝은 테마"));
        SendMessageW(theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"어두운 테마"));
        SendMessageW(theme, CB_SETCURSEL, input->appearance.theme == ui::Theme::dark, 0);
        (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
        ui::style_dialog_field(edit, input->appearance.core);
        return TRUE;
    }
    if (message != WM_COMMAND || !input) return FALSE;
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    wchar_t buffer[lan::maximumPcName + 1]{};
    GetDlgItemTextW(dialog, nameField, buffer, static_cast<int>(std::size(buffer)));
    try {
        if (input->name != buffer) lan::save_pc_name(input->folder, buffer);
    } catch (const lan::Error& error) {
        SetDlgItemTextW(dialog, errorLabel, error.message.c_str());
        return TRUE;
    }
    input->name = buffer;
    input->autoAccept = IsDlgButtonChecked(dialog, automatic) == BST_CHECKED;
    input->appearance.theme = SendDlgItemMessageW(dialog, themeField, CB_GETCURSEL, 0, 0) == 1
        ? ui::Theme::dark : ui::Theme::light;
    EndDialog(dialog, IDOK);
    return TRUE;
}

struct App {
    explicit App(lan::fs::path root)
        : data(std::move(root)), destination(data / L"Received"), toolbarFile(data / L"toolbar.bin"),
          pcName(lan::read_pc_name(data)), advertised(pcName) {
        std::ifstream saved(data / L"theme.txt");
        const int value = saved.get();
        theme = value == '1' ? ui::Theme::dark : value == '0' ? ui::Theme::light : ui::system_theme();
        autoAccept = std::ifstream(data / L"auto-accept.txt").get() == '1';
        icons = std::ifstream(data / L"peer-view.txt").get() == '1';
    }

    lan::fs::path data, destination, toolbarFile;
    ui::Context context;
    ui::ToolbarLayout toolbar;
    ui::Theme theme;
    std::wstring pcName;
    lan::AdvertisedName advertised;
    std::atomic_bool autoAccept{};
    bool icons{};
    ui::DetailImages peerImages;
    int pcIcon = -1;
    HWND window{}, open{}, openTree{}, folder{}, view{}, gear{}, peerList{}, peerLabel{}, sendLabel{}, receiveLabel{},
         yes{}, no{};
    TransferLine outbound, inbound;
    HICON icon{};
    UINT taskbarCreated{};
    bool trayInstalled{}, sending{}, exiting{};
    std::vector<lan::Peer> peers;
    std::shared_ptr<Approval> pending;
    std::mutex mailboxMutex;
    std::vector<std::function<void()>> mailbox;
    std::jthread receiver, sender;

    void post(std::function<void()> message) {
        {
            std::lock_guard lock(mailboxMutex);
            mailbox.push_back(std::move(message));
        }
        PostMessageW(window, dispatch, 0, 0);
    }
    void drain() {
        std::vector<std::function<void()>> messages;
        {
            std::lock_guard lock(mailboxMutex);
            messages.swap(mailbox);
        }
        for (const auto& message : messages) message();
    }

    HWND control(const wchar_t* type, const wchar_t* name, DWORD style, int id = 0) const {
        return CreateWindowExW(0, type, name, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    }
    void create_controls() {
        open = control(L"BUTTON", L"파일 보내기", WS_TABSTOP, openFile);
        openTree = control(L"BUTTON", L"폴더 보내기", WS_TABSTOP, sendFolder);
        folder = control(L"BUTTON", L"받은 폴더", WS_TABSTOP, openFolder);
        view = control(L"BUTTON", icons ? L"아이콘" : L"목록", WS_TABSTOP, peerView);
        gear = control(L"BUTTON", L"설정", WS_TABSTOP, settings);
        peerLabel = control(L"STATIC", L"주변 PC 없음", SS_NOPREFIX);
        peerList = control(WC_LISTVIEWW, L"주변 PC", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
                           LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS | LVS_AUTOARRANGE);
        ListView_SetExtendedListViewStyle(peerList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT;
        column.pszText = const_cast<wchar_t*>(L"PC 이름");
        ListView_InsertColumn(peerList, 0, &column);
        column.pszText = const_cast<wchar_t*>(L"IPv4 주소");
        ListView_InsertColumn(peerList, 1, &column);
        column.pszText = const_cast<wchar_t*>(L"상태");
        ListView_InsertColumn(peerList, 2, &column);
        ListView_SetView(peerList, icons ? LV_VIEW_ICON : LV_VIEW_DETAILS);
        sendLabel = control(L"STATIC", L"보내기 대기 중", SS_NOPREFIX | SS_ENDELLIPSIS);
        receiveLabel = control(L"STATIC", L"받기 시작 중…", SS_NOPREFIX | SS_ENDELLIPSIS);
        create_line(outbound, false);
        create_line(inbound, true);
        yes = control(L"BUTTON", L"받기", WS_TABSTOP, acceptFile);
        no = control(L"BUTTON", L"거절", WS_TABSTOP, declineFile);
        ui::add_tooltip(open, L"선택한 PC에 보낼 파일 열기");
        ui::add_tooltip(openTree, L"선택한 PC에 보낼 폴더 열기");
        ui::add_tooltip(folder, L"받은 파일 폴더 열기");
        ui::add_tooltip(view, L"주변 PC 보기 전환");
        ui::add_tooltip(gear, L"설정");
        toolbar.attach_file(window, context, toolbarFile.c_str());
        apply_theme(GetDpiForWindow(window));
        update_commands();
    }
    void create_line(TransferLine& line, bool receiving) {
        line.item = control(L"STATIC", L"", SS_NOPREFIX | SS_PATHELLIPSIS);
        line.bytes = control(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS);
        line.rates = control(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS);
        line.bar = control(PROGRESS_CLASSW, receiving ? L"받기 진행률" : L"보내기 진행률", PBS_SMOOTH);
        const int ids[]{receiving ? pauseReceive : pauseSend, receiving ? resumeReceive : resumeSend,
                        receiving ? stopReceive : cancelSend};
        const wchar_t* labels[]{L"일시 정지", L"재개", L"정지"};
        for (size_t index = 0; index < line.actions.size(); ++index) {
            const std::wstring label = std::wstring(receiving ? L"받기 " : L"보내기 ") + labels[index];
            line.actions[index] = control(L"BUTTON", label.c_str(), WS_TABSTOP, ids[index]);
            const wchar_t* receivingTips[]{L"받기 일시 정지", L"받기 재개", L"받기 정지"};
            const wchar_t* sendingTips[]{L"보내기 일시 정지", L"보내기 재개", L"보내기 정지"};
            ui::add_tooltip(line.actions[index], (receiving ? receivingTips : sendingTips)[index]);
        }
        SendMessageW(line.bar, PBM_SETRANGE32, 0, 1000);
    }
    void apply_theme(UINT dpi) {
        if (!context.update_resources(dpi, theme)) return;
        context.apply_window_theme(window);
        for (HWND item : {open, openTree, folder, view, gear, peerLabel, peerList, sendLabel, receiveLabel, yes, no})
            context.set_font(item);
        context.set_font(peerLabel, ui::Type::strong);
        (void)ui::style_tool_button(open, context, ui::ToolIcon::folder);
        (void)ui::style_tool_button(openTree, context, ui::ToolIcon::tree);
        (void)ui::style_tool_button(folder, context, ui::ToolIcon::explorer);
        (void)ui::style_tool_button(view, context, icons ? ui::ToolIcon::tiles : ui::ToolIcon::columns, ui::ToolLabel::menu);
        (void)ui::style_tool_button(gear, context, ui::ToolIcon::settings, ui::ToolLabel::iconOnly);
        (void)ui::style_list(context, peerList);
        (void)ui::style_button(yes, ui::Button::primary);
        (void)ui::style_button(no, ui::Button::secondary);
        for (auto* line : {&outbound, &inbound}) {
            for (HWND item : {line->item, line->bytes, line->rates}) context.set_font(item);
            const ui::ToolIcon actions[]{ui::ToolIcon::pause, ui::ToolIcon::play, ui::ToolIcon::stop};
            for (size_t index = 0; index < line->actions.size(); ++index)
                (void)ui::style_tool_button(line->actions[index], context, actions[index], ui::ToolLabel::iconOnly);
            ui::style_progress(context, line->bar);
        }
        if (icons) set_pc_icon();
        update_commands();
        context.release_previous_fonts();
        layout();
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    void layout() {
        RECT area{};
        GetClientRect(window, &area);
        const int width = context.dip(area.right), height = context.dip(area.bottom);
        constexpr int row = ui::metrics::toolbarRow, button = ui::metrics::toolbarButton;
        constexpr int gap = ui::space::sm, edge = ui::space::md, top = (row - button) / 2;
        constexpr int openWidth = 112;
        const int gearLeft = width - button - top;
        ui::place(open, context.rect(top, top, top + openWidth, top + button));
        ui::place(gear, context.rect(gearLeft, top, gearLeft + button, top + button));
        toolbar.place(context.rect(top + openWidth + top, top, gearLeft - top, top + button),
                      {{{openTree, 105}, {folder, 100}}, {{view, 78}}}, context.px(top), context.px(width - top));
        const int contentTop = static_cast<int>(toolbar.rows()) * row + edge;
        const int sendY = height - 164, receiveY = height - 83;
        const int action = ui::metrics::dialogActionWidth;
        ui::place(peerLabel, context.rect(edge, contentTop, width - edge, contentTop + 20));
        ui::place(peerList, context.rect(edge, contentTop + 23, width - edge, sendY - edge));
        if (!icons) {
            const int addressWidth = context.px(112), stateWidth = context.px(72);
            ListView_SetColumnWidth(peerList, 0, std::max(context.px(72), context.px(width - edge * 2) -
                                    addressWidth - stateWidth - GetSystemMetricsForDpi(SM_CXVSCROLL, context.dpi())));
            ListView_SetColumnWidth(peerList, 1, addressWidth);
            ListView_SetColumnWidth(peerList, 2, stateWidth);
        }
        place_line(outbound, sendLabel, sendY, width, false);
        place_line(inbound, receiveLabel, receiveY, width, pending != nullptr);
        constexpr int actionHeight = ui::metrics::dialogActionHeight;
        ui::place(yes, context.rect(width - edge - action * 2 - gap, receiveY + 32,
                                    width - edge - action - gap, receiveY + 32 + actionHeight));
        ui::place(no, context.rect(width - edge - action, receiveY + 32, width - edge, receiveY + 32 + actionHeight));
        ShowWindow(yes, pending ? SW_SHOWNA : SW_HIDE);
        ShowWindow(no, pending ? SW_SHOWNA : SW_HIDE);
        InvalidateRect(window, nullptr, FALSE);
    }

    void place_line(const TransferLine& line, HWND label, int y, int width, bool approving) {
        constexpr int edge = ui::space::md, button = ui::metrics::toolbarButton, gap = ui::space::xs;
        const int right = width - edge;
        const int available = right - (approving ? 0 : (button + gap) * 3);
        ui::place(label, context.rect(edge, y + 1, available, y + 23));
        for (size_t index = 0; index < line.actions.size(); ++index) {
            const int x = right - button - static_cast<int>(line.actions.size() - 1 - index) * (button + gap);
            ui::place(line.actions[index], context.rect(x, y, x + button, y + button));
            ShowWindow(line.actions[index], approving ? SW_HIDE : SW_SHOWNA);
        }
        ui::place(line.item, context.rect(edge, y + 25, right, y + 41));
        ui::place(line.bytes, context.rect(edge, y + 42, right, y + 58));
        ui::place(line.rates, context.rect(edge, y + 58, right, y + 74));
        ui::place(line.bar, context.rect(edge, y + 76, right, y + 80));
        for (HWND item : {line.item, line.bytes, line.rates, line.bar})
            ShowWindow(item, approving ? SW_HIDE : SW_SHOWNA);
    }

    NOTIFYICONDATAW notification() const {
        NOTIFYICONDATAW item{};
        item.cbSize = sizeof(item);
        item.hWnd = window;
        item.uID = 1;
        return item;
    }
    void add_tray() {
        auto item = notification();
        item.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        item.uCallbackMessage = trayEvent;
        item.hIcon = icon;
        wcscpy_s(item.szTip, title);
        trayInstalled = Shell_NotifyIconW(NIM_ADD, &item) != FALSE;
        if (trayInstalled) {
            item.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &item);
        }
    }
    void tray_request(const std::wstring& message, bool directory) const {
        if (!trayInstalled || IsWindowVisible(window)) return;
        auto item = notification();
        item.uFlags = NIF_INFO;
        item.dwInfoFlags = NIIF_INFO;
        wcscpy_s(item.szInfoTitle, directory ? L"폴더 받기 요청" : L"파일 받기 요청");
        wcsncpy_s(item.szInfo, message.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &item);
    }
    void restore() const {
        ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window);
    }
    void tray_menu(POINT point) {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, trayOpen, L"열기");
        AppendMenuW(menu, MF_STRING, trayExit, L"종료");
        SetMenuDefaultItem(menu, trayOpen, FALSE);
        // The menu needs a foreground owner even when the main window is hidden.
        SetForegroundWindow(window);
        const auto command = ui::track_popup_menu(context, menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                                   point.x, point.y, window);
        DestroyMenu(menu);
        PostMessageW(window, WM_NULL, 0, 0);
        if (command) PostMessageW(window, WM_COMMAND, command, 0);
    }
    void show_settings() {
        PreferencesDialog dialog{ui::DialogAppearance(theme, 3004), data, pcName, autoAccept.load()};
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(102), window, settings_proc,
                            reinterpret_cast<LPARAM>(&dialog)) != IDOK) return;
        pcName = std::move(dialog.name);
        advertised.set(pcName);
        if (autoAccept.exchange(dialog.autoAccept) != dialog.autoAccept)
            std::ofstream(data / L"auto-accept.txt") << (dialog.autoAccept ? '1' : '0');
        if (dialog.autoAccept && pending) pending->reply(true);
        if (theme != dialog.appearance.theme) {
            theme = dialog.appearance.theme;
            std::ofstream(data / L"theme.txt") << (theme == ui::Theme::dark ? '1' : '0');
            apply_theme(GetDpiForWindow(window));
        }
    }
    void set_pc_icon() {
        if (!peerImages.reset_icons(peerList, context.dpi())) return;
        SHSTOCKICONINFO device{};
        device.cbSize = sizeof(device);
        if (SUCCEEDED(SHGetStockIconInfo(SIID_DESKTOPPC, SHGSI_ICON | SHGSI_LARGEICON, &device))) {
            pcIcon = peerImages.add(device.hIcon);
            DestroyIcon(device.hIcon);
        }
        ListView_SetIconSpacing(peerList, context.px(116), context.px(76));
    }
    void show_view_menu() {
        RECT bounds{};
        GetWindowRect(view, &bounds);
        const HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, listView, L"목록");
        AppendMenuW(menu, MF_STRING, iconView, L"아이콘");
        CheckMenuRadioItem(menu, listView, iconView, icons ? iconView : listView, MF_BYCOMMAND);
        const auto selectedView = ui::track_popup_menu(context, menu, TPM_RETURNCMD, bounds.left, bounds.bottom,
                                                       window, {}, view);
        DestroyMenu(menu);
        if (selectedView) set_peer_view(selectedView == iconView);
    }
    void set_peer_view(bool asIcons) {
        if (icons == asIcons) return;
        const auto selection = selected();
        const auto address = selection >= 0 ? peers[selection].address : std::wstring{};
        icons = asIcons;
        std::ofstream(data / L"peer-view.txt") << (icons ? '1' : '0');
        SetWindowTextW(view, icons ? L"아이콘" : L"목록");
        ListView_SetView(peerList, icons ? LV_VIEW_ICON : LV_VIEW_DETAILS);
        apply_theme(GetDpiForWindow(window));
        populate_peers(address);
    }

    int selected() const { return ListView_GetNextItem(peerList, -1, LVNI_SELECTED); }
    void update_commands() const {
        const bool canSend = !sending && !exiting && selected() >= 0;
        ui::set_tool_button_enabled(open, canSend);
        ui::set_tool_button_enabled(openTree, canSend);
        for (const auto* line : {&outbound, &inbound}) {
            const bool active = line->control && !line->control->token().stop_requested() &&
                (line->state == lan::TransferState::running || line->state == lan::TransferState::paused);
            const bool remoteControl = active && line->control->supports_remote();
            ui::set_tool_button_enabled(line->actions[0], remoteControl && line->last && !line->last->complete &&
                                        line->state == lan::TransferState::running);
            ui::set_tool_button_enabled(line->actions[1], remoteControl && line->state == lan::TransferState::paused);
            ui::set_tool_button_enabled(line->actions[2], active);
        }
    }
    void update_peer(const lan::Peer& event) {
        const int index = selected();
        const auto previous = index >= 0 ? peers[index].address : std::wstring{};
        const auto existing = std::ranges::find(peers, event.address, &lan::Peer::address);
        if (existing == peers.end()) {
            if (!event.online) return;
            peers.push_back(event);
        } else if (!event.online) {
            if (existing->session != event.session || !existing->online) return;
            existing->online = false;
        } else {
            if (event.session.empty() && !existing->session.empty() && existing->online) return;
            if (existing->online && existing->session == event.session && existing->name == event.name) return;
            *existing = event;
        }
        std::ranges::sort(peers, [](const auto& a, const auto& b) {
            if (a.online != b.online) return a.online;
            return a.name == b.name ? a.address < b.address : a.name < b.name;
        });
        populate_peers(previous);
    }
    void populate_peers(const std::wstring& previous) {
        SendMessageW(peerList, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(peerList);
        for (int row = 0; row < static_cast<int>(peers.size()); ++row) {
            auto& peer = peers[row];
            std::wstring caption = peer.name;
            if (icons && !peer.online) caption += L" · 꺼짐";
            LVITEMW item{};
            item.mask = LVIF_TEXT | LVIF_IMAGE;
            item.iItem = row;
            item.iImage = pcIcon;
            item.pszText = caption.data();
            ListView_InsertItem(peerList, &item);
            ListView_SetItemText(peerList, row, 1, peer.address.data());
            ListView_SetItemText(peerList, row, 2, const_cast<wchar_t*>(peer.online ? L"연결됨" : L"꺼짐"));
            if (peer.address == previous)
                ListView_SetItemState(peerList, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
        if (!peers.empty() && peers.front().online && (peers.size() == 1 || !peers[1].online) && selected() < 0)
            ListView_SetItemState(peerList, 0, LVIS_SELECTED, LVIS_SELECTED);
        SendMessageW(peerList, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(peerList, nullptr, TRUE);
        SetWindowTextW(peerLabel, peers.empty() ? L"주변 PC 없음" : L"주변 PC");
        update_commands();
    }

    static void progress(HWND bar, std::uint64_t done, std::uint64_t total) {
        const auto position = total ? static_cast<int>(1000.0 * static_cast<double>(done) / static_cast<double>(total))
                                    : 1000;
        SendMessageW(bar, PBM_SETPOS, position, 0);
    }
    static void reset_line(TransferLine& line) {
        line.last.reset();
        line.state = lan::TransferState::running;
        line.activity.clear();
        for (HWND label : {line.item, line.bytes, line.rates}) SetWindowTextW(label, L"");
        progress(line.bar, 0, 1);
    }
    void show_progress(TransferLine& line, const lan::ProgressInfo& info) {
        line.last = info;
        line.updated = GetTickCount64();
        SetWindowTextW(line.item, info.file.c_str());
        const auto bytes = lan::format_progress_bytes(static_cast<double>(info.done)) + L" / " +
                           lan::format_progress_bytes(static_cast<double>(info.total));
        SetWindowTextW(line.bytes, bytes.c_str());
        refresh_rates(line);
        progress(line.bar, info.done, info.total);
        if (!info.complete) SetTimer(window, 713, 500, nullptr);
        update_commands();
    }
    static void refresh_rates(TransferLine& line) {
        if (!line.last) return;
        const auto& info = *line.last;
        const bool active = line.control && !info.complete;
        const auto age = active ? static_cast<double>(GetTickCount64() - line.updated) / 1000 : 0;
        const auto average = age > 0 ? static_cast<double>(info.transferred) / (info.elapsed + age) : info.averageRate;
        const auto current = line.state == lan::TransferState::paused || age > 1.2 ? 0 : info.currentRate;
        const auto label = L"현재 " + lan::format_progress_bytes(current) + L"/s   평균 " +
                           lan::format_progress_bytes(average) + L"/s";
        SetWindowTextW(line.rates, label.c_str());
    }
    void speed_tick() {
        refresh_rates(outbound);
        refresh_rates(inbound);
        if (!outbound.control && !inbound.control) KillTimer(window, 713);
    }
    void transfer_state(TransferLine& line, HWND status, lan::TransferState state, bool remote) {
        if (!line.control) return;
        line.state = state;
        switch (state) {
        case lan::TransferState::running: SetWindowTextW(status, line.activity.c_str()); break;
        case lan::TransferState::paused:
            SetWindowTextW(status, remote ? L"상대 PC 요청으로 일시 정지됨" : L"일시 정지됨");
            break;
        case lan::TransferState::stopped:
            SetWindowTextW(status, remote ? L"상대 PC 요청으로 정지됨 · 이어받기 가능" : L"정지됨 · 이어받기 가능");
            break;
        case lan::TransferState::disconnected: SetWindowTextW(status, L"상대 PC와 전송 연결이 끊겼습니다."); break;
        }
        refresh_rates(line);
        update_commands();
    }
    void choose_send(bool directory = false) {
        const int index = selected();
        if (sending || exiting || index < 0) return;
        const auto peer = peers[index]; // Discovery may update the list while the picker is open.
        constexpr GUID picker{0x0cfac53d, 0xee2f, 0x4464, {0xa7, 0x8a, 0x7e, 0x60, 0xcb, 0x08, 0x42, 0xe7}};
        std::vector<lan::fs::path> paths;
        if (directory) {
            lan::fs::path path;
            if (ui::choose_folder(window, L"보낼 폴더 선택", {}, path) != S_OK || path.empty()) return;
            paths.push_back(std::move(path));
        } else if (FAILED(ui::choose_open_files(window, picker, paths, L"보낼 파일 열기", L"모든 파일", L"*.*")) ||
                   paths.empty()) {
            return;
        }
        sending = true;
        outbound.control = std::make_shared<lan::Control>();
        reset_line(outbound);
        update_commands();
        sender = std::jthread([this, peer, directory, control = outbound.control,
                               paths = std::move(paths)](std::stop_token stop) {
            std::wstring message;
            bool success = false, unavailable = false;
            lan::SendOptions options;
            options.control = control;
            if (!peer.session.empty()) options.modern = true;
            options.changed = [this](lan::TransferState state, bool remote) {
                post([this, state, remote] { transfer_state(outbound, sendLabel, state, remote); });
            };
            try {
                for (const auto& path : paths) {
                    const auto name = path.filename().native();
                    const auto preparing = directory ? L" · 폴더 준비 및 응답 대기 중" : L" · 응답 대기 중";
                    post([this, label = name + preparing, peerName = peer.name] {
                        reset_line(outbound);
                        outbound.activity = peerName + L"에 보내는 중";
                        SetWindowTextW(sendLabel, label.c_str());
                        update_commands();
                    });
                    bool started = false;
                    const auto result = lan::send(peer.address, path, stop, [&](const lan::ProgressInfo& info) {
                        post([this, info, first = !started] {
                            if (first && outbound.state == lan::TransferState::running)
                                SetWindowTextW(sendLabel, outbound.activity.c_str());
                            show_progress(outbound, info);
                        });
                        started = true;
                    }, options);
                    message = (result.resumed ? L"이어받기 완료 · " : L"보내기 완료 · ") + name;
                }
                if (paths.size() > 1) message = L"보내기 완료 · " + std::to_wstring(paths.size()) + L"개 파일";
                success = true;
            } catch (const lan::Error& error) {
                message = error.message;
                unavailable = error.unavailable;
            } catch (const std::exception& error) {
                message = lan::wide(error.what());
            }
            post([this, message = std::move(message), success, unavailable, peer] {
                if (unavailable) {
                    auto event = peer;
                    event.online = false;
                    update_peer(event);
                }
                sending = false;
                outbound.control.reset();
                if (success) progress(outbound.bar, 1, 1);
                if (success || outbound.state != lan::TransferState::stopped)
                    SetWindowTextW(sendLabel, message.c_str());
                update_commands();
            });
        });
    }
    void receiving(const lan::Offer& offer) {
        reset_line(inbound);
        inbound.activity = offer.name + L" · 받는 중";
        SetWindowTextW(receiveLabel, inbound.activity.c_str());
        layout();
    }
    bool approve(const lan::Offer& offer, std::stop_token stop, const lan::ConnectionAlive& connected) {
        if (autoAccept.load()) {
            post([this, offer] { receiving(offer); });
            return !stop.stop_requested();
        }
        const auto request = std::make_shared<Approval>();
        post([this, request, offer] {
            pending = request;
            const auto size = lan::format_progress_bytes(static_cast<double>(offer.size));
            const auto message = offer.name + L" · " + size + L" · " + offer.address;
            const auto heading = offer.directory ? L"폴더 받기 요청 · " : L"받기 요청 · ";
            SetWindowTextW(receiveLabel, (heading + message).c_str());
            layout();
            tray_request(message, offer.directory);
        });
        const bool accepted = request->wait(stop, connected);
        post([this, accepted, offer] {
            pending.reset();
            if (accepted) receiving(offer);
            else {
                SetWindowTextW(receiveLabel, L"받기 대기 중");
                layout();
            }
        });
        return accepted;
    }
    void start_network() {
        receiver = std::jthread([this](std::stop_token stop) {
            lan::Receiver callbacks;
            callbacks.name = &advertised;
            callbacks.peerChanged = [this](const lan::Peer& event) {
                post([this, event] { update_peer(event); });
            };
            callbacks.ready = [this] { post([this] { SetWindowTextW(receiveLabel, L"받기 대기 중"); }); };
            callbacks.accept = [this](const auto& offer, auto token, const auto& connected) {
                return approve(offer, token, connected);
            };
            callbacks.active = [this](std::shared_ptr<lan::Control> control, bool) {
                post([this, control = std::move(control)] {
                    inbound.control = control;
                    update_commands();
                });
            };
            callbacks.changed = [this](lan::TransferState state, bool remote) {
                post([this, state, remote] { transfer_state(inbound, receiveLabel, state, remote); });
            };
            callbacks.progress = [this](const lan::ProgressInfo& info) {
                post([this, info] { show_progress(inbound, info); });
            };
            callbacks.completed = [this](const auto& result) {
                post([this, name = result.path.filename().native(), resumed = result.resumed] {
                    inbound.control.reset();
                    progress(inbound.bar, 1, 1);
                    SetWindowTextW(receiveLabel, ((resumed ? L"이어받기 완료 · " : L"받기 완료 · ") + name).c_str());
                    update_commands();
                });
            };
            callbacks.failed = [this](std::wstring_view message) {
                post([this, text = std::wstring(message)] {
                    inbound.control.reset();
                    if (inbound.state != lan::TransferState::stopped) SetWindowTextW(receiveLabel, text.c_str());
                    update_commands();
                });
            };
            try {
                lan::receive(destination, stop, callbacks);
            } catch (const lan::Error& error) {
                callbacks.failed(error.message);
            } catch (const std::exception& error) {
                callbacks.failed(lan::wide(error.what()));
            }
        });
    }
    static void command(TransferLine& line, lan::Action action) {
        if (line.control) line.control->request(action);
    }
    void request_transfer_stops() {
        command(outbound, lan::Action::stop);
        command(inbound, lan::Action::stop);
    }
    void request_exit() {
        if (!inbound.control && !outbound.control) {
            DestroyWindow(window);
            return;
        }
        if (exiting) return;
        exiting = true;
        update_commands();
        request_transfer_stops();
        SetTimer(window, 714, 600, nullptr);
    }
    void stop_network() {
        if (outbound.control) outbound.control->cancel();
        if (inbound.control) inbound.control->cancel();
        sender.request_stop();
        receiver.request_stop();
    }

};

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, wp, lp);
    if (app->taskbarCreated && message == app->taskbarCreated) {
        app->add_tray();
        return 0;
    }
    switch (message) {
    case WM_CREATE: app->create_controls(); return 0;
    case WM_SIZE:
        if (app->peerList && wp != SIZE_MINIMIZED) app->layout();
        return 0;
    case WM_GETMINMAXINFO: {
        const auto dpi = GetDpiForWindow(window);
        const auto minimum = ui::window_size(window, dpi ? dpi : ui::baseDpi, 330, 370);
        auto& track = reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize;
        track = {minimum.cx, minimum.cy};
        return 0;
    }
    case WM_DPICHANGED:
        app->apply_theme(HIWORD(wp));
        ui::apply_dpi_rect(window, *reinterpret_cast<const RECT*>(lp));
        return 0;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        app->apply_theme(GetDpiForWindow(window));
        break;
    case ui::toolbar_rows_changed: app->layout(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        RECT area{};
        GetClientRect(window, &area);
        ui::fill(dc, area, app->context.colors().surface);
        area.bottom = app->context.px(ui::metrics::toolbarRow * static_cast<int>(app->toolbar.rows()));
        ui::paint_toolbar(dc, area, app->context, {});
        app->toolbar.paint(dc);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), app->context.colors().text);
        SetBkColor(reinterpret_cast<HDC>(wp), app->context.colors().surface);
        return reinterpret_cast<LRESULT>(app->context.surface_brush());
    case WM_DRAWITEM:
        if (ui::draw_button(app->context, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_NOTIFY: {
        const auto& notice = *reinterpret_cast<const NMHDR*>(lp);
        if (notice.hwndFrom == app->peerList) {
            if (notice.code == LVN_ITEMCHANGED) app->update_commands();
            if (notice.code == NM_DBLCLK || notice.code == NM_RETURN) app->choose_send();
        }
        break;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case openFile: app->choose_send(); return 0;
        case sendFolder: app->choose_send(true); return 0;
        case openFolder: ShellExecuteW(window, L"open", app->destination.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0;
        case pauseSend: app->command(app->outbound, lan::Action::pause); return 0;
        case resumeSend: app->command(app->outbound, lan::Action::resume); return 0;
        case cancelSend: app->command(app->outbound, lan::Action::stop); return 0;
        case pauseReceive: app->command(app->inbound, lan::Action::pause); return 0;
        case resumeReceive: app->command(app->inbound, lan::Action::resume); return 0;
        case stopReceive: app->command(app->inbound, lan::Action::stop); return 0;
        case settings: app->show_settings(); return 0;
        case peerView: app->show_view_menu(); return 0;
        case listView: app->set_peer_view(false); return 0;
        case iconView: app->set_peer_view(true); return 0;
        case trayOpen: app->restore(); return 0;
        case trayExit: app->request_exit(); return 0;
        case acceptFile:
        case declineFile:
            if (app->pending) app->pending->reply(LOWORD(wp) == acceptFile);
            return 0;
        }
        break;
    case dispatch: app->drain(); return 0;
    case reopen: app->restore(); return 0;
    case trayEvent:
        switch (LOWORD(lp)) {
        case WM_CONTEXTMENU: {
            POINT point{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
            if (point.x == -1 && point.y == -1) GetCursorPos(&point);
            app->tray_menu(point);
            break;
        }
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case NIN_BALLOONUSERCLICK: app->restore(); break;
        }
        return 0;
    case WM_TIMER:
        if (wp == 713) { app->speed_tick(); return 0; }
        if (wp == 714) {
            KillTimer(window, 714);
            DestroyWindow(window);
            return 0;
        }
        break;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp) app->request_exit();
        return 0;
    case WM_CLOSE:
        if (app->trayInstalled) ShowWindow(window, SW_HIDE);
        else DestroyWindow(window);
        return 0;
    case WM_DESTROY: {
        app->stop_network();
        auto item = app->notification();
        if (app->trayInstalled) Shell_NotifyIconW(NIM_DELETE, &item);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(window, message, wp, lp);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    const HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\FW3TransferWindow");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (const HWND existing = FindWindowW(className, nullptr)) {
            DWORD owner = 0;
            GetWindowThreadProcessId(existing, &owner);
            AllowSetForegroundWindow(owner);
            PostMessageW(existing, reopen, 0, 0);
        }
        CloseHandle(single);
        return 0;
    }
    int status = 1;
    (void)ui::enable_per_monitor_dpi();
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    try {
        const lan::Network network;
        App app(lan::data_folder());
        std::error_code error;
        lan::fs::create_directories(app.data, error);
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS};
        InitCommonControlsEx(&controls);
        app.icon = LoadIconW(instance, MAKEINTRESOURCEW(101));
        app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSW klass{};
        klass.hInstance = instance;
        klass.lpszClassName = className;
        klass.lpfnWndProc = window_proc;
        klass.hIcon = app.icon;
        klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&klass)) throw lan::Error{L"FW3 Transfer 창을 등록할 수 없습니다."};
        const HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, className, title,
                                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                            CW_USEDEFAULT, CW_USEDEFAULT, 560, 420, nullptr, nullptr, instance, &app);
        if (!window) throw lan::Error{L"FW3 Transfer 창을 열 수 없습니다."};
        const auto size = ui::window_size(window, GetDpiForWindow(window), 540, 390);
        SetWindowPos(window, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER);
        app.add_tray();
        ShowWindow(window, show);
        app.start_network();
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(window, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        app.stop_network();
        status = static_cast<int>(message.wParam);
    } catch (const lan::Error& error) {
        MessageBoxW(nullptr, error.message.c_str(), title, MB_ICONERROR);
    } catch (const std::exception& error) {
        MessageBoxW(nullptr, lan::wide(error.what()).c_str(), title, MB_ICONERROR);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    if (single) CloseHandle(single);
    return status;
}
