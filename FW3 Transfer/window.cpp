#include "transfer.hpp"
#include "transfer_records.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3Save.hpp"
#include "Fw3Toast.hpp"

#include <ole2.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <thread>

namespace {

namespace lan = fw3::transfer;
namespace ui = fw3::ui;
using namespace std::chrono_literals;
constexpr wchar_t title[] = L"FW3 Transfer";
constexpr wchar_t className[] = L"FW3TransferWindow";
constexpr UINT dispatch = WM_APP + 1, trayEvent = WM_APP + 2, reopen = WM_APP + 3;
enum Command { sendMenu = 100, openFolder, cancelSend, settings, acceptFile, declineFile,
               trayOpen, trayExit, sendFile = 110, sendFolder,
               pauseSend, resumeSend, stopReceive, pauseReceive, resumeReceive, transferHistory, sendQueue,
               peerFavorite, peerAutomatic, refreshPeers };

constexpr int peerNameCharacters = 10;
constexpr int peerHeadingHeight = ui::metrics::detailsHeader;

std::wstring peer_tile_name(std::wstring_view name) {
    size_t end = 0;
    for (int count = 0; end < name.size() && count < peerNameCharacters; ++count) {
        if (IS_HIGH_SURROGATE(name[end]) && end + 1 < name.size() && IS_LOW_SURROGATE(name[end + 1]))
            ++end;
        ++end;
    }
    std::wstring caption(name.substr(0, end));
    if (end < name.size()) caption += L"...";
    return caption;
}

struct App;
struct SendJob {
    std::uint64_t id{};
    lan::Peer peer;
    std::vector<lan::fs::path> paths;
};
constexpr UINT transferListChanged = WM_APP + 4;

struct TransferDialog {
    App& app;
    ui::DialogAppearance appearance;
    bool history;
    std::vector<lan::TransferRecord> records;
};
INT_PTR CALLBACK transfer_dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp);
INT_PTR CALLBACK batch_dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp);
LRESULT CALLBACK peer_list_proc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);

class PeerDropTarget final : public IDropTarget {
public:
    explicit PeerDropTarget(App& app) : app_(&app) {}
    void detach() noexcept { app_ = nullptr; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL point, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL point, DWORD* effect) override;
    HRESULT STDMETHODCALLTYPE DragLeave() override;
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL point, DWORD* effect) override;

private:
    App* app_;
    ULONG references_ = 1; // OLE invokes the target in the window's apartment.
    bool shellFiles_ = false;
};

struct Approval {
    explicit Approval(std::vector<lan::Offer> items) : offers(std::move(items)) {}
    const std::vector<lan::Offer> offers;
    std::mutex mutex;
    std::condition_variable_any changed;
    std::optional<std::vector<bool>> accepted;

    void reply(bool value) {
        reply(std::vector<bool>(offers.size(), value));
    }
    void reply(std::vector<bool> value) {
        std::lock_guard lock(mutex);
        if (!accepted) accepted = std::move(value);
        changed.notify_all();
    }
    std::vector<bool> wait(std::stop_token stop, const lan::ConnectionAlive& connected) {
        std::unique_lock lock(mutex);
        const auto deadline = std::chrono::steady_clock::now() + 90s;
        while (!accepted && !stop.stop_requested() &&
               std::chrono::steady_clock::now() < deadline && connected()) {
            changed.wait_for(lock, stop, 250ms, [&] { return accepted.has_value(); });
        }
        return !stop.stop_requested() && accepted ? std::move(*accepted) : std::vector<bool>{};
    }
};
struct BatchDialog {
    App& app;
    ui::DialogAppearance appearance;
    std::shared_ptr<Approval> request;
};

struct TransferRow {
    bool progress{}, pause{}, resume{}, stop{}, approval{};
    bool operator==(const TransferRow&) const = default;

    int height(bool stacked) const {
        if (approval) return 76;
        if (progress) return stacked ? 98 : 82;
        return 38;
    }
};

struct TransferLine {
    HWND heading{}, status{}, item{}, bytes{}, rates{}, bar{};
    std::array<HWND, 3> actions{};
    std::shared_ptr<lan::Control> control;
    std::optional<lan::ProgressInfo> last;
    std::wstring activity;
    lan::TransferState state = lan::TransferState::running;
    ui::Status tone = ui::Status::normal;
    TransferRow row;
    ULONGLONG updated{};
};

std::wstring format_transfer_duration(double seconds) {
    if (seconds < 0.1) return L"0.1초 미만";
    if (seconds < 10) {
        const auto tenths = static_cast<int>(std::round(seconds * 10));
        return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10) + L"초";
    }
    const auto whole = static_cast<std::uint64_t>(std::round(seconds));
    if (whole < 60) return std::to_wstring(whole) + L"초";
    if (whole < 3600) return std::to_wstring(whole / 60) + L"분 " + std::to_wstring(whole % 60) + L"초";
    return std::to_wstring(whole / 3600) + L"시간 " + std::to_wstring(whole / 60 % 60) + L"분";
}

struct TransferSummary {
    double totalBytes{}, transferredBytes{}, seconds{};

    void add(const lan::Result& result, double elapsed) {
        totalBytes += static_cast<double>(result.bytes);
        transferredBytes += static_cast<double>(result.bytes - result.resumed);
        seconds += elapsed;
    }

    ui::CompletionNotice notice(std::wstring notificationTitle, std::wstring detail) const {
        const auto speed = seconds > 0 ? lan::format_progress_bytes(transferredBytes / seconds) + L"/s" :
                           transferredBytes == 0 ? L"0 B/s" : L"—";
        return {std::move(notificationTitle), std::move(detail),
                {{{L"전체 용량", lan::format_progress_bytes(totalBytes)}, {L"소요 시간", format_transfer_duration(seconds)},
                  {L"평균 속도", speed}}}, {}, {}, {}};
    }
};

struct PreferencesDialog {
    ui::DialogAppearance appearance;
    lan::fs::path folder;
    std::wstring name;
    bool icons;
    bool rateEnabled;
    unsigned rateLimit;
};

INT_PTR CALLBACK settings_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int nameField = 3001, themeField = 3003, errorLabel = 3004, peerViewField = 3005;
    constexpr int limitToggle = 3006, limitField = 3007;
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
        const HWND theme = GetDlgItem(dialog, themeField);
        SendMessageW(theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"밝은 테마"));
        SendMessageW(theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"어두운 테마"));
        SendMessageW(theme, CB_SETCURSEL, input->appearance.theme == ui::Theme::dark, 0);
        const HWND peerView = GetDlgItem(dialog, peerViewField);
        SendMessageW(peerView, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"목록"));
        SendMessageW(peerView, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"아이콘"));
        SendMessageW(peerView, CB_SETCURSEL, input->icons, 0);
        const HWND limiter = GetDlgItem(dialog, limitToggle);
        SendMessageW(limiter, BM_SETCHECK, input->rateEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        (void)ui::style_tool_button(limiter, input->appearance.core, ui::ToolIcon::none, ui::ToolLabel::toggle);
        SetDlgItemInt(dialog, limitField, input->rateLimit, FALSE);
        const HWND rate = GetDlgItem(dialog, limitField);
        SendMessageW(rate, EM_SETLIMITTEXT, 7, 0);
        EnableWindow(rate, input->rateEnabled);
        ui::style_dialog_field(rate, input->appearance.core);
        (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
        ui::style_dialog_field(edit, input->appearance.core);
        return TRUE;
    }
    if (message != WM_COMMAND || !input) return FALSE;
    if (LOWORD(wp) == limitToggle) {
        EnableWindow(GetDlgItem(dialog, limitField), IsDlgButtonChecked(dialog, limitToggle) == BST_CHECKED);
        return TRUE;
    }
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    const bool rateEnabled = IsDlgButtonChecked(dialog, limitToggle) == BST_CHECKED;
    wchar_t rateText[8]{};
    GetDlgItemTextW(dialog, limitField, rateText, static_cast<int>(std::size(rateText)));
    const auto rate = lan::parse_rate_limit(rateText);
    if (rateEnabled && !rate) {
        SetDlgItemTextW(dialog, errorLabel, L"64~1048576 KiB/s 범위에서 입력하세요.");
        SetFocus(GetDlgItem(dialog, limitField));
        return TRUE;
    }
    wchar_t buffer[lan::maximumPcName + 1]{};
    GetDlgItemTextW(dialog, nameField, buffer, static_cast<int>(std::size(buffer)));
    try {
        if (input->name != buffer) lan::save_pc_name(input->folder, buffer);
    } catch (const lan::Error& error) {
        SetDlgItemTextW(dialog, errorLabel, error.message.c_str());
        return TRUE;
    }
    input->name = buffer;
    input->icons = SendDlgItemMessageW(dialog, peerViewField, CB_GETCURSEL, 0, 0) == 1;
    input->rateEnabled = rateEnabled;
    if (rate) input->rateLimit = *rate;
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
        icons = std::ifstream(data / L"peer-view.txt").get() == '1';
        std::ifstream rate(data / L"rate-limit.txt");
        unsigned savedRate{};
        if (rate >> rateEnabled >> savedRate; savedRate >= 64 && savedRate <= 1048576) rateLimit = savedRate;
        else rateEnabled = false;
        std::ifstream choices(data / L"peer-options.txt");
        std::string choice, id;
        while (choices >> choice >> id) {
            if (choice == "favorite") favorites.insert(id);
            else if (choice == "automatic" && id.size() == 64 && id.find_first_not_of("0123456789abcdef") == id.npos)
                automaticPeers.insert(id);
        }
    }
    ~App() {
        if (pcImage) DestroyIcon(pcImage);
        if (offlinePcImage) DestroyIcon(offlinePcImage);
    }

    lan::fs::path data, destination, toolbarFile;
    ui::Context context;
    ui::ToolbarLayout toolbar;
    ui::CompletionToasts toasts;
    ui::Theme theme;
    std::wstring pcName;
    lan::AdvertisedName advertised;
    bool icons{};
    bool rateEnabled{};
    unsigned rateLimit = 10240;
    ui::DetailImages peerImages;
    HICON pcImage{}, offlinePcImage{};
    int pcIcon = -1;
    int peerFrameSize = 0;
    int peerListWidth = 0;
    PeerDropTarget* dropTarget{};
    HWND window{}, sendButton{}, folder{}, gear{}, historyButton{}, refreshButton{}, queueButton{}, peerList{}, peerLabel{},
         yes{}, no{};
    HWND historyDialog{}, queueDialog{}, batchDialog{};
    TransferLine outbound, inbound;
    RECT footer{};
    int footerDivider{};
    HICON icon{};
    UINT taskbarCreated{};
    bool trayInstalled{}, sending{}, exiting{}, scanningPeers{};
    std::vector<lan::Peer> peers, peersSeenDuringScan;
    std::vector<HWND> peerToggles;
    std::set<std::string> favorites, automaticPeers;
    std::mutex automaticMutex;
    std::deque<SendJob> queued;
    std::uint64_t nextJobId{};
    std::shared_ptr<Approval> pending;
    std::mutex mailboxMutex;
    std::vector<std::function<void()>> mailbox;
    std::jthread receiver, sender, peerSearch;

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
        sendButton = control(L"BUTTON", L"보내기", WS_TABSTOP, sendMenu);
        folder = control(L"BUTTON", L"받은 폴더", WS_TABSTOP, openFolder);
        gear = control(L"BUTTON", L"설정", WS_TABSTOP, settings);
        historyButton = control(L"BUTTON", L"전송 기록", WS_TABSTOP, transferHistory);
        refreshButton = control(L"BUTTON", L"새로 고침", WS_TABSTOP, refreshPeers);
        queueButton = control(L"BUTTON", L"대기열", WS_TABSTOP, sendQueue);
        peerLabel = control(L"STATIC", L"주변 PC", SS_OWNERDRAW);
        peerList = control(WC_LISTVIEWW, L"주변 PC", WS_TABSTOP | WS_CLIPCHILDREN | LVS_REPORT | LVS_SINGLESEL |
                           LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS | LVS_AUTOARRANGE | LVS_NOLABELWRAP);
        SetWindowLongPtrW(peerList, GWL_EXSTYLE, GetWindowLongPtrW(peerList, GWL_EXSTYLE) | WS_EX_CONTROLPARENT);
        SetWindowSubclass(peerList, peer_list_proc, 1, reinterpret_cast<DWORD_PTR>(this));
        ListView_SetExtendedListViewStyle(peerList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT;
        column.pszText = const_cast<wchar_t*>(L"PC 이름");
        ListView_InsertColumn(peerList, 0, &column);
        column.pszText = const_cast<wchar_t*>(L"IPv4 주소");
        ListView_InsertColumn(peerList, 1, &column);
        column.pszText = const_cast<wchar_t*>(L"상태");
        ListView_InsertColumn(peerList, 2, &column);
        ListView_SetView(peerList, icons ? LV_VIEW_ICON : LV_VIEW_DETAILS);
        create_line(outbound, false);
        create_line(inbound, true);
        yes = control(L"BUTTON", L"받기", WS_TABSTOP | BS_OWNERDRAW, acceptFile);
        no = control(L"BUTTON", L"거절", WS_TABSTOP | BS_OWNERDRAW, declineFile);
        ui::add_tooltip(sendButton, L"선택한 PC에 보낼 파일 또는 폴더 선택");
        ui::add_tooltip(folder, L"받은 파일 폴더 열기");
        ui::add_tooltip(gear, L"설정");
        ui::add_tooltip(historyButton, L"전송 기록");
        ui::add_tooltip(refreshButton, L"주변 PC 새로 고침");
        ui::add_tooltip(queueButton, L"전송 대기열");
        toolbar.attach_file(window, context, toolbarFile.c_str());
        apply_theme(GetDpiForWindow(window));
        update_commands();
    }
    void create_line(TransferLine& line, bool receiving) {
        constexpr DWORD text = SS_NOPREFIX | SS_CENTERIMAGE | SS_ENDELLIPSIS;
        line.heading = control(L"STATIC", receiving ? L"받기" : L"보내기", text);
        line.status = control(L"STATIC", receiving ? L"시작 중…" : L"대기 중", text);
        line.item = control(L"STATIC", L"", text);
        line.bytes = control(L"STATIC", L"", text);
        line.rates = control(L"STATIC", L"", text);
        line.bar = control(PROGRESS_CLASSW, receiving ? L"받기 진행률" : L"보내기 진행률", PBS_SMOOTH);
        const int ids[]{receiving ? pauseReceive : pauseSend, receiving ? resumeReceive : resumeSend,
                        receiving ? stopReceive : cancelSend};
        const wchar_t* sendingTips[]{L"보내기 일시 정지", L"보내기 재개", L"보내기 정지"};
        const wchar_t* receivingTips[]{L"받기 일시 정지", L"받기 재개", L"받기 정지"};
        for (size_t index = 0; index < line.actions.size(); ++index) {
            const auto* label = (receiving ? receivingTips : sendingTips)[index];
            line.actions[index] = control(L"BUTTON", label, WS_TABSTOP, ids[index]);
            ui::add_tooltip(line.actions[index], label);
        }
        SendMessageW(line.bar, PBM_SETRANGE32, 0, 1000);
    }
    void apply_theme(UINT dpi) {
        if (!context.update_resources(dpi, theme)) return;
        context.apply_window_theme(window);
        for (HWND item : {sendButton, folder, gear, historyButton, refreshButton, queueButton, peerLabel, peerList, yes, no})
            context.set_font(item);
        context.set_font(peerLabel, ui::Type::strong);
        (void)ui::style_tool_button(sendButton, context, ui::ToolIcon::folder, ui::ToolLabel::menu);
        (void)ui::style_tool_button(folder, context, ui::ToolIcon::explorer);
        (void)ui::style_tool_button(gear, context, ui::ToolIcon::settings, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(historyButton, context, ui::ToolIcon::history, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(refreshButton, context, ui::ToolIcon::refresh, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(queueButton, context, ui::ToolIcon::columns);
        (void)ui::style_list(context, peerList);
        (void)ui::style_button(yes, ui::Button::primary);
        (void)ui::style_button(no, ui::Button::secondary);
        for (auto* line : {&outbound, &inbound}) {
            context.set_font(line->heading, ui::Type::strong);
            context.set_font(line->status);
            for (HWND item : {line->item, line->bytes, line->rates}) context.set_font(item);
            const ui::ToolIcon actions[]{ui::ToolIcon::pause, ui::ToolIcon::play, ui::ToolIcon::stop};
            for (size_t index = 0; index < line->actions.size(); ++index)
                (void)ui::style_tool_button(line->actions[index], context, actions[index], ui::ToolLabel::iconOnly);
            ui::style_compact_progress(context, line->bar);
        }
        if (icons) set_pc_icon();
        for (const auto toggle : peerToggles)
            (void)ui::style_tool_button(toggle, context, ui::ToolIcon::none, ui::ToolLabel::toggle);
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
        constexpr int sendWidth = 90;
        const int gearLeft = width - button - top;
        const int historyLeft = gearLeft - button - top;
        const int refreshLeft = historyLeft - button - top;
        ui::place(sendButton, context.rect(top, top, top + sendWidth, top + button));
        ui::place(gear, context.rect(gearLeft, top, gearLeft + button, top + button));
        ui::place(historyButton, context.rect(historyLeft, top, historyLeft + button, top + button));
        ui::place(refreshButton, context.rect(refreshLeft, top, refreshLeft + button, top + button));
        toolbar.place(context.rect(top + sendWidth + top, top, refreshLeft - top, top + button),
                      {{{folder, 91}, {queueButton, 88}}}, context.px(top), context.px(width - top));
        const int contentTop = static_cast<int>(toolbar.rows()) * row + edge;
        const bool stacked = width < 408;
        const int receiveY = height - inbound.row.height(stacked);
        const int sendY = receiveY - outbound.row.height(stacked);
        footer = context.rect(0, sendY, width, height);
        footerDivider = context.px(receiveY);
        ui::place(peerLabel, context.rect(edge, contentTop, width - edge, contentTop + peerHeadingHeight));
        const auto peerBounds = context.rect(edge, contentTop + peerHeadingHeight + gap,
                                             width - edge, sendY - edge);
        ui::place(peerList, peerBounds);
        const int listWidth = peerBounds.right - peerBounds.left;
        if (icons && peerListWidth != listWidth) ListView_Arrange(peerList, LVA_DEFAULT);
        peerListWidth = listWidth;
        sync_peer_switches();
        if (!icons) {
            const int addressWidth = context.px(112), stateWidth = context.px(72);
            ListView_SetColumnWidth(peerList, 0, std::max(context.px(72), context.px(width - edge * 2) -
                                    addressWidth - stateWidth - GetSystemMetricsForDpi(SM_CXVSCROLL, context.dpi())));
            ListView_SetColumnWidth(peerList, 1, addressWidth);
            ListView_SetColumnWidth(peerList, 2, stateWidth);
        }
        place_line(outbound, sendY, width, stacked);
        place_line(inbound, receiveY, width, stacked);
        InvalidateRect(window, nullptr, FALSE);
    }

    void place_line(const TransferLine& line, int y, int width, bool stacked) const {
        constexpr int edge = ui::space::md, button = ui::metrics::toolbarButton, gap = ui::space::xs;
        constexpr int headWidth = 48, approvalWidth = ui::metrics::dialogActionWidth, textRow = 16;
        const auto& row = line.row;
        const int right = width - edge;
        const int top = y + 5;
        const int stopX = right - button;
        const int toggleX = stopX - gap - button;
        const int declineX = right - approvalWidth;
        const int acceptX = declineX - gap - approvalWidth;
        const int statusRight = row.approval ? acceptX - ui::space::sm :
                                row.pause || row.resume ? toggleX - ui::space::sm :
                                row.stop ? stopX - ui::space::sm : right;
        const int detailTop = top + button + 2;
        const int statsTop = detailTop + textRow;
        const int ratesTop = statsTop + (stacked ? textRow : 0);
        const int progressY = ratesTop + textRow + gap;
        const int ratesX = stacked ? edge : right - 180;
        const HWND focused = GetFocus();
        const ui::WindowPlacement items[]{
            {line.heading, context.rect(edge, top, edge + headWidth, top + button), 1},
            {line.status, context.rect(edge + headWidth, top, statusRight, top + button), 1},
            {line.item, context.rect(edge, detailTop, right, statsTop), row.progress || row.approval ? 1 : -1},
            {line.bytes, context.rect(edge, statsTop, stacked || row.approval ? right : ratesX - gap, statsTop + textRow),
             row.progress || row.approval ? 1 : -1},
            {line.rates, context.rect(ratesX, ratesTop, right, ratesTop + textRow), row.progress ? 1 : -1},
            {line.bar, context.rect(edge, progressY, right, progressY + 5), row.progress ? 1 : -1},
            {line.actions[0], context.rect(toggleX, top, toggleX + button, top + button), row.pause ? 1 : -1},
            {line.actions[1], context.rect(toggleX, top, toggleX + button, top + button), row.resume ? 1 : -1},
            {line.actions[2], context.rect(stopX, top, right, top + button), row.stop ? 1 : -1},
            {&line == &inbound ? yes : nullptr, context.rect(acceptX, top, acceptX + approvalWidth, top + button),
             row.approval ? 1 : -1},
            {&line == &inbound ? no : nullptr, context.rect(declineX, top, right, top + button),
             row.approval ? 1 : -1}
        };
        ui::place_windows(items);
        for (const auto& item : items) {
            if (item.window && item.window == focused && item.visibility < 0) {
                SetFocus(row.resume ? line.actions[1] : row.pause ? line.actions[0] :
                         row.stop ? line.actions[2] : peerList);
                break;
            }
        }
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
    void restore() {
        const bool minimized = IsIconic(window) != FALSE;
        const bool reopening = minimized || !IsWindowVisible(window);
        ShowWindow(window, minimized ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window);
        if (reopening) refresh_peers();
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
        PreferencesDialog dialog{ui::DialogAppearance(theme, 3004), data, pcName, icons, rateEnabled, rateLimit};
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(102), window, settings_proc,
                            reinterpret_cast<LPARAM>(&dialog)) != IDOK) return;
        pcName = std::move(dialog.name);
        advertised.set(pcName);
        if (rateEnabled != dialog.rateEnabled || rateLimit != dialog.rateLimit) {
            rateEnabled = dialog.rateEnabled;
            rateLimit = dialog.rateLimit;
            std::ofstream(data / L"rate-limit.txt") << rateEnabled << ' ' << rateLimit << '\n';
        }
        const bool themeChanged = theme != dialog.appearance.theme;
        if (themeChanged) {
            theme = dialog.appearance.theme;
            std::ofstream(data / L"theme.txt") << (theme == ui::Theme::dark ? '1' : '0');
        }
        if (icons != dialog.icons) set_peer_view(dialog.icons);
        else if (themeChanged) apply_theme(GetDpiForWindow(window));
    }
    void set_pc_icon() {
        // Measure ten full-width letters in the tile's font at the current DPI.
        RECT measure{};
        if (const HDC dc = GetDC(peerList)) {
            const auto oldFont = SelectObject(dc, context.font());
            constexpr wchar_t sample[] = L"가나다라마바사아자차";
            static_assert(std::size(sample) - 1 == peerNameCharacters);
            DrawTextW(dc, sample, -1, &measure, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, oldFont);
            ReleaseDC(peerList, dc);
        }
        const int frameDip = std::max(ui::metrics::fileIcon * 2 + ui::space::lg, context.dip(measure.right));
        if (!peerImages.reset_icons(peerList, context.dpi(), frameDip)) return;
        peerFrameSize = context.px(frameDip);
        if (!pcImage) {
            SHSTOCKICONINFO device{};
            device.cbSize = sizeof(device);
            if (SUCCEEDED(SHGetStockIconInfo(SIID_DESKTOPPC, SHGSI_ICON | SHGSI_LARGEICON, &device)))
                pcImage = device.hIcon;
        }
        if (pcImage && !offlinePcImage) offlinePcImage = ui::copy_grayscale_icon(pcImage);
        pcIcon = peerImages.add(pcImage);
        ListView_SetIconSpacing(peerList, context.px(frameDip + ui::space::lg),
                               context.px(frameDip + ui::metrics::bodyText + ui::space::xl + ui::metrics::toolbarButton));
        ListView_Arrange(peerList, LVA_DEFAULT);
    }
    bool peer_frame(int row, RECT& frame) const {
        if (!peerFrameSize || !ListView_GetItemRect(peerList, row, &frame, LVIR_ICON)) return false;
        frame.left += (frame.right - frame.left - peerFrameSize) / 2;
        frame.right = frame.left + peerFrameSize;
        frame.top = frame.bottom - peerFrameSize;
        return true;
    }
    LRESULT draw_peer(NMLVCUSTOMDRAW& draw) const {
        const auto& item = draw.nmcd;
        if (item.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (item.dwDrawStage != CDDS_ITEMPREPAINT || item.dwItemSpec >= peers.size()) return CDRF_DODEFAULT;
        const int row = static_cast<int>(item.dwItemSpec);
        RECT frame{};
        if (!peer_frame(row, frame)) return CDRF_DODEFAULT;
        const auto state = ListView_GetItemState(peerList, row, LVIS_SELECTED | LVIS_FOCUSED | LVIS_DROPHILITED);
        const auto& peer = peers[row];
        const auto& colors = context.colors();
        const auto image = peer.online || !offlinePcImage ? pcImage : offlinePcImage;
        ui::paint_framed_icon(item.hdc, frame, context, image, (state & LVIS_SELECTED) != 0,
                             (state & LVIS_FOCUSED) != 0 && GetFocus() == peerList,
                             (state & LVIS_DROPHILITED) != 0);
        if (favorites.contains(peer_choice(peer))) {
            context.text(item.hdc, {frame.right - context.px(ui::space::xl), frame.top + context.px(ui::space::xs),
                                    frame.right - context.px(ui::space::xs), frame.top + context.px(ui::space::xl)},
                         L"★", ui::Type::body, peer.online ? colors.accent : colors.muted);
        }
        RECT caption{frame.left - context.px(ui::space::sm), frame.bottom + context.px(2),
                     frame.right + context.px(ui::space::sm), frame.bottom + context.px(ui::metrics::bodyText + ui::space::sm)};
        const auto label = peer_tile_name(peer.name);
        context.text(item.hdc, caption, label.c_str(), ui::Type::body, peer.online ? colors.text : colors.muted,
                     DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        return CDRF_SKIPDEFAULT;
    }
    static std::string peer_choice(const lan::Peer& peer) {
        return peer.deviceId.empty() ? "ip:" + lan::utf8(peer.address) : peer.deviceId;
    }
    bool approved_device(const std::string& id) {
        if (id.empty()) return false;
        std::lock_guard lock(automaticMutex);
        return automaticPeers.contains(id);
    }
    void save_peer_choices() {
        const auto temporary = data / L"peer-options.tmp";
        std::ofstream output(temporary, std::ios::trunc);
        for (const auto& id : favorites) output << "favorite " << id << '\n';
        {
            std::lock_guard lock(automaticMutex);
            for (const auto& id : automaticPeers) output << "automatic " << id << '\n';
        }
        output.close();
        if (output) MoveFileExW(temporary.c_str(), (data / L"peer-options.txt").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    void toggle_auto_approval(size_t row) {
        if (row >= peers.size() || peers[row].deviceId.empty()) return;
        const auto& id = peers[row].deviceId;
        bool enabled;
        {
            std::lock_guard lock(automaticMutex);
            enabled = automaticPeers.erase(id) == 0;
            if (enabled) automaticPeers.insert(id);
        }
        if (row < peerToggles.size()) SendMessageW(peerToggles[row], BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
        save_peer_choices();
    }
    void rebuild_peer_switches() {
        for (const auto toggle : peerToggles) DestroyWindow(toggle);
        peerToggles.clear();
        if (!icons) return;
        for (const auto& peer : peers) {
            const HWND toggle = CreateWindowExW(0, L"BUTTON", L"자동 승인",
                                               WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX,
                                               0, 0, 0, 0, peerList, nullptr, GetModuleHandleW(nullptr), nullptr);
            peerToggles.push_back(toggle);
            (void)ui::style_tool_button(toggle, context, ui::ToolIcon::none, ui::ToolLabel::toggle);
            SendMessageW(toggle, BM_SETCHECK, approved_device(peer.deviceId) ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(toggle, !peer.deviceId.empty());
            ui::add_tooltip(toggle, peer.deviceId.empty() ? L"자동 승인을 사용하려면 상대 PC의 FW3 Transfer를 업데이트하세요." :
                                                           L"이 PC의 전송 요청 자동 승인");
        }
        sync_peer_switches();
    }
    void sync_peer_switches() const {
        if (peerToggles.empty()) return;
        RECT client{};
        GetClientRect(peerList, &client);
        std::vector<ui::WindowPlacement> placements;
        placements.reserve(peerToggles.size());
        const int width = context.px(104);
        for (int row = 0; row < static_cast<int>(peerToggles.size()); ++row) {
            RECT frame{}, visible{};
            const bool found = icons && peer_frame(row, frame);
            const auto left = (frame.left + frame.right - width) / 2;
            const auto top = frame.bottom + context.px(ui::metrics::bodyText + ui::space::sm + ui::space::xs);
            const RECT area{left, top, left + width, top + context.px(ui::metrics::toolbarButton)};
            placements.push_back({peerToggles[row], area, found && IntersectRect(&visible, &area, &client) ? 1 : -1});
        }
        ui::place_windows(placements);
    }
    void sort_peers() {
        std::ranges::sort(peers, [this](const auto& a, const auto& b) {
            const bool aFavorite = favorites.contains(peer_choice(a)), bFavorite = favorites.contains(peer_choice(b));
            if (aFavorite != bFavorite) return aFavorite;
            if (a.online != b.online) return a.online;
            return a.name == b.name ? a.address < b.address : a.name < b.name;
        });
    }
    void show_peer_menu(POINT point) {
        const auto row = selected();
        if (row < 0 || static_cast<size_t>(row) >= peers.size()) return;
        const auto peer = peers[row];
        if (point.x == -1 && point.y == -1) {
            RECT area{};
            ListView_GetItemRect(peerList, row, &area, LVIR_BOUNDS);
            point = {area.left, area.bottom};
            ClientToScreen(peerList, &point);
        }
        const auto choice = peer_choice(peer);
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, peerFavorite, favorites.contains(choice) ? L"즐겨찾기 해제" : L"즐겨찾기에 고정");
        if (!peer.deviceId.empty())
            AppendMenuW(menu, MF_STRING | (approved_device(peer.deviceId) ? MF_CHECKED : 0),
                        peerAutomatic, L"자동 승인");
        const auto command = ui::track_popup_menu(context, menu, TPM_RETURNCMD, point.x, point.y, window);
        DestroyMenu(menu);
        if (command == peerFavorite) {
            if (!favorites.erase(choice)) favorites.insert(choice);
            save_peer_choices();
            sort_peers();
            populate_peers(peer.address);
        } else if (command == peerAutomatic) {
            const auto current = std::ranges::find(peers, peer.deviceId, &lan::Peer::deviceId);
            if (current != peers.end()) toggle_auto_approval(static_cast<size_t>(current - peers.begin()));
        }
    }
    int drop_peer(POINTL screen) const {
        if (exiting || !IsWindowEnabled(window)) return -1;
        LVHITTESTINFO hit{};
        hit.pt = {screen.x, screen.y};
        ScreenToClient(peerList, &hit.pt);
        const auto row = ListView_HitTest(peerList, &hit);
        if (row < 0 || static_cast<size_t>(row) >= peers.size() || !peers[row].online) return -1;
        if (!icons) return (hit.flags & LVHT_ONITEM) ? row : -1;
        RECT frame{};
        return peer_frame(row, frame) && PtInRect(&frame, hit.pt) ? row : -1;
    }
    void highlight_drop_peer(int row) const {
        const int previous = ListView_GetNextItem(peerList, -1, LVNI_DROPHILITED);
        if (previous == row) return;
        if (previous >= 0) ListView_SetItemState(peerList, previous, 0, LVIS_DROPHILITED);
        if (row >= 0) ListView_SetItemState(peerList, row, LVIS_DROPHILITED, LVIS_DROPHILITED);
    }
    void register_drop_target() {
        auto* target = new (std::nothrow) PeerDropTarget(*this);
        if (!target) return;
        if (SUCCEEDED(RegisterDragDrop(peerList, target))) dropTarget = target;
        else target->Release();
    }
    void revoke_drop_target() {
        if (!dropTarget) return;
        dropTarget->detach();
        RevokeDragDrop(peerList);
        dropTarget->Release();
        dropTarget = nullptr;
    }
    void show_send_menu() {
        if (!IsWindowEnabled(sendButton)) return;
        RECT bounds{};
        GetWindowRect(sendButton, &bounds);
        const HMENU menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, sendFile, L"파일 보내기");
        AppendMenuW(menu, MF_STRING, sendFolder, L"폴더 보내기");
        const auto command = ui::track_popup_menu(context, menu, TPM_RETURNCMD, bounds.left, bounds.bottom, window,
                                                  {{sendFile, ui::ToolIcon::files}, {sendFolder, ui::ToolIcon::tree}},
                                                  sendButton);
        DestroyMenu(menu);
        if (command) choose_send(command == sendFolder);
    }
    void open_received_folder() const {
        ShellExecuteW(window, L"open", destination.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    void show_transfer_dialog(bool history) {
        TransferDialog dialog{*this, ui::DialogAppearance(theme), history, {}};
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(104), window, transfer_dialog_proc,
                        reinterpret_cast<LPARAM>(&dialog));
    }
    void queue_changed() {
        const auto label = queued.empty() ? L"대기열" : L"대기열 " + std::to_wstring(queued.size());
        SetWindowTextW(queueButton, label.c_str());
        if (queueDialog) PostMessageW(queueDialog, transferListChanged, 0, 0);
    }
    void history_changed() const {
        if (historyDialog) PostMessageW(historyDialog, transferListChanged, 0, 0);
    }
    void set_peer_view(bool asIcons) {
        if (icons == asIcons) return;
        const auto selection = selected();
        const auto address = selection >= 0 ? peers[selection].address : std::wstring{};
        icons = asIcons;
        std::ofstream(data / L"peer-view.txt") << (icons ? '1' : '0');
        ListView_SetView(peerList, icons ? LV_VIEW_ICON : LV_VIEW_DETAILS);
        apply_theme(GetDpiForWindow(window));
        populate_peers(address);
    }

    int selected() const { return ListView_GetNextItem(peerList, -1, LVNI_SELECTED); }
    void update_commands() {
        const bool canSend = !exiting && selected() >= 0;
        ui::set_tool_button_enabled(sendButton, canSend);
        ui::set_tool_button_enabled(refreshButton, !exiting && !scanningPeers);
        bool changed = false;
        for (auto* line : {&outbound, &inbound}) {
            const bool active = line->control && !line->control->token().stop_requested() &&
                (line->state == lan::TransferState::running || line->state == lan::TransferState::paused);
            const bool approval = line == &inbound && pending != nullptr;
            const bool showActions = active && !approval && !exiting;
            const bool remote = showActions && line->control->supports_remote();
            const TransferRow row{
                active && line->last.has_value() && !approval,
                remote && line->last && !line->last->complete && line->state == lan::TransferState::running,
                remote && line->state == lan::TransferState::paused,
                showActions,
                approval
            };
            changed |= row != line->row;
            line->row = row;
        }
        if (changed) layout();
    }
    LRESULT footer_label_colors(HWND label, HDC dc) const {
        for (const auto* line : {&outbound, &inbound}) {
            COLORREF color{};
            if (label == line->heading || label == line->item) color = context.colors().text;
            else if (label == line->status) color = context.status_color(line->tone);
            else if (label == line->bytes || label == line->rates) color = context.colors().muted;
            else continue;
            SetTextColor(dc, color);
            SetBkColor(dc, context.colors().subtle);
            SetDCBrushColor(dc, context.colors().subtle);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
        return 0;
    }
    static bool same_peer(const lan::Peer& first, const lan::Peer& second) {
        if (!first.deviceId.empty() && !second.deviceId.empty()) return first.deviceId == second.deviceId;
        return first.address == second.address;
    }
    std::wstring selected_peer_address() const {
        const int index = selected();
        return index >= 0 && static_cast<size_t>(index) < peers.size() ? peers[index].address : std::wstring{};
    }
    bool merge_peer(const lan::Peer& event, std::wstring& selectedAddress) {
        const auto matches = [&](const auto& peer) { return same_peer(event, peer); };
        const auto existing = std::ranges::find_if(peers, matches);
        if (existing == peers.end()) {
            if (!event.online) return false;
            peers.push_back(event);
        } else if (!event.online) {
            if (existing->session != event.session || !existing->online) return false;
            existing->online = false;
        } else {
            if (event.session.empty() && !existing->session.empty() && existing->online) return false;
            if (event.deviceId.empty() && !existing->deviceId.empty() && event.session == existing->session) {
                if (existing->online) return false;
                existing->online = true;
                return true;
            }
            if (existing->online && existing->session == event.session && existing->name == event.name &&
                existing->address == event.address && existing->deviceId == event.deviceId) return false;
            if (existing->address == selectedAddress) selectedAddress = event.address;
            *existing = event;
        }
        return true;
    }
    void update_peer(const lan::Peer& event) {
        if (scanningPeers && std::ranges::none_of(peersSeenDuringScan, [&](const auto& seen) { return same_peer(seen, event); }))
            peersSeenDuringScan.push_back(event);
        auto selection = selected_peer_address();
        if (merge_peer(event, selection)) {
            sort_peers();
            populate_peers(selection);
        }
    }
    void set_peer_heading(const wchar_t* label) const {
        SetWindowTextW(peerLabel, label);
        InvalidateRect(peerLabel, nullptr, FALSE);
    }
    void finish_peer_refresh(std::optional<std::vector<lan::Peer>> found) {
        scanningPeers = false;
        set_peer_heading(found ? L"주변 PC" : L"주변 PC · 확인 실패");
        if (found) {
            const auto observed = [&](const lan::Peer& peer) {
                return std::ranges::any_of(peersSeenDuringScan, [&](const auto& seen) { return same_peer(seen, peer); });
            };
            bool changed = false;
            for (auto& peer : peers) {
                if (peer.online && !observed(peer) &&
                    std::ranges::none_of(*found, [&](const auto& reply) { return same_peer(peer, reply); })) {
                    peer.online = false;
                    changed = true;
                }
            }
            auto selection = selected_peer_address();
            for (const auto& reply : *found) {
                // A newer presence event wins, but a reply can fill in its missing device identity.
                const bool addsIdentity = !reply.deviceId.empty() && std::ranges::any_of(peers, [&](const auto& peer) {
                    return peer.online && peer.deviceId.empty() && peer.address == reply.address &&
                           (peer.session == reply.session || peer.session.empty());
                });
                if (!observed(reply) || addsIdentity) changed |= merge_peer(reply, selection);
            }
            if (changed) {
                sort_peers();
                populate_peers(selection);
            }
        }
        peersSeenDuringScan.clear();
        update_commands();
    }
    void refresh_peers() {
        if (scanningPeers || exiting) return;
        scanningPeers = true;
        peersSeenDuringScan.clear();
        set_peer_heading(L"주변 PC · 확인 중");
        update_commands();
        try {
            peerSearch = std::jthread([this, known = peers](std::stop_token stop) {
                std::optional<std::vector<lan::Peer>> found;
                try {
                    found = lan::discover(stop, known);
                } catch (const lan::Error&) {
                } catch (const std::exception&) {
                }
                if (!stop.stop_requested()) {
                    post([this, found = std::move(found)]() mutable { finish_peer_refresh(std::move(found)); });
                }
            });
        } catch (const std::exception&) {
            finish_peer_refresh(std::nullopt);
        }
    }
    void populate_peers(const std::wstring& previous) {
        SendMessageW(peerList, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(peerList);
        for (int row = 0; row < static_cast<int>(peers.size()); ++row) {
            auto& peer = peers[row];
            LVITEMW item{};
            item.mask = LVIF_TEXT | LVIF_IMAGE;
            item.iItem = row;
            item.iImage = pcIcon;
            auto caption = !icons && favorites.contains(peer_choice(peer)) ? L"★ " + peer.name : peer.name;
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
        rebuild_peer_switches();
        InvalidateRect(peerList, nullptr, TRUE);
        update_commands();
    }

    static void progress(HWND bar, std::uint64_t done, std::uint64_t total) {
        const auto position = total ? static_cast<int>(1000.0 * static_cast<double>(done) / static_cast<double>(total))
                                    : 1000;
        SendMessageW(bar, PBM_SETPOS, position, 0);
        InvalidateRect(bar, nullptr, FALSE);
    }
    static void set_status(TransferLine& line, const wchar_t* status, ui::Status tone = ui::Status::normal) {
        line.tone = tone;
        SetWindowTextW(line.status, status);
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
        auto bytes = lan::format_progress_bytes(static_cast<double>(info.done)) + L" / " +
                     lan::format_progress_bytes(static_cast<double>(info.total));
        if (active && info.done < info.total && info.elapsed >= 1.0 && current > 0 && average > 0) {
            const auto seconds = static_cast<double>(info.total - info.done) / average;
            const auto time = seconds >= 60 ? std::ceil(seconds / 60) * 60 : std::max(1., std::ceil(seconds));
            bytes += L" · 약 " + format_transfer_duration(time) + L" 남음";
        }
        SetWindowTextW(line.bytes, bytes.c_str());
        const auto label = L"현재 " + lan::format_progress_bytes(current) + L"/s  ·  평균 " +
                           lan::format_progress_bytes(average) + L"/s";
        SetWindowTextW(line.rates, label.c_str());
    }
    void speed_tick() {
        refresh_rates(outbound);
        refresh_rates(inbound);
        if (!outbound.control && !inbound.control) KillTimer(window, 713);
    }
    void transfer_state(TransferLine& line, lan::TransferState state, bool remote) {
        if (!line.control) return;
        line.state = state;
        switch (state) {
        case lan::TransferState::running: set_status(line, line.activity.c_str()); break;
        case lan::TransferState::paused:
            set_status(line, remote ? L"상대 PC 요청으로 일시 정지됨" : L"일시 정지됨");
            break;
        case lan::TransferState::stopped:
            set_status(line, remote ? L"상대 PC 요청으로 정지됨 · 이어받기 가능" : L"정지됨 · 이어받기 가능");
            break;
        case lan::TransferState::disconnected:
            set_status(line, L"상대 PC와 전송 연결이 끊겼습니다.", ui::Status::error);
            break;
        }
        refresh_rates(line);
        update_commands();
    }
    void choose_send(bool directory = false) {
        const int index = selected();
        if (exiting || index < 0) return;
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
        start_send(peer, std::move(paths));
    }
    void start_send(lan::Peer peer, std::vector<lan::fs::path> paths) {
        if (exiting || paths.empty()) return;
        queued.push_back({++nextJobId, std::move(peer), std::move(paths)});
        start_next_send();
        queue_changed();
    }
    void start_next_send() {
        if (sending || exiting || queued.empty()) return;
        auto job = std::move(queued.front());
        queued.pop_front();
        const auto found = std::ranges::find_if(peers, [&](const auto& peer) {
            return job.peer.deviceId.empty() ? peer.address == job.peer.address && peer.name == job.peer.name :
                                               peer.deviceId == job.peer.deviceId;
        });
        if (found != peers.end()) job.peer = *found;
        auto control = std::make_shared<lan::Control>();
        const auto speedLimit = rateEnabled ? static_cast<std::uint64_t>(rateLimit) * 1024 : 0;
        auto worker = std::jthread([this, peer = std::move(job.peer), control, paths = std::move(job.paths),
                                    speedLimit, senderName = pcName](std::stop_token stop) {
            std::wstring message, firstName;
            TransferSummary summary;
            bool success = false, unavailable = false;
            lan::fs::path attempted = paths.front();
            size_t sentCount = 0;
            double elapsed = 0;
            bool started = false;
            lan::SendOptions options;
            options.control = control;
            options.bytesPerSecond = speedLimit;
            options.reconnectAttempts = 3;
            options.identityFolder = data;
            options.senderName = senderName;
            options.expectedDevice = peer.deviceId;
            if (!peer.session.empty()) options.modern = true;
            options.changed = [this](lan::TransferState state, bool remote) {
                post([this, state, remote] { transfer_state(outbound, state, remote); });
            };
            options.retrying = [this, &started](unsigned attempt) {
                started = false;
                post([this, attempt] {
                    outbound.last.reset();
                    outbound.state = lan::TransferState::running;
                    const auto text = L"연결 복구 중 · " + std::to_wstring(attempt) + L"/3";
                    set_status(outbound, text.c_str());
                    update_commands();
                });
            };
            try {
                lan::send_batch(peer.address, paths, stop, [&](const lan::ProgressInfo& info) {
                        elapsed = info.elapsed;
                        post([this, info, first = !started] {
                            if (first && outbound.state == lan::TransferState::running)
                                set_status(outbound, outbound.activity.c_str());
                            show_progress(outbound, info);
                        });
                        started = true;
                    }, options, [&](size_t index) {
                        attempted = paths[index];
                        elapsed = 0;
                        started = false;
                        const auto name = attempted.lexically_normal().filename().native();
                        post([this, label = L"전송 준비 중 · " + name, peerName = peer.name] {
                            reset_line(outbound);
                            outbound.activity = peerName + L"에 전송 중";
                            set_status(outbound, label.c_str());
                            update_commands();
                        });
                    }, [&](size_t index, const lan::Result& result) {
                        const auto& path = paths[index];
                        const auto name = path.lexically_normal().filename().native();
                        if (!sentCount++) firstName = name;
                        summary.add(result, elapsed);
                        message = (result.resumed ? L"이어보내기 완료 · " : L"완료 · ") + name;
                        lan::append_record(data, {std::time(nullptr), false, true, peer.name, peer.address, path,
                                                 L"완료", result.bytes, elapsed, peer.deviceId});
                        attempted.clear();
                        post([this] { history_changed(); });
                    });
                if (sentCount > 1) message = L"완료 · " + std::to_wstring(sentCount) + L"개 항목";
                success = sentCount > 0;
            } catch (const lan::Error& error) {
                message = error.message;
                unavailable = error.unavailable;
                if (error.item && *error.item < paths.size()) attempted = paths[*error.item];
            } catch (const std::exception& error) {
                message = lan::wide(error.what());
            }
            if (!success && !attempted.empty())
                lan::append_record(data, {std::time(nullptr), false, false, peer.name, peer.address,
                                         attempted, message, 0, elapsed, peer.deviceId});
            if (sentCount > 1) firstName += L" 외 " + std::to_wstring(sentCount - 1) + L"개";
            post([this, message = std::move(message), detail = std::move(firstName), summary, success, unavailable, peer] {
                if (unavailable) {
                    auto event = peer;
                    event.online = false;
                    update_peer(event);
                }
                sending = false;
                outbound.control.reset();
                if (success || outbound.state != lan::TransferState::stopped)
                    set_status(outbound, message.c_str(), success ? ui::Status::positive : ui::Status::error);
                update_commands();
                if (success && !exiting) toasts.push(window, theme, summary.notice(L"보내기 완료", detail));
                history_changed();
                start_next_send();
                queue_changed();
            });
        });
        sending = true;
        outbound.control = std::move(control);
        reset_line(outbound);
        set_status(outbound, L"전송 준비 및 수신 응답 대기 중");
        update_commands();
        sender = std::move(worker);
    }
    void receiving(const lan::Offer& offer) {
        reset_line(inbound);
        inbound.activity = L"전송 중";
        set_status(inbound, (inbound.activity + L" · " + offer.name).c_str());
        update_commands();
    }
    std::vector<bool> approve(const std::vector<lan::Offer>& offers, std::stop_token stop,
                              const lan::ConnectionAlive& connected) {
        if (offers.empty() || stop.stop_requested()) return {};
        if (approved_device(offers.front().deviceId)) return std::vector<bool>(offers.size(), true);
        const auto request = std::make_shared<Approval>(offers);
        post([this, request] {
            reset_line(inbound);
            pending = request;
            const auto& offer = request->offers.front();
            const bool multiple = request->offers.size() > 1;
            double bytes = 0;
            for (const auto& entry : request->offers) bytes += static_cast<double>(entry.size);
            const auto size = lan::format_progress_bytes(bytes);
            const auto detail = size + L" · " + (offer.sender.empty() ? offer.address : offer.sender);
            const auto caption = multiple ? offer.name + L" 외 " + std::to_wstring(request->offers.size() - 1) + L"개" : offer.name;
            set_status(inbound, multiple ? L"묶음 수신 요청" : offer.directory ? L"폴더 수신 요청" : L"파일 수신 요청");
            SetWindowTextW(yes, multiple ? L"항목 선택" : L"받기");
            SetWindowTextW(inbound.item, caption.c_str());
            SetWindowTextW(inbound.bytes, detail.c_str());
            update_commands();
            tray_request(caption + L" · " + detail, offer.directory);
        });
        auto accepted = request->wait(stop, connected);
        post([this, request] {
            if (pending != request) return;
            pending.reset();
            if (batchDialog) EndDialog(batchDialog, IDCANCEL);
            set_status(inbound, L"대기 중");
            update_commands();
        });
        return accepted;
    }
    void accept_pending() {
        if (!pending) return;
        if (pending->offers.size() == 1) {
            pending->reply(true);
        } else {
            BatchDialog dialog{*this, ui::DialogAppearance(theme), pending};
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(105), window, batch_dialog_proc,
                            reinterpret_cast<LPARAM>(&dialog));
        }
    }
    void start_network() {
        receiver = std::jthread([this](std::stop_token stop) {
            std::optional<lan::Offer> incoming;
            double elapsed = 0;
            bool published = false;
            lan::Receiver callbacks;
            callbacks.name = &advertised;
            callbacks.identityFolder = data;
            callbacks.discoveryFailed = [this](std::wstring_view message) {
                post([this, text = std::wstring(message)] { set_status(inbound, text.c_str(), ui::Status::error); });
            };
            callbacks.peerChanged = [this](const lan::Peer& event) {
                post([this, event] { update_peer(event); });
            };
            callbacks.ready = [this] { post([this] { set_status(inbound, L"대기 중"); }); };
            callbacks.accept = [this](const auto& offer, auto token, const auto& connected) {
                const auto choice = approve({offer}, token, connected);
                return !choice.empty() && choice.front();
            };
            callbacks.acceptBatch = [this](const auto& offers, auto token, const auto& connected) {
                return approve(offers, token, connected);
            };
            callbacks.started = [this, &incoming, &elapsed, &published](const auto& offer) {
                incoming = offer;
                elapsed = 0;
                published = false;
                post([this, offer] { receiving(offer); });
            };
            callbacks.active = [this](std::shared_ptr<lan::Control> control, bool) {
                post([this, control = std::move(control)] {
                    inbound.control = control;
                    update_commands();
                });
            };
            callbacks.changed = [this](lan::TransferState state, bool remote) {
                post([this, state, remote] { transfer_state(inbound, state, remote); });
            };
            callbacks.progress = [this, &elapsed, &published](const lan::ProgressInfo& info) {
                elapsed = info.elapsed;
                published = info.complete;
                post([this, info] {
                    if (!inbound.last && inbound.state == lan::TransferState::running)
                        set_status(inbound, inbound.activity.c_str());
                    show_progress(inbound, info);
                });
            };
            callbacks.completed = [this, &incoming, &elapsed](const auto& result) {
                const auto address = incoming ? incoming->address : std::wstring{};
                lan::append_record(data, {std::time(nullptr), true, true, incoming ? incoming->sender : address, address, result.path,
                                         L"완료", result.bytes, elapsed, incoming ? incoming->deviceId : std::string{}});
                incoming.reset();
                post([this, result] {
                    inbound.control.reset();
                    const auto name = result.path.filename().native();
                    const auto status = (result.resumed ? L"이어받기 완료 · " : L"완료 · ") + name;
                    set_status(inbound, status.c_str(), ui::Status::positive);
                    update_commands();
                    history_changed();
                    if (!exiting) {
                        TransferSummary summary;
                        summary.add(result, inbound.last ? inbound.last->elapsed : 0);
                        auto notice = summary.notice(L"받기 완료", name);
                        if (result.fileRenamed) notice.message = L"받은 파일 이름이 중복되어 파일 이름을 변경하였습니다";
                        notice.actionLabel = L"받은 폴더 열기";
                        notice.action = [this] { open_received_folder(); };
                        toasts.push(window, theme, std::move(notice));
                    }
                });
            };
            callbacks.failed = [this, &incoming, &elapsed, &published](std::wstring_view message) {
                if (incoming && !published) {
                    lan::append_record(data, {std::time(nullptr), true, false, incoming->sender, incoming->address,
                                             incoming->name, std::wstring(message), incoming->size, elapsed, incoming->deviceId});
                    incoming.reset();
                }
                post([this, text = std::wstring(message)] {
                    inbound.control.reset();
                    if (inbound.state != lan::TransferState::stopped)
                        set_status(inbound, text.c_str(), ui::Status::error);
                    update_commands();
                    history_changed();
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
        peerSearch.request_stop();
    }

};

LRESULT CALLBACK peer_list_proc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    auto& app = *reinterpret_cast<App*>(ref);
    if (message == WM_COMMAND && HIWORD(wp) == BN_CLICKED) {
        const auto toggle = std::ranges::find(app.peerToggles, reinterpret_cast<HWND>(lp));
        if (toggle != app.peerToggles.end()) {
            app.toggle_auto_approval(static_cast<size_t>(toggle - app.peerToggles.begin()));
            return 0;
        }
    }
    if (message == WM_CONTEXTMENU) {
        const POINT position{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (position.x != -1 || position.y != -1) {
            LVHITTESTINFO hit{};
            hit.pt = position;
            ScreenToClient(window, &hit.pt);
            const int row = ListView_HitTest(window, &hit);
            if (row < 0) return 0;
            ListView_SetItemState(window, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
        app.show_peer_menu(position);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, peer_list_proc, id);
    const auto result = DefSubclassProc(window, message, wp, lp);
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL || message == WM_HSCROLL ||
        message == LVM_SCROLL || message == LVM_ENSUREVISIBLE || message == WM_KEYDOWN)
        app.sync_peer_switches();
    return result;
}

INT_PTR CALLBACK batch_dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int items = 4200, selectAll = 4201, clearAll = 4202;
    auto* state = reinterpret_cast<BatchDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<BatchDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->app.batchDialog = dialog;
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        const auto list = GetDlgItem(dialog, items);
        (void)ui::style_list(state->appearance.core, list);
        ListView_SetExtendedListViewStyle(list, LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
        const wchar_t* captions[]{L"보낸 항목", L"유형", L"용량"};
        const int widths[]{290, 70, 100};
        for (int col = 0; col < 3; ++col) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = const_cast<wchar_t*>(captions[col]);
            column.cx = state->appearance.core.px(widths[col]);
            ListView_InsertColumn(list, col, &column);
        }
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        for (int row = 0; row < static_cast<int>(state->request->offers.size()); ++row) {
            const auto& offer = state->request->offers[row];
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.pszText = const_cast<wchar_t*>(offer.name.c_str());
            if (ListView_InsertItem(list, &item) < 0) {
                SendMessageW(list, WM_SETREDRAW, TRUE, 0);
                state->request->reply(false);
                MessageBoxW(dialog, L"수신 항목 목록을 모두 표시할 수 없습니다.", title, MB_OK | MB_ICONERROR);
                EndDialog(dialog, IDCANCEL);
                return TRUE;
            }
            ListView_SetItemText(list, row, 1, const_cast<wchar_t*>(offer.directory ? L"폴더" : L"파일"));
            auto size = lan::format_progress_bytes(static_cast<double>(offer.size));
            ListView_SetItemText(list, row, 2, size.data());
            ListView_SetCheckState(list, row, TRUE);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        return TRUE;
    }
    if (!state) return FALSE;
    if (message == WM_NCDESTROY) {
        state->app.batchDialog = nullptr;
        return FALSE;
    }
    if (message != WM_COMMAND) return FALSE;
    const auto list = GetDlgItem(dialog, items);
    const auto count = ListView_GetItemCount(list);
    const auto command = LOWORD(wp);
    if (command == selectAll || command == clearAll) {
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        for (int row = 0; row < count; ++row) ListView_SetCheckState(list, row, command == selectAll);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        return TRUE;
    }
    if (command == IDOK) {
        std::vector<bool> selection;
        for (int row = 0; row < count; ++row) selection.push_back(ListView_GetCheckState(list, row) != FALSE);
        state->request->reply(std::move(selection));
        EndDialog(dialog, IDOK);
        return TRUE;
    }
    if (command == IDCANCEL) {
        state->request->reply(false);
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

constexpr int transferRows = 4100, transferFirst = 4101, transferSecond = 4102, transferThird = 4103;

INT_PTR CALLBACK transfer_dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<TransferDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<TransferDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        (state->history ? state->app.historyDialog : state->app.queueDialog) = dialog;
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        SetWindowTextW(dialog, state->history ? L"전송 기록" : L"전송 대기열");
        const HWND list = GetDlgItem(dialog, transferRows);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        (void)ui::style_list(state->appearance.core, list);
        struct Column { const wchar_t* title; int width; };
        const Column historyColumns[]{{L"시간", 123}, {L"방향", 46}, {L"PC", 92}, {L"항목", 121},
                                      {L"용량", 62}, {L"소요 시간", 72}, {L"결과", 140}};
        const Column queueColumns[]{{L"순서", 54}, {L"받는 PC", 160}, {L"항목", 379}};
        const std::span<const Column> columns = state->history ? std::span<const Column>(historyColumns) :
                                                                 std::span<const Column>(queueColumns);
        for (int index = 0; index < static_cast<int>(columns.size()); ++index) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = const_cast<wchar_t*>(columns[index].title);
            column.cx = state->appearance.core.px(columns[index].width);
            ListView_InsertColumn(list, index, &column);
        }
        SetDlgItemTextW(dialog, transferFirst, state->history ? L"폴더 열기" : L"위로");
        SetDlgItemTextW(dialog, transferSecond, state->history ? L"다시 보내기" : L"아래로");
        if (state->history) ShowWindow(GetDlgItem(dialog, transferThird), SW_HIDE);
        SendMessageW(dialog, transferListChanged, 0, 0);
        return TRUE;
    }
    if (!state) return FALSE;
    auto& app = state->app;
    const HWND list = GetDlgItem(dialog, transferRows);
    const int selected = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    const auto job_at = [&]() {
        LVITEMW item{};
        item.mask = LVIF_PARAM;
        item.iItem = selected;
        if (!ListView_GetItem(list, &item)) return app.queued.end();
        return std::ranges::find(app.queued, static_cast<std::uint64_t>(item.lParam), &SendJob::id);
    };
    const auto update = [&] {
        const auto row = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        if (state->history) {
            const bool valid = row >= 0 && static_cast<size_t>(row) < state->records.size();
            EnableWindow(GetDlgItem(dialog, transferFirst), valid && state->records[row].path.has_parent_path());
            EnableWindow(GetDlgItem(dialog, transferSecond), valid && !state->records[row].incoming &&
                                                                  !state->records[row].success);
        } else {
            EnableWindow(GetDlgItem(dialog, transferFirst), row > 0);
            EnableWindow(GetDlgItem(dialog, transferSecond), row >= 0 && static_cast<size_t>(row + 1) < app.queued.size());
            EnableWindow(GetDlgItem(dialog, transferThird), row >= 0);
        }
    };
    if (message == transferListChanged) {
        const auto selectedJob = job_at();
        const auto jobId = selectedJob == app.queued.end() ? 0 : selectedJob->id;
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);
        auto add = [&](int row, std::initializer_list<std::wstring> cells, std::uint64_t id = 0) {
            LVITEMW item{};
            item.mask = LVIF_TEXT | LVIF_PARAM;
            item.iItem = row;
            item.pszText = const_cast<wchar_t*>(cells.begin()->c_str());
            item.lParam = static_cast<LPARAM>(id);
            row = ListView_InsertItem(list, &item);
            int column = 0;
            for (const auto& text : cells) {
                if (column) ListView_SetItemText(list, row, column, const_cast<wchar_t*>(text.c_str()));
                ++column;
            }
            if (id && jobId == id) ListView_SetItemState(list, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        };
        if (state->history) {
            state->records = lan::read_records(app.data);
            for (int row = 0; row < static_cast<int>(state->records.size()); ++row) {
                const auto& entry = state->records[row];
                const auto peer = entry.deviceId.empty() ? app.peers.end() :
                    std::ranges::find(app.peers, entry.deviceId, &lan::Peer::deviceId);
                add(row, {lan::record_time(entry), entry.incoming ? L"받기" : L"보내기",
                          peer == app.peers.end() ? entry.peer : peer->name,
                          entry.path.filename().native(), lan::format_progress_bytes(static_cast<double>(entry.bytes)),
                          entry.seconds > 0 ? format_transfer_duration(entry.seconds) : L"—", entry.status});
            }
        } else {
            int row = 0;
            for (const auto& entry : app.queued) {
                auto name = entry.paths.front().filename().native();
                if (entry.paths.size() > 1) name += L" 외 " + std::to_wstring(entry.paths.size() - 1) + L"개";
                add(row, {std::to_wstring(row + 1), entry.peer.name, std::move(name)}, entry.id);
                ++row;
            }
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        update();
        return TRUE;
    }
    if (message == WM_NOTIFY && reinterpret_cast<const NMHDR*>(lp)->hwndFrom == list &&
        reinterpret_cast<const NMHDR*>(lp)->code == LVN_ITEMCHANGED) {
        update();
        return FALSE;
    }
    if (message == WM_NCDESTROY) {
        (state->history ? app.historyDialog : app.queueDialog) = nullptr;
        return FALSE;
    }
    if (message != WM_COMMAND) return FALSE;
    const auto command = LOWORD(wp);
    if (command == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (command < transferFirst || command > transferThird) return FALSE;
    if (state->history) {
        if (selected < 0 || static_cast<size_t>(selected) >= state->records.size()) return TRUE;
        const auto& entry = state->records[selected];
        if (command == transferFirst && entry.path.has_parent_path()) {
            ShellExecuteW(dialog, L"open", entry.path.parent_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (command == transferSecond && !entry.success && !entry.incoming) {
            const auto peer = std::ranges::find_if(app.peers, [&](const auto& known) {
                return entry.deviceId.empty() ? known.address == entry.address && known.name == entry.peer :
                                               known.deviceId == entry.deviceId;
            });
            if (peer != app.peers.end() && peer->online)
                app.start_send(*peer, {entry.path});
            else
                SetDlgItemTextW(dialog, 4104, L"상대 PC가 다시 연결되면 재시도할 수 있습니다.");
        }
    } else {
        const auto job = job_at();
        if (job == app.queued.end()) return TRUE;
        if (command == transferThird) app.queued.erase(job);
        else if (command == transferFirst && job != app.queued.begin()) std::iter_swap(job, std::prev(job));
        else if (command == transferSecond && std::next(job) != app.queued.end()) std::iter_swap(job, std::next(job));
        app.queue_changed();
    }
    return TRUE;
}

constexpr FORMATETC shellPaths{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};

HRESULT PeerDropTarget::QueryInterface(REFIID id, void** object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (id != IID_IUnknown && id != IID_IDropTarget) return E_NOINTERFACE;
    *object = static_cast<IDropTarget*>(this);
    AddRef();
    return S_OK;
}

HRESULT PeerDropTarget::DragEnter(IDataObject* data, DWORD keys, POINTL point, DWORD* effect) {
    auto format = shellPaths;
    shellFiles_ = data && data->QueryGetData(&format) == S_OK;
    return DragOver(keys, point, effect);
}

HRESULT PeerDropTarget::DragOver(DWORD, POINTL point, DWORD* effect) {
    if (!effect) return E_POINTER;
    const int row = app_ && shellFiles_ && (*effect & DROPEFFECT_COPY) ? app_->drop_peer(point) : -1;
    if (app_) app_->highlight_drop_peer(row);
    *effect = row >= 0 ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

HRESULT PeerDropTarget::DragLeave() {
    shellFiles_ = false;
    if (app_) app_->highlight_drop_peer(-1);
    return S_OK;
}

HRESULT PeerDropTarget::Drop(IDataObject* data, DWORD, POINTL point, DWORD* effect) {
    if (!effect) return E_POINTER;
    const int row = app_ && data && shellFiles_ && (*effect & DROPEFFECT_COPY) ? app_->drop_peer(point) : -1;
    *effect = DROPEFFECT_NONE;
    DragLeave();
    if (row < 0) return S_OK;
    try {
        auto peer = app_->peers[row];
        std::vector<lan::fs::path> paths;
        {
            auto format = shellPaths;
            struct FileMedium {
                STGMEDIUM value{};
                ~FileMedium() { if (value.tymed != TYMED_NULL) ReleaseStgMedium(&value); }
            } medium;
            if (FAILED(data->GetData(&format, &medium.value)) ||
                medium.value.tymed != TYMED_HGLOBAL || !medium.value.hGlobal) return S_OK;
            const auto files = reinterpret_cast<HDROP>(medium.value.hGlobal);
            const UINT count = DragQueryFileW(files, 0xffffffffu, nullptr, 0);
            paths.reserve(count);
            for (UINT index = 0; index < count; ++index) {
                const UINT length = DragQueryFileW(files, index, nullptr, 0);
                if (!length) return S_OK;
                std::wstring path(static_cast<size_t>(length) + 1, L'\0');
                if (DragQueryFileW(files, index, path.data(), length + 1) != length) return S_OK;
                path.resize(length);
                paths.emplace_back(std::move(path));
            }
        }
        // Shell data retrieval can run a nested message loop while discovery updates the tiles.
        const int current = app_ ? app_->drop_peer(point) : -1;
        if (current >= 0 && !paths.empty() && app_->peers[current].address == peer.address &&
            app_->peers[current].session == peer.session) {
            app_->start_send(std::move(peer), std::move(paths));
            *effect = DROPEFFECT_COPY;
        }
    } catch (const std::exception&) {
        return E_FAIL;
    }
    return S_OK;
}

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
        if (!IsRectEmpty(&app->footer)) {
            ui::paint_status_bar(dc, app->footer, app->context);
            const int edge = app->context.px(ui::space::md);
            const int divider = app->footerDivider;
            ui::fill(dc, {edge, divider, area.right - edge, divider + app->context.px(1)},
                     app->context.colors().line);
        }
        area.bottom = app->context.px(ui::metrics::toolbarRow * static_cast<int>(app->toolbar.rows()));
        ui::paint_toolbar(dc, area, app->context, {});
        app->toolbar.paint(dc);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wp);
        if (const auto brush = app->footer_label_colors(reinterpret_cast<HWND>(lp), dc)) return brush;
        SetTextColor(dc, app->context.colors().text);
        SetBkColor(dc, app->context.colors().surface);
        return reinterpret_cast<LRESULT>(app->context.surface_brush());
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        if (item.hwndItem == app->peerLabel) {
            wchar_t label[64]{};
            GetWindowTextW(app->peerLabel, label, static_cast<int>(std::size(label)));
            ui::paint_section_header(item.hDC, item.rcItem, app->context, label);
            return TRUE;
        }
        if (ui::draw_button(app->context, item)) return TRUE;
        break;
    }
    case WM_NOTIFY: {
        const auto& notice = *reinterpret_cast<const NMHDR*>(lp);
        if (notice.hwndFrom == app->peerList) {
            if (notice.code == NM_CUSTOMDRAW && app->icons)
                return app->draw_peer(*reinterpret_cast<NMLVCUSTOMDRAW*>(lp));
            if (notice.code == LVN_GETINFOTIPW && app->icons) {
                auto& tip = *reinterpret_cast<NMLVGETINFOTIPW*>(lp);
                if (tip.iItem >= 0 && static_cast<size_t>(tip.iItem) < app->peers.size() && tip.cchTextMax > 0) {
                    const auto& peer = app->peers[tip.iItem];
                    const auto name = peer.online ? peer.name : peer.name + L" · 꺼짐";
                    wcsncpy_s(tip.pszText, tip.cchTextMax, name.c_str(), _TRUNCATE);
                }
                return 0;
            }
            if (notice.code == LVN_ITEMCHANGED) app->update_commands();
            if (notice.code == NM_DBLCLK || notice.code == NM_RETURN) app->choose_send();
        }
        break;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case sendMenu: app->show_send_menu(); return 0;
        case refreshPeers: app->refresh_peers(); return 0;
        case transferHistory: app->show_transfer_dialog(true); return 0;
        case sendQueue: app->show_transfer_dialog(false); return 0;
        case openFolder: app->open_received_folder(); return 0;
        case pauseSend: app->command(app->outbound, lan::Action::pause); return 0;
        case resumeSend: app->command(app->outbound, lan::Action::resume); return 0;
        case cancelSend: app->command(app->outbound, lan::Action::stop); return 0;
        case pauseReceive: app->command(app->inbound, lan::Action::pause); return 0;
        case resumeReceive: app->command(app->inbound, lan::Action::resume); return 0;
        case stopReceive: app->command(app->inbound, lan::Action::stop); return 0;
        case settings: app->show_settings(); return 0;
        case trayOpen: app->restore(); return 0;
        case trayExit: app->request_exit(); return 0;
        case acceptFile:
        case declineFile:
            if (LOWORD(wp) == acceptFile) app->accept_pending();
            else if (app->pending) app->pending->reply(false);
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
        app->toasts.clear();
        app->revoke_drop_target();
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
    const HRESULT ole = OleInitialize(nullptr);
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
        if (SUCCEEDED(ole)) app.register_drop_target();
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
    if (SUCCEEDED(ole)) OleUninitialize();
    if (single) CloseHandle(single);
    return status;
}
