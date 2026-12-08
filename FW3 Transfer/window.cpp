#include "relay_client.hpp"
#include "relay_websocket.hpp"
#include "Relay/relay_server.hpp"
#include "transfer.hpp"
#include "android_usb.hpp"
#include "android_toolbar.hpp"
#include "transfer_records.hpp"
#include "wifi_direct.hpp"
#include "remote_channel.hpp"
#include "Fw3DocumentUi.hpp"
#include "Fw3Save.hpp"
#include "Fw3Toast.hpp"
#ifdef FW3_REMOTE_CONTROL
#include "remote_audio.hpp"
#include "remote_display.hpp"
#include "remote_driver.hpp"
#include "remote_games.hpp"
#include "remote_host_control.hpp"
#include "remote_input.hpp"
#include "remote_session.hpp"
#include "remote_viewer.hpp"
#include "wait_stop.hpp"
#endif

#include <ole2.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cwchar>
#include <deque>
#include <fstream>
#include <future>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <thread>

namespace {

namespace lan = fw3::transfer;
namespace ui = fw3::ui;
#ifdef FW3_REMOTE_CONTROL
namespace remote = lan::remote;
#endif
using namespace std::chrono_literals;
constexpr wchar_t title[] = L"FW3 Transfer";
constexpr wchar_t className[] = L"FW3TransferWindow";
constexpr UINT dispatch = WM_APP + 1, trayEvent = WM_APP + 2, reopen = WM_APP + 3;
constexpr UINT settingsLayoutChanged = WM_APP + 5;
constexpr UINT remoteSettingsChanged = WM_APP + 6;
constexpr UINT gameCatalogReady = WM_APP + 7;
enum Command { sendMenu = 100, openFolder, cancelSend, settings, acceptFile, declineFile,
               trayOpen, trayExit, sendFile = 110, sendFolder,
               pauseSend, resumeSend, stopReceive, pauseReceive, resumeReceive, transferHistory, sendQueue,
               peerFavorite, peerAutomatic, refreshPeers, remoteConnectAndroid, remoteStop, remoteSettings,
               remoteConnectExtended, remoteConnectCurrent, androidUsb, androidUsbVirtual, androidWifiVirtual,
               androidWifiPair, peerDelete, relaySettings, connectionTools, peerGame, wifiDirectToggle, manageGames };
constexpr UINT_PTR androidUsbTimer = 715;
constexpr UINT_PTR androidToolsTimer = 716;
constexpr UINT_PTR idleDisplayTimer = 717;
constexpr UINT_PTR wifiDirectCliTimer = 718;
constexpr UINT_PTR wifiDirectRetryTimer = 719;
constexpr int remoteDisplayButton = 3008, androidToolsButton = 3009, relayPeerButton = 3011;
constexpr int relaySettingsButton = 3012, relayEnabledToggle = 3013, connectionToolsButton = 3014;
constexpr int wirelessAdbButton = 4610;
constexpr int gamePickerButton = 4615, gameManagerButton = 4616;
constexpr int wifiDirectButton = 4617, wifiDirectStatus = 4618;
enum class WifiDirectState { idle, starting, active, stopping };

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

struct PreferencesLayout {
    static constexpr size_t controlCount = 9;
    struct Control {
        int id, left, right;
        bool bottom{}, combo{};
        HWND window{};
        RECT bounds{};
    };
    std::array<Control, controlCount> controls{
        Control{3001, 0, 2}, Control{3003, 0, 2, false, true}, Control{3005, 0, 2, false, true},
        Control{3007, 0, 2}, Control{relaySettingsButton, 0, 1}, Control{connectionToolsButton, 1, 2},
        Control{3004, 0, 2, true},
        Control{IDOK, 2, 2, true}, Control{IDCANCEL, 2, 2, true}
    };
    SIZE original{};
    UINT dpi{};

    void capture(HWND dialog) {
        dpi = GetDpiForWindow(dialog);
        if (!dpi) dpi = ui::baseDpi;
        RECT client{};
        GetClientRect(dialog, &client);
        original = {client.right, client.bottom};
        for (auto& item : controls) {
            item.window = GetDlgItem(dialog, item.id);
            if (!item.window) continue;
            if (!item.combo || !SendMessageW(item.window, CB_GETDROPPEDCONTROLRECT, 0,
                                             reinterpret_cast<LPARAM>(&item.bounds)))
                GetWindowRect(item.window, &item.bounds);
            MapWindowPoints(nullptr, dialog, reinterpret_cast<POINT*>(&item.bounds), 2);
        }
    }

    void resize(HWND dialog) const {
        if (!dpi) return;
        const auto current = GetDpiForWindow(dialog);
        const auto px = [&](LONG value) { return MulDiv(value, current ? current : dpi, dpi); };
        RECT client{};
        GetClientRect(dialog, &client);
        const auto extraWidth = std::max(0L, client.right - px(original.cx));
        const auto extraHeight = std::max(0L, client.bottom - px(original.cy));
        std::array<ui::WindowPlacement, controlCount> placements{};
        size_t count = 0;
        for (const auto& item : controls) {
            if (!item.window) continue;
            const auto dy = item.bottom ? extraHeight : 0;
            const auto& base = item.bounds;
            placements[count++] = {item.window, {px(base.left) + extraWidth * item.left / 2, px(base.top) + dy,
                                                  px(base.right) + extraWidth * item.right / 2, px(base.bottom) + dy}};
        }
        ui::place_windows(std::span(placements).first(count));
    }

    SIZE minimum(HWND dialog) const {
        const auto current = GetDpiForWindow(dialog);
        return ui::window_size(dialog, current ? current : dpi, MulDiv(original.cx, ui::baseDpi, dpi),
                               MulDiv(original.cy, ui::baseDpi, dpi));
    }
};

struct PreferencesDialog {
    ui::DialogAppearance appearance;
    lan::fs::path folder;
    std::wstring name;
    bool icons;
    bool rateEnabled;
    unsigned rateLimit;
    bool relayEnabled;
    std::function<void(HWND)> openRelaySettings;
    std::function<void(HWND)> openConnectionTools;
    HWND* activeDialog{};
    lan::fs::path placementFolder;
    PreferencesLayout layout;
};

struct RemoteSettingsDialog {
    App& app;
    ui::DialogAppearance appearance;
    lan::Peer device;
};

struct ConnectionToolsDialog {
    App& app;
    ui::DialogAppearance appearance;
};

#ifdef FW3_REMOTE_CONTROL
struct GamePicker {
    struct Result {
        std::vector<remote::AvailableGame> games;
        std::wstring error;
    };
    ui::DialogAppearance appearance;
    std::filesystem::path data;
    std::wstring address;
    std::string key;
    std::vector<remote::AvailableGame> games;
    std::optional<remote::AvailableGame> selected;
    std::future<Result> result;
    std::jthread worker;
    bool fixedTarget{};
};

INT_PTR CALLBACK game_picker_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp);
struct GameManager {
    ui::DialogAppearance appearance;
    std::filesystem::path data;
    std::vector<remote::GameEntry> games;
    std::optional<remote::GameEntry> pending;
};
INT_PTR CALLBACK game_manager_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp);
#endif

INT_PTR CALLBACK remote_settings_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp);
INT_PTR CALLBACK connection_tools_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp);

struct RelayServerDialog {
    ui::DialogAppearance appearance;
    const lan::fs::path& directory;
    std::optional<lan::tunnel::Settings> saved;
    bool unreadable{};
    std::function<std::wstring(HWND)> configurePublicEndpoint;
    const std::atomic_bool& hosting;
    std::function<void(HWND, std::wstring_view)> importCloudflare;
    std::function<std::wstring()> hostStatus;
    std::function<std::wstring(HWND)> exportSettings;
    HWND& activeDialog;
    std::string importedPeer;
    std::wstring importedName;
};

struct RelayContact {
    std::wstring name;
    bool android{};
};

std::wstring relay_address(std::string_view id) {
    return L"relay/" + lan::wide(id);
}

struct RelayPeerDialog {
    ui::DialogAppearance appearance;
    const lan::fs::path& directory;
    std::wstring localName;
    std::wstring name;
    std::string id;
    bool android{};
    std::function<bool(HWND, std::string_view)> exportSetup;
    bool exportOnly{};
};

bool relay_peer_key(std::string_view id) {
    return fw3::relay::valid_id(id) && id != fw3::relay::anyPeer;
}

std::string relay_key_text(std::wstring_view text) {
    auto value = lan::utf8(text);
    for (auto& ch : value)
        if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
    return value;
}

constexpr auto deviceCardHeader = L"FW3-DEVICE/1";

std::optional<std::wstring> open_relay_file(HWND window, const wchar_t* label, const wchar_t* pattern) {
    constexpr GUID folder{0x70bbffd1,0x86f0,0x4e10,{0xa8,0x62,0x4f,0x26,0x03,0xe0,0x30,0x11}};
    lan::fs::path file;
    const auto result = ui::choose_open_file(window, folder, file, label, label, pattern);
    if (result == S_FALSE || result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return std::nullopt;
    if (FAILED(result)) throw lan::Error{L"설정 파일을 열 수 없습니다."};
    std::ifstream input(file, std::ios::binary);
    std::array<char, 4608> buffer{};
    input.read(buffer.data(), buffer.size());
    if (!input.eof() || input.bad()) throw lan::Error{L"설정 파일을 읽을 수 없거나 내용이 너무 큽니다."};
    const std::string_view bytes(buffer.data(), static_cast<size_t>(input.gcount()));
    auto text = lan::wide(bytes);
    if (lan::utf8(text) != bytes || text.find(L'\0') != text.npos) throw lan::Error{L"올바른 FW3 설정 파일을 선택하세요."};
    std::erase(text, L'\r');
    return text;
}

bool save_relay_file(HWND window, const wchar_t* label, const wchar_t* pattern, const wchar_t* extension,
                     const wchar_t* initialName, const std::function<std::string()>& contents) {
    const ui::SaveFormat format{1, label, pattern, extension};
    const ui::SaveDialogConfig config{std::span{&format, 1}, nullptr, label};
    ui::SaveSelection selected;
    const auto result = ui::choose_save_file(window, config, {}, initialName, selected);
    if (result == S_FALSE || result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return false;
    if (FAILED(result)) throw lan::Error{L"설정 파일을 저장할 위치를 선택할 수 없습니다."};
    auto data = contents();
    if (FAILED(ui::write_save_file(selected, [](IStream* stream, void* source) -> HRESULT {
        const auto& bytes = *static_cast<const std::string*>(source);
        return stream->Write(bytes.data(), static_cast<ULONG>(bytes.size()), nullptr);
    }, &data))) throw lan::Error{L"설정 파일을 저장할 수 없습니다."};
    return true;
}

bool save_device_card(HWND owner, const lan::fs::path& directory, const std::wstring& name) {
    return save_relay_file(owner, L"내 기기 파일 저장", L"*.fw3device", L"fw3device", L"FW3-device", [&] {
        const auto card = std::wstring(deviceCardHeader) + L"\nwindows\n" +
                          lan::wide(lan::remote::device_id(directory)) + L"\n" + name;
        return lan::utf8(card);
    });
}

std::string relay_hex(const fw3::relay::Key& key) {
    std::string encoded;
    constexpr std::string_view digits = "0123456789abcdef";
    for (unsigned char byte : key) {
        encoded.push_back(digits[byte >> 4]);
        encoded.push_back(digits[byte & 15]);
    }
    return encoded;
}

void style_relay_dialog(HWND dialog) {
    (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
    (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
}

struct RelayEndpointDialog {
    ui::DialogAppearance appearance;
    std::wstring address;
    unsigned port;
};

INT_PTR CALLBACK relay_endpoint_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int host = 4800, port = 4801, status = 4802;
    auto* state = reinterpret_cast<RelayEndpointDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<RelayEndpointDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        style_relay_dialog(dialog);
        ui::style_dialog_label(GetDlgItem(dialog, 4803), state->appearance.core, ui::ToolIcon::network);
        for (const auto& [id, limit] : {std::pair{host, 253}, {port, 5}}) {
            const auto field = GetDlgItem(dialog, id);
            SendMessageW(field, EM_SETLIMITTEXT, limit, 0);
            ui::style_dialog_field(field, state->appearance.core);
        }
        SetDlgItemTextW(dialog, host, state->address.c_str());
        SetDlgItemInt(dialog, port, state->port, FALSE);
        return TRUE;
    }
    if (!state || message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wp) != IDOK) return FALSE;
    BOOL translated{};
    const auto endpointPort = GetDlgItemInt(dialog, port, &translated, FALSE);
    wchar_t address[254]{};
    GetDlgItemTextW(dialog, host, address, static_cast<int>(std::size(address)));
    if (!translated || !lan::tunnel::valid_endpoint(address, endpointPort)) {
        SetDlgItemTextW(dialog, status, L"공개 주소와 포트(1~65535)를 확인하세요.");
        return TRUE;
    }
    state->address = address;
    state->port = endpointPort;
    EndDialog(dialog, IDOK);
    return TRUE;
}

struct RemoteIdentityDialog {
    ui::DialogAppearance appearance;
    std::wstring id;
};

INT_PTR CALLBACK remote_identity_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int field = 4700, status = 4701;
    auto* state = reinterpret_cast<RemoteIdentityDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<RemoteIdentityDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        style_relay_dialog(dialog);
        const auto edit = GetDlgItem(dialog, field);
        ui::style_dialog_field(edit, state->appearance.core);
        SetWindowTextW(edit, state->id.c_str());
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (!state || message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wp) != IDOK) return FALSE;
    SetDlgItemTextW(dialog, status, ui::copy_text(dialog, state->id) ? L"접속 키를 복사했습니다."
                                                                  : L"클립보드를 열 수 없습니다.");
    return TRUE;
}

INT_PTR CALLBACK relay_server_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int host = 4400, port = 4401, secret = 4402, status = 4403, clear = 4405,
                  importSettings = 4406, publicEndpoint = 4407, importCloudflare = 4408, exportSettings = 4409,
                  keyHelp = 4410;
    auto* state = reinterpret_cast<RelayServerDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<RelayServerDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->activeDialog = dialog;
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        style_relay_dialog(dialog);
        for (const auto [id, limit] : {std::pair{host, 253}, {port, 5}, {secret, 64}}) {
            const auto field = GetDlgItem(dialog, id);
            SendMessageW(field, EM_SETLIMITTEXT, limit, 0);
            ui::style_dialog_field(field, state->appearance.core);
        }
        ui::style_dialog_label(GetDlgItem(dialog, 4412), state->appearance.core, ui::ToolIcon::network);
        ui::style_dialog_label(GetDlgItem(dialog, 4413), state->appearance.core, ui::ToolIcon::lock);
        for (const auto& [id, icon] : {std::pair{clear, ui::ToolIcon::remove}, {importSettings, ui::ToolIcon::folder},
                                      {exportSettings, ui::ToolIcon::exportFile}, {publicEndpoint, ui::ToolIcon::externalLink},
                                      {importCloudflare, ui::ToolIcon::network}})
            (void)ui::style_button(GetDlgItem(dialog, id), ui::Button::secondary, icon, ui::ButtonIconPlacement::leading);
        SetDlgItemInt(dialog, port, state->saved ? state->saved->port : 47641, FALSE);
        if (state->saved) {
            SetDlgItemTextW(dialog, host, state->saved->host.c_str());
            SendDlgItemMessageW(dialog, secret, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"저장된 키 사용"));
            SetDlgItemTextW(dialog, status, L"중계 서버 설정됨");
        }
        if (state->unreadable)
            SetDlgItemTextW(dialog, status, L"저장된 설정을 읽을 수 없습니다. 중계 연결 파일을 다시 여세요.");
    }
    if (!state) return FALSE;
    if (message == WM_DESTROY) {
        state->activeDialog = nullptr;
        return FALSE;
    }
    if (message == WM_INITDIALOG || message == remoteSettingsChanged) {
        const bool hosting = state->hosting.load();
        for (int id : {host, port, secret, importSettings, importCloudflare, publicEndpoint, IDOK})
            EnableWindow(GetDlgItem(dialog, id), !hosting);
        EnableWindow(GetDlgItem(dialog, clear), !hosting && (state->saved.has_value() || state->unreadable));
        SetDlgItemTextW(dialog, keyHelp, hosting ? L"중계 주소와 키는 앱이 관리합니다. 켜고 끄는 위치는 메인 설정의 ‘중계 서버’입니다."
            : L"연결 파일을 열면 주소와 인증 키를 채웁니다. 이 PC의 중계는 메인 설정에서 켭니다.");
        if (hosting) SetDlgItemTextW(dialog, status, state->hostStatus().c_str());
        else if (message == remoteSettingsChanged) SetDlgItemTextW(dialog, status, L"이 PC의 중계가 중지됐습니다.");
        if (message == WM_INITDIALOG && hosting) {
            SetFocus(GetDlgItem(dialog, exportSettings));
            return FALSE;
        }
        return TRUE;
    }
    if (message == WM_DRAWITEM) return ui::draw_button(state->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message != WM_COMMAND) return FALSE;
    const auto command = LOWORD(wp);
    if (command == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (state->hosting && (command == importSettings || command == importCloudflare ||
                           command == publicEndpoint || command == clear || command == IDOK))
        return TRUE;
    try {
        if (command == exportSettings && state->exportSettings) {
            const auto result = state->exportSettings(dialog);
            if (!result.empty()) SetDlgItemTextW(dialog, status, result.c_str());
            return TRUE;
        }
        if (command == importCloudflare && state->importCloudflare) {
            if (auto text = open_relay_file(dialog, L"Cloudflare 연결 파일 열기", L"*.fw3tunnel")) {
                state->importCloudflare(dialog, *text);
                SetDlgItemTextW(dialog, status, L"Cloudflare 설정을 저장했습니다. 메인 설정에서 중계를 켜세요.");
            }
            return TRUE;
        }
        if (command == publicEndpoint && state->configurePublicEndpoint) {
            const auto result = state->configurePublicEndpoint(dialog);
            if (!result.empty()) SetDlgItemTextW(dialog, status, result.c_str());
            return TRUE;
        }
        if (command == importSettings) {
            auto text = open_relay_file(dialog, L"중계 연결 파일 열기", L"*.fw3relay");
            if (!text) return TRUE;
            std::wistringstream fields(std::move(*text));
            std::wstring header, target, address, portText, keyText, peer, name, trailing;
            fw3::relay::Key decoded{};
            const auto own = lan::remote::device_id(state->directory);
            if (!std::getline(fields, header) || header != L"FW3-RELAY/1" ||
                !std::getline(fields, target) || relay_key_text(target) != own ||
                !std::getline(fields, address) || address.empty() || address.size() > 253 ||
                !std::getline(fields, portText) || portText.empty() || portText.size() > 5 ||
                portText.find_first_not_of(L"0123456789") != portText.npos ||
                !std::getline(fields, keyText) || !fw3::relay::decode_key(relay_key_text(keyText), decoded) ||
                !std::getline(fields, peer) || !relay_peer_key(relay_key_text(peer)) || relay_key_text(peer) == own ||
                !std::getline(fields, name) || !lan::valid_pc_name(name) || std::getline(fields, trailing))
                throw lan::Error{L"이 PC용 중계 연결 파일을 선택하세요."};
            state->importedPeer = relay_key_text(peer);
            state->importedName = name;
            SetDlgItemTextW(dialog, host, address.c_str());
            SetDlgItemTextW(dialog, port, portText.c_str());
            SetDlgItemTextW(dialog, secret, keyText.c_str());
            SetDlgItemTextW(dialog, status, L"주소, 포트, 중계 인증 키를 채웠습니다. 저장을 누르세요.");
            return TRUE;
        }
        if (command == clear) {
            lan::tunnel::clear_settings(state->directory);
            state->importedPeer.clear();
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (command == IDOK) {
            BOOL translated{};
            const auto value = GetDlgItemInt(dialog, port, &translated, FALSE);
            if (!translated || !value || value > 65535) {
                SetDlgItemTextW(dialog, status, L"포트는 1~65535 사이의 숫자로 입력하세요.");
                SetFocus(GetDlgItem(dialog, port));
                return TRUE;
            }
            wchar_t name[254]{}, key[65]{};
            GetDlgItemTextW(dialog, host, name, static_cast<int>(std::size(name)));
            const auto keyLength = GetDlgItemTextW(dialog, secret, key, static_cast<int>(std::size(key)));
            auto encoded = relay_key_text({key, static_cast<size_t>(keyLength)});
            SecureZeroMemory(key, sizeof(key));
            lan::tunnel::Settings settings{name, value};
            const bool reuse = encoded.empty() && state->saved && state->saved->host == settings.host &&
                               state->saved->port == settings.port;
            const bool valid = reuse || fw3::relay::decode_key(encoded, settings.key);
            SecureZeroMemory(encoded.data(), encoded.size());
            if (!valid) {
                SetDlgItemTextW(dialog, status, L"중계 연결 파일을 열거나 서버에서 발급한 16진수 키 64자를 입력하세요.");
                SetFocus(GetDlgItem(dialog, secret));
                return TRUE;
            }
            if (reuse) settings.key = state->saved->key;
            lan::tunnel::save_settings(state->directory, settings);
            EndDialog(dialog, IDOK);
            return TRUE;
        }
    } catch (const lan::Error& error) {
        SetDlgItemTextW(dialog, status, error.message.c_str());
        return TRUE;
    } catch (const std::exception& error) {
        SetDlgItemTextW(dialog, status, lan::wide(error.what()).c_str());
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK relay_peer_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int name = 4500, key = 4501, kind = 4502, status = 4503, exportCard = 4504, openCard = 4505,
                  exportSetup = 4506;
    auto* state = reinterpret_cast<RelayPeerDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<RelayPeerDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        style_relay_dialog(dialog);
        (void)ui::style_button(GetDlgItem(dialog, exportCard), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(dialog, openCard), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(dialog, exportSetup), ui::Button::secondary);
        EnableWindow(GetDlgItem(dialog, exportSetup), static_cast<bool>(state->exportSetup));
        if (state->exportOnly) {
            ShowWindow(GetDlgItem(dialog, exportSetup), SW_HIDE);
            SetWindowTextW(dialog, L"FW3 Transfer 중계 연결 파일 내보내기");
            SetDlgItemTextW(dialog, IDOK, L"내보내기…");
            SetDlgItemTextW(dialog, status, L"상대 기기 파일을 열어 기기를 지정하세요.");
        }
        for (const auto [id, limit] : {std::pair{name, static_cast<int>(lan::maximumPcName)}, {key, 64}}) {
            const auto field = GetDlgItem(dialog, id);
            SendMessageW(field, EM_SETLIMITTEXT, limit, 0);
            ui::style_dialog_field(field, state->appearance.core);
        }
        SetDlgItemTextW(dialog, name, state->name.c_str());
        SetDlgItemTextW(dialog, key, lan::wide(state->id).c_str());
        SendDlgItemMessageW(dialog, kind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Windows PC"));
        SendDlgItemMessageW(dialog, kind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Android"));
        SendDlgItemMessageW(dialog, kind, CB_SETCURSEL, state->android, 0);
        return TRUE;
    }
    if (!state) return FALSE;
    if (message == WM_DRAWITEM) return ui::draw_button(state->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wp) == exportCard) {
        try {
            if (save_device_card(dialog, state->directory, state->localName))
                SetDlgItemTextW(dialog, status, L"내 기기 파일을 저장했습니다.");
        } catch (const lan::Error& error) { SetDlgItemTextW(dialog, status, error.message.c_str()); }
        return TRUE;
    }
    if (LOWORD(wp) == openCard) {
        try {
        auto text = open_relay_file(dialog, L"상대 기기 파일 열기", L"*.fw3device");
        if (!text) return TRUE;
        std::wistringstream fields(std::move(*text));
        std::wstring header, platform, id, caption, trailing;
        if (!std::getline(fields, header) || header != deviceCardHeader ||
            !std::getline(fields, platform) || (platform != L"windows" && platform != L"android") ||
            !std::getline(fields, id) || !relay_peer_key(relay_key_text(id)) ||
            !std::getline(fields, caption) || !lan::valid_pc_name(caption) ||
            std::getline(fields, trailing)) {
            SetDlgItemTextW(dialog, status, L"상대 앱에서 저장한 기기 파일을 선택하세요.");
            return TRUE;
        }
        SetDlgItemTextW(dialog, name, caption.c_str());
        SetDlgItemTextW(dialog, key, id.c_str());
        SendDlgItemMessageW(dialog, kind, CB_SETCURSEL, platform == L"android", 0);
        SetDlgItemTextW(dialog, status, state->exportOnly ? L"상대 기기를 확인한 뒤 내보내기를 누르세요."
                                                         : L"확인한 상대 기기라면 등록을 누르세요.");
        } catch (const lan::Error& error) { SetDlgItemTextW(dialog, status, error.message.c_str()); }
        return TRUE;
    }
    const auto command = LOWORD(wp);
    if (command != IDOK && command != exportSetup) return FALSE;
    wchar_t label[lan::maximumPcName + 1]{}, idText[65]{};
    GetDlgItemTextW(dialog, name, label, static_cast<int>(std::size(label)));
    GetDlgItemTextW(dialog, key, idText, static_cast<int>(std::size(idText)));
    if (!lan::valid_pc_name(label)) {
        SetDlgItemTextW(dialog, status, L"기기의 표시 이름을 확인하세요.");
        SetFocus(GetDlgItem(dialog, name));
        return TRUE;
    }
    auto id = relay_key_text(idText);
    if (!relay_peer_key(id)) {
        SetDlgItemTextW(dialog, status, L"상대 기기에서 확인한 기기 키 64자를 입력하세요.");
        SetFocus(GetDlgItem(dialog, key));
        return TRUE;
    }
    if (command == exportSetup || state->exportOnly) {
        try { if (!state->exportSetup || !state->exportSetup(dialog, id)) return TRUE; }
        catch (const lan::Error& error) { SetDlgItemTextW(dialog, status, error.message.c_str()); return TRUE; }
    }
    state->id = std::move(id);
    state->name = label;
    state->android = SendDlgItemMessageW(dialog, kind, CB_GETCURSEL, 0, 0) == 1;
    EndDialog(dialog, IDOK);
    return TRUE;
}

struct AndroidPairDialog {
    ui::DialogAppearance appearance;
    std::stop_source stop;
    std::future<lan::AndroidPairingResult> pending;
    bool paired{};
    std::wstring serial;
    bool openViewer = true;
};

INT_PTR CALLBACK android_pair_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int address = 4300, code = 4301, connection = 4302, status = 4303;
    auto* state = reinterpret_cast<AndroidPairDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<AndroidPairDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        for (const auto id : {address, code, connection}) {
            const auto edit = GetDlgItem(dialog, id);
            SendMessageW(edit, EM_SETLIMITTEXT, id == code ? 6 : 72, 0);
            ui::style_dialog_field(edit, state->appearance.core);
        }
        for (const auto id : {address, connection})
            SendDlgItemMessageW(dialog, id, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"IP:포트"));
        (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
        if (!state->openViewer) SetDlgItemTextW(dialog, IDOK, L"페어링");
        return TRUE;
    }
    if (!state) return FALSE;
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        state->stop.request_stop();
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(wp) == IDOK && !state->pending.valid()) {
        wchar_t pairAddress[73]{}, pin[7]{}, connectAddress[73]{};
        GetDlgItemTextW(dialog, address, pairAddress, static_cast<int>(std::size(pairAddress)));
        GetDlgItemTextW(dialog, code, pin, static_cast<int>(std::size(pin)));
        GetDlgItemTextW(dialog, connection, connectAddress, static_cast<int>(std::size(connectAddress)));
        if (!state->paired && (!*pairAddress || std::wcslen(pin) != 6)) {
            SetDlgItemTextW(dialog, status, L"페어링 주소와 코드 6자리를 입력하세요.");
            SecureZeroMemory(pin, sizeof(pin));
            return TRUE;
        }
        if (!SetTimer(dialog, 1, 100, nullptr)) {
            SetDlgItemTextW(dialog, status, L"페어링을 시작하지 못했습니다. 다시 시도하세요.");
            SecureZeroMemory(pin, sizeof(pin));
            return TRUE;
        }
        try {
            state->pending = std::async(std::launch::async,
                [pair = std::wstring(pairAddress), secret = std::wstring(pin), target = std::wstring(connectAddress),
                 alreadyPaired = state->paired, stop = state->stop.get_token()]() mutable {
                    auto result = lan::pair_android_wifi(pair, alreadyPaired ? std::wstring_view{} : secret, target, stop);
                    SecureZeroMemory(secret.data(), secret.size() * sizeof(wchar_t));
                    return result;
                });
        } catch (const std::exception&) {
            KillTimer(dialog, 1);
            SetDlgItemTextW(dialog, status, L"페어링을 시작하지 못했습니다. 다시 시도하세요.");
            SecureZeroMemory(pin, sizeof(pin));
            return TRUE;
        }
        SecureZeroMemory(pin, sizeof(pin));
        SetDlgItemTextW(dialog, code, L"");
        SetDlgItemTextW(dialog, status, L"폰과 연결하는 중…");
        for (const auto id : {address, code, connection, IDOK}) EnableWindow(GetDlgItem(dialog, id), FALSE);
        return TRUE;
    }
    if (message == WM_TIMER && wp == 1 && state->pending.valid() && state->pending.wait_for(0ms) == std::future_status::ready) {
        KillTimer(dialog, 1);
        lan::AndroidPairingResult result;
        try { result = state->pending.get(); }
        catch (const std::exception&) { result.error = L"ADB 연결을 완료하지 못했습니다. 다시 시도하세요."; }
        if (!result.serial.empty()) {
            state->serial = std::move(result.serial);
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        state->paired |= result.paired;
        SetDlgItemTextW(dialog, status, result.error.c_str());
        for (const auto id : {address, code}) EnableWindow(GetDlgItem(dialog, id), !state->paired);
        for (const auto id : {connection, IDOK}) EnableWindow(GetDlgItem(dialog, id), TRUE);
        if (state->paired) SetDlgItemTextW(dialog, IDOK, L"연결");
        SetFocus(GetDlgItem(dialog, state->paired ? connection : code));
        return TRUE;
    }
    return FALSE;
}

void update_remote_display_button(HWND dialog, bool ready, bool installing) {
    if (const auto button = GetDlgItem(dialog, remoteDisplayButton)) {
        SetWindowTextW(button, ready ? L"가상 모니터 설치됨"
                                    : installing ? L"가상 모니터 설치 중…"
                                                 : L"가상 모니터 설치");
        EnableWindow(button, !ready && !installing);
    }
}

INT_PTR CALLBACK settings_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int nameField = 3001, themeField = 3003, errorLabel = 3004, peerViewField = 3005;
    constexpr int limitToggle = 3006, limitField = 3007;
    auto* input = reinterpret_cast<PreferencesDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        input = reinterpret_cast<PreferencesDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(input));
        *input->activeDialog = dialog;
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
        const HWND relay = GetDlgItem(dialog, relayEnabledToggle);
        SendMessageW(relay, BM_SETCHECK, input->relayEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        (void)ui::style_tool_button(relay, input->appearance.core, ui::ToolIcon::none, ui::ToolLabel::toggle);
        SetDlgItemInt(dialog, limitField, input->rateLimit, FALSE);
        const HWND rate = GetDlgItem(dialog, limitField);
        SendMessageW(rate, EM_SETLIMITTEXT, 7, 0);
        EnableWindow(rate, input->rateEnabled);
        ui::style_dialog_field(rate, input->appearance.core, L"KiB/s");
        (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
        ui::style_dialog_label(GetDlgItem(dialog, 3015), input->appearance.core, ui::ToolIcon::person);
        ui::style_dialog_label(GetDlgItem(dialog, 3016), input->appearance.core, ui::ToolIcon::theme);
        ui::style_dialog_label(GetDlgItem(dialog, 3017), input->appearance.core, ui::ToolIcon::tiles);
        (void)ui::style_button(GetDlgItem(dialog, relaySettingsButton), ui::Button::secondary,
                               ui::ToolIcon::network, ui::ButtonIconPlacement::leading);
        (void)ui::style_button(GetDlgItem(dialog, connectionToolsButton), ui::Button::secondary,
                               ui::ToolIcon::settings, ui::ButtonIconPlacement::leading);
        ui::style_dialog_field(edit, input->appearance.core);
        input->layout.capture(dialog);
        (void)ui::restore_window_placement(dialog, input->placementFolder.c_str(), SW_SHOWNORMAL);
        input->layout.resize(dialog);
        return TRUE;
    }
    if (!input) return FALSE;
    if (message == WM_GETMINMAXINFO && input->layout.dpi) {
        const auto minimum = input->layout.minimum(dialog);
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {minimum.cx, minimum.cy};
        return TRUE;
    }
    if (message == WM_SIZE || message == settingsLayoutChanged) {
        input->layout.resize(dialog);
        return FALSE;
    }
    if (message == WM_DPICHANGED) {
        PostMessageW(dialog, settingsLayoutChanged, 0, 0);
        return FALSE;
    }
    if (message == WM_DESTROY) {
        ui::save_window_placement(dialog, input->placementFolder.c_str());
        *input->activeDialog = nullptr;
        return FALSE;
    }
    if (message == WM_DRAWITEM)
        return ui::draw_button(input->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wp) == relaySettingsButton) {
        input->openRelaySettings(dialog);
        return TRUE;
    }
    if (LOWORD(wp) == connectionToolsButton) {
        input->openConnectionTools(dialog);
        return TRUE;
    }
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
    input->relayEnabled = IsDlgButtonChecked(dialog, relayEnabledToggle) == BST_CHECKED;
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
        std::ifstream registered(data / L"relay-peers.txt", std::ios::binary);
        std::string line;
        while (std::getline(registered, line)) {
            std::istringstream fields(line);
            bool android{};
            std::string encoded, extra;
            if (!(fields >> id >> android >> std::quoted(encoded)) || !relay_peer_key(id) ||
                (fields >> extra)) continue;
            try {
                const auto name = lan::wide(encoded);
                if (!lan::valid_pc_name(name)) continue;
                if (relayPeers.emplace(id, RelayContact{name, android}).second)
                    peers.push_back({name, relay_address(id), {}, false, id, android});
            } catch (const lan::Error&) {}
        }
#ifdef FW3_REMOTE_CONTROL
        std::ifstream remoteOptions(data / L"remote-peers.txt");
        while (remoteOptions >> choice >> id) {
            if (!remote::valid_device_id(id)) continue;
            if (choice == "allow") remoteAllowed.insert(id);
            else if (choice == "trust") remoteTrusted.insert(id);
        }
        for (const auto& allowedId : remoteAllowed) {
            if (!relayPeers.contains(allowedId))
                peers.push_back({L"오프라인 기기 · " + lan::wide(allowedId.substr(0, 12)),
                                 relay_address(allowedId), {}, false, allowedId});
        }
#endif
        sort_peers();
    }
    ~App() {
        wifiDirectClient.request_stop();
        if (wifiDirectClient.joinable()) wifiDirectClient.join();
        wifiDirectHost.request_stop();
        if (wifiDirectHost.joinable()) wifiDirectHost.join();
        if (wifiDirectCliProcess) CloseHandle(wifiDirectCliProcess);
        relayInviter.request_stop();
        relayInviteListener.request_stop();
        if (relayInviter.joinable()) relayInviter.join();
        if (relayInviteListener.joinable()) relayInviteListener.join();
        localRelay.request_stop();
        if (localRelay.joinable()) localRelay.join();
#ifdef FW3_REMOTE_CONTROL
        remotePermissionWorker.request_stop();
        if (remotePermissionWorker.joinable()) remotePermissionWorker.join();
#endif
        if (pcImage) DestroyIcon(pcImage);
        if (phoneImage) DestroyIcon(phoneImage);
        for (const auto process : androidUsbProcesses) if (process) CloseHandle(process);
        if (androidToolsProcess) CloseHandle(androidToolsProcess);
    }

    lan::fs::path data, destination, toolbarFile;
    ui::Context context;
    ui::ToolbarLayout toolbar;
    ui::CompletionToasts toasts;
    ui::Theme theme;
    std::wstring pcName;
    lan::AdvertisedName advertised;
    int deferredWindowShow{};
    bool icons{};
    bool rateEnabled{};
    unsigned rateLimit = 10240;
    ui::DetailImages peerImages;
    HICON pcImage{}, phoneImage{};
    std::array<HANDLE, 3> androidUsbProcesses{};
    HANDLE androidToolsProcess{};
    HWND settingsDialog{}, remoteSettingsDialog{}, relayServerDialog{};
    HWND connectionToolsDialog{};
    HWND wifiDirectSwitch{}, gameManagerTool{};
    UINT androidConnectionAfterInstall{};
    std::array<std::unique_ptr<lan::AndroidToolbar>, 3> androidToolbars;
    int pcIcon = -1;
    int phoneIcon = -1;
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
    std::map<std::string, RelayContact> relayPeers;
    std::map<std::string, bool, std::less<>> relayStates;
    std::mutex relayPresenceMutex;
    std::condition_variable_any relayPresenceChanged;
    std::stop_source relayPresenceStop;
    std::vector<std::string> presenceContacts;
    std::uint64_t presenceGeneration{};
    std::vector<HWND> peerToggles;
    std::set<std::string> favorites, automaticPeers, removedDevices;
    std::mutex automaticMutex;
    std::deque<SendJob> queued;
    std::uint64_t nextJobId{};
    std::shared_ptr<Approval> pending;
    std::mutex mailboxMutex;
    std::vector<std::function<void()>> mailbox;
    std::jthread receiver, sender, peerSearch, relayPresence;
    std::jthread localRelay;
    std::jthread wifiDirectHost;
    std::jthread wifiDirectClient;
    std::map<std::string, lan::WifiDirectOffer> wifiDirectOffers;
    std::map<std::string, ULONGLONG> wifiDirectAttempts;
    std::set<std::string> wifiDirectRefused;
    std::string wifiDirectClientKey;
    std::wstring wifiDirectClientAddress;
    HANDLE wifiDirectCliProcess{};
    DWORD wifiDirectCliPid{};
    WifiDirectState wifiDirectState{WifiDirectState::idle};
    std::wstring wifiDirectDetail;
    std::jthread relayInviteListener, relayInviter;
    std::mutex localRelayMembersMutex;
    std::set<std::string> relayInvitationsSent, relayInvitationsShown;
    std::string relayInvitationTarget;
    std::atomic_bool localRelayRunning{};
    std::atomic_bool localRelayReady{};
    std::wstring localRelayPublicAddress;
    unsigned localRelayPublicPort{47641};
#ifdef FW3_REMOTE_CONTROL
    std::set<std::string> remoteAllowed, remoteTrusted;
    std::atomic<bool> remoteActive{}, remoteReady{}, remoteElevated{};
    std::unique_ptr<remote::Viewer> remoteViewer;
    std::string remoteViewerDevice;
    std::jthread remoteHost, remoteInstaller;
    remote::HostControl remoteControl;
    std::shared_ptr<void> remoteAdminProcess;
    std::jthread remoteAdminWorker;
    std::jthread remotePermissionWorker;
    bool remoteSetupRunning{};

    const wchar_t* remote_tip(bool active) const {
        if (active) return remoteElevated.load() ? L"FW3 Transfer · 관리자 원격 제어 중"
                                                : L"FW3 Transfer · 일반 권한 원격 제어 중";
        if (remoteReady.load()) return remoteElevated.load() ? L"FW3 Transfer · 관리자 원격 제어 준비됨"
                                                             : L"FW3 Transfer · 일반 권한 원격 제어 준비됨";
        return title;
    }
    void remote_notice(std::wstring_view message, bool active) {
        if (remoteSettingsDialog) PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
        if (!trayInstalled) return;
        auto item = notification();
        item.uFlags = NIF_TIP | NIF_SHOWTIP;
        wcscpy_s(item.szTip, remote_tip(active));
        if (!message.empty()) {
            item.uFlags |= NIF_INFO;
            item.dwInfoFlags = NIIF_INFO;
            wcscpy_s(item.szInfoTitle, L"FW3 Transfer 원격 제어");
            wcsncpy_s(item.szInfo, std::wstring(message).c_str(), _TRUNCATE);
        }
        Shell_NotifyIconW(NIM_MODIFY, &item);
    }

    void missing_remote_driver() {
        if (exiting) return;
        ui::CompletionNotice toast;
        toast.title = L"원격 제어";
        toast.message = remote::missingDriverNotice;
        toast.actionLabel = L"설정 열기";
        toast.group = L"remote-display-driver";
        toast.action = [this] { show_settings(); };
        toasts.push(window, theme, std::move(toast));
    }

    bool stop_managed_host() {
        if (!remoteControl) return true;
        SetEvent(remoteControl[remote::HostControl::stop]);
        if (WaitForSingleObject(remoteAdminProcess.get(), 4000) != WAIT_OBJECT_0) return false;
        remoteAdminWorker.request_stop();
        if (remoteAdminWorker.joinable()) remoteAdminWorker.join();
        remoteControl = {};
        remoteAdminProcess.reset();
        remoteActive.store(false);
        remote_notice({}, false);
        return true;
    }

    void start_remote_host(bool offerElevation = true) {
        if (!stop_managed_host()) return;
        remoteHost.request_stop();
        if (remoteHost.joinable()) remoteHost.join();
        if (remoteAllowed.empty()) return;
        remoteReady.store(false);
        remoteElevated.store(false);
        remote_notice({}, false);
        const bool elevated = remote::process_is_elevated();
        if (!elevated && offerElevation && start_managed_host()) return;
        remoteHost = std::jthread([this, elevated, allowed = remoteAllowed](std::stop_token stop) {
            const auto failed = [this](std::wstring_view error) {
                post([this, message = std::wstring(error)] { remote_notice(message, false); });
            };
            remote::HostCallbacks callbacks;
            callbacks.ready = [this, elevated] {
                remoteElevated.store(elevated);
                remoteReady.store(true);
                post([this] { remote_notice({}, remoteActive.load()); });
            };
            callbacks.allowed = [&allowed](std::string_view id) { return allowed.contains(std::string(id)); };
            callbacks.session = [this](remote::Channel& channel, remote::Mode mode, std::string_view) {
                bool missing = false;
                try { missing = remote::driver_status() == L"absent"; } catch (...) {}
                if (missing) {
                    post([this] { missing_remote_driver(); });
                    if (mode.view == remote::View::extended) {
                        channel.send(remote::Message::status, lan::utf8(remote::missingDriverNotice));
                        return;
                    }
                }
                remoteActive.store(true);
                post([this] { remote_notice(L"등록한 PC에서 원격 제어를 시작했습니다.", true); });
                remote::host_session(channel, mode);
                remoteActive.store(false);
                post([this] { remote_notice({}, false); });
            };
            callbacks.failed = failed;
            try { remote::listen(data, stop, callbacks); }
            catch (const lan::Error& error) { if (!stop.stop_requested()) failed(error.message); }
            catch (const std::exception& error) { if (!stop.stop_requested()) failed(lan::wide(error.what())); }
            remoteReady.store(false);
            remoteElevated.store(false);
        });
    }

    bool start_managed_host() {
        using Event = remote::HostControl;
        const auto control = Event::create();
        if (!control) return false;
        const std::shared_ptr<void> wake(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
        if (!wake) return false;
        const auto process = remote::request_managed_host(control.name, remoteAllowed);
        if (!process) return false;
        remoteControl = control;
        remoteAdminProcess = {process, [](void* handle) { CloseHandle(handle); }};
        remoteAdminWorker = std::jthread([this, control, wake, process = remoteAdminProcess](std::stop_token stop) {
            std::stop_callback cancel(stop, [&] { SetEvent(wake.get()); });
            const HANDLE wait[]{wake.get(), process.get(), control[Event::changed], control[Event::driverMissing], control[Event::ready]};
            bool ready = false;
            while (!stop.stop_requested()) {
                const auto signal = WaitForMultipleObjects(ready ? 4 : 5, wait, FALSE, INFINITE);
                if (signal == WAIT_OBJECT_0 || stop.stop_requested()) return;
                if (signal == WAIT_OBJECT_0 + 4) {
                    ready = true;
                    post([this, control] {
                        if (remoteControl.name != control.name || exiting) return;
                        remoteElevated.store(true);
                        remoteReady.store(true);
                        remote_notice({}, remoteActive.load());
                    });
                } else if (signal == WAIT_OBJECT_0 + 2) {
                    const bool active = WaitForSingleObject(control[Event::active], 0) == WAIT_OBJECT_0;
                    post([this, control, active] {
                        if (remoteControl.name != control.name) return;
                        remoteActive.store(active);
                        remote_notice(active ? L"등록한 PC에서 원격 제어를 시작했습니다." : L"", active);
                    });
                } else if (signal == WAIT_OBJECT_0 + 3) {
                    post([this, control] { if (remoteControl.name == control.name) missing_remote_driver(); });
                } else {
                    post([this, control, ready] {
                        if (remoteControl.name != control.name || exiting) return;
                        remote::restore_remote_display(data);
                        remote::restore_audio_outputs(data);
                        start_remote_host(false);
                        remote_notice(ready ? L"관리자 호스트가 종료되어 일반 권한으로 다시 시작했습니다."
                                            : L"관리자 호스트가 준비되지 않아 일반 권한으로 시작했습니다.", false);
                    });
                    return;
                }
            }
        });
        return true;
    }

    void disconnect_remote() {
        if (remoteControl) SetEvent(remoteControl[remote::HostControl::disconnect]);
        else start_remote_host(false);
    }

    bool confirm_remote_identity(const lan::Peer& peer, bool grant) {
        const auto label = grant ? L"이 PC에 원격 제어를 허용하시겠습니까?" : L"이 PC의 원격 접속 키를 등록하시겠습니까?";
        const auto details = peer.name + L"  (" + peer.address + L")\n\n" +
            (peer.android ? L"상대 기기의 Transfer에서 표시한 기기 키와 일치하는지 확인하세요.\n\n"
                          : L"상대 PC의 ‘연결 도구 → 내 원격 접속 키’에서 아래 키와 일치하는지 확인하세요.\n\n") +
            lan::wide(peer.deviceId) + L"\n\n" + label;
        const auto owner = remoteSettingsDialog ? remoteSettingsDialog : (settingsDialog ? settingsDialog : window);
        return MessageBoxW(owner, details.c_str(), title,
                           MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
    }

    void save_remote_peers() {
        const auto temporary = data / L"remote-peers.tmp";
        std::ofstream output(temporary, std::ios::trunc);
        for (const auto& id : remoteAllowed) output << "allow " << id << '\n';
        for (const auto& id : remoteTrusted) output << "trust " << id << '\n';
        output.close();
        if (!output || !MoveFileExW(temporary.c_str(), (data / L"remote-peers.txt").c_str(),
                                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            MessageBoxW(window, L"원격 제어 설정을 저장하지 못했습니다.", title, MB_OK | MB_ICONERROR);
    }

    void toggle_remote_allow(const lan::Peer& peer) {
        if (!remote::valid_device_id(peer.deviceId)) return;
        if (remoteAllowed.contains(peer.deviceId) && remote::managed_host_peer_approved(peer.deviceId)) {
            toggle_remote_admin(peer, true);
            return;
        }
        if (!remoteAllowed.erase(peer.deviceId)) {
            if (!confirm_remote_identity(peer, true)) return;
            remoteAllowed.insert(peer.deviceId);
            remoteTrusted.insert(peer.deviceId);
        }
        save_remote_peers();
        start_remote_host();
    }

    void toggle_remote_admin(const lan::Peer& peer, bool removePeer = false, bool deletePeer = false) {
        const bool approve = !removePeer && !remote::managed_host_peer_approved(peer.deviceId);
        if (remotePermissionWorker.joinable()) {
            if (!remotePermissionWorker.get_stop_token().stop_requested()) return;
            remotePermissionWorker.join();
        }
        const auto prompt = removePeer ? L"이 기기의 원격 제어와 관리자 창 제어 승인을 함께 해제할까요?" :
                            approve ? L"이 기기에서 관리자 창과 Windows UAC 승인 화면을 원격으로 제어하도록 승인할까요?" :
                                      L"이 기기의 관리자 창 원격 제어 승인을 해제할까요?";
        const auto owner = remoteSettingsDialog ? remoteSettingsDialog : window;
        if (!deletePeer && MessageBoxW(owner, prompt, title, MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
        std::wstring executable(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (!length || length >= executable.size()) return;
        executable.resize(length);
        const auto arguments = std::wstring(approve ? L"--remote-admin-approve " : L"--remote-admin-revoke ") +
                               lan::wide(peer.deviceId);
        SHELLEXECUTEINFOW setup{sizeof(setup)};
        setup.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        setup.hwnd = owner;
        setup.lpVerb = L"runas";
        setup.lpFile = executable.c_str();
        setup.lpParameters = arguments.c_str();
        setup.nShow = SW_HIDE;
        if (!ShellExecuteExW(&setup) || !setup.hProcess) {
            const auto error = GetLastError();
            MessageBoxW(owner, error == ERROR_CANCELLED ? L"Windows 관리자 승인이 취소되었습니다."
                                                       : L"관리자 승인 창을 열 수 없습니다.",
                        L"관리자 창 제어", MB_OK | MB_ICONWARNING);
            return;
        }
        auto process = std::shared_ptr<void>(setup.hProcess, [](void* handle) { CloseHandle(handle); });
        remotePermissionWorker = std::jthread([this, process, peer, approve, removePeer, deletePeer](std::stop_token stop) {
            lan::StopEvent wake(stop);
            const HANDLE events[]{wake.get(), process.get()};
            const auto result = wake ? WaitForMultipleObjects(2, events, FALSE, INFINITE) : WAIT_FAILED;
            if (stop.stop_requested()) return;
            DWORD exitCode{};
            const bool succeeded = result == WAIT_OBJECT_0 + 1 && GetExitCodeProcess(process.get(), &exitCode) && exitCode == 0;
            post([this, peer, approve, removePeer, deletePeer, succeeded] {
                remotePermissionWorker.request_stop();
                if (remoteSettingsDialog) PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
                if (!succeeded || remote::managed_host_peer_approved(peer.deviceId) != approve) {
                    MessageBoxW(remoteSettingsDialog ? remoteSettingsDialog : window,
                                L"현재 Windows 계정의 관리자 창 제어 승인을 변경하지 못했습니다.",
                                L"관리자 창 제어", MB_OK | MB_ICONWARNING);
                    return;
                }
                if (deletePeer) {
                    erase_device(peer);
                    return;
                }
                if (removePeer) {
                    remoteAllowed.erase(peer.deviceId);
                    save_remote_peers();
                }
                start_remote_host();
            });
        });
    }

    void connect_remote(const lan::Peer& peer, std::optional<remote::View> view) {
        const bool relayed = !peer.online && has_relay();
        if ((!peer.online && !relayed) || !remote::valid_device_id(peer.deviceId)) return;
        if (remoteViewer && remoteViewer->open()) { remoteViewer->activate(); return; }
        if (!remoteTrusted.contains(peer.deviceId)) {
            if (!confirm_remote_identity(peer, false)) return;
            remoteTrusted.insert(peer.deviceId);
            save_remote_peers();
        }
        const bool android = peer.android;
        if (android) view = remote::View::current;
        const auto codec = android ? std::optional{remote::Codec::h264} : std::nullopt;
        const auto owner = settingsDialog ? settingsDialog : window;
        try {
            remoteViewer = std::make_unique<remote::Viewer>(window, peer.name, relayed ? L"relay" : preferred_address(peer),
                                                            peer.deviceId, data, view, theme, codec, android);
            remoteViewerDevice = peer.deviceId;
        }
        catch (const lan::Error& error) { MessageBoxW(owner, error.message.c_str(), title, MB_OK | MB_ICONERROR); }
        catch (const std::exception& error) { MessageBoxW(owner, lan::wide(error.what()).c_str(), title, MB_OK | MB_ICONERROR); }
    }

    void show_game_picker(HWND owner, const lan::Peer* peer = nullptr) {
        if (remoteViewer && remoteViewer->open()) { remoteViewer->activate(); return; }
        GamePicker picker{ui::DialogAppearance(theme), data};
        if (peer) {
            if (!peer->online || peer->android || !remote::valid_device_id(peer->deviceId)) return;
            if (!remoteTrusted.contains(peer->deviceId) && !relayPeers.contains(peer->deviceId)) {
                if (!confirm_remote_identity(*peer, false)) return;
                remoteTrusted.insert(peer->deviceId);
                save_remote_peers();
            }
            picker.address = preferred_address(*peer);
            picker.key = peer->deviceId;
            picker.fixedTarget = true;
        }
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(113), owner, game_picker_proc,
                           reinterpret_cast<LPARAM>(&picker)) != IDOK || !picker.selected) return;
        try {
            remoteViewer = std::make_unique<remote::Viewer>(window, std::move(picker.selected->title),
                std::move(picker.address), picker.key, data, remote::View::game, theme, remote::Codec::h264,
                false, std::move(picker.selected->id));
            remoteViewerDevice = std::move(picker.key);
        } catch (const lan::Error& error) {
            MessageBoxW(owner, error.message.c_str(), title, MB_OK | MB_ICONERROR);
        } catch (const std::exception& error) {
            MessageBoxW(owner, lan::wide(error.what()).c_str(), title, MB_OK | MB_ICONERROR);
        }
    }

    void show_game_manager(HWND owner) {
        GameManager manager{ui::DialogAppearance(theme), data};
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(114), owner, game_manager_proc,
                        reinterpret_cast<LPARAM>(&manager));
    }

    void show_remote_identity(HWND owner) {
        try {
            RemoteIdentityDialog dialog{ui::DialogAppearance(theme), lan::wide(remote::device_id(data))};
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(110), owner, remote_identity_proc,
                            reinterpret_cast<LPARAM>(&dialog));
        }
        catch (const lan::Error& error) { MessageBoxW(owner, error.message.c_str(), title, MB_OK | MB_ICONERROR); }
    }

    static bool remote_display_installed() noexcept {
        try { return remote::driver_status() != L"absent"; }
        catch (...) { return false; }
    }

    void setup_remote_display(HWND promptOwner) {
        if (remoteSetupRunning || remote_display_installed()) return;
        std::wstring location(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, location.data(), static_cast<DWORD>(location.size()));
        if (!length || length >= location.size()) return;
        location.resize(length);
        const auto cli = lan::fs::path(location).parent_path() / L"fw3lan.exe";
        SHELLEXECUTEINFOW setup{sizeof(setup)};
        setup.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
        setup.hwnd = promptOwner;
        setup.lpVerb = L"runas";
        setup.lpFile = cli.c_str();
        setup.lpParameters = L"remote-display install";
        setup.nShow = SW_HIDE;
        if (!ShellExecuteExW(&setup) || !setup.hProcess) {
            if (GetLastError() != ERROR_CANCELLED)
                MessageBoxW(window, L"가상 모니터 설치 프로그램을 열 수 없습니다.", title, MB_OK | MB_ICONERROR);
            return;
        }
        remoteSetupRunning = true;
        update_remote_display_button(promptOwner, false, true);
        auto process = std::shared_ptr<void>(setup.hProcess, CloseHandle);
        remoteInstaller = std::jthread([this, process](std::stop_token stop) {
            lan::StopEvent wake(stop);
            const HANDLE events[]{wake.get(), process.get()};
            DWORD code = 1;
            if (wake && WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
                GetExitCodeProcess(process.get(), &code);
            if (stop.stop_requested()) return;
            post([this, code] {
                remoteSetupRunning = false;
                if (connectionToolsDialog) update_remote_display_button(connectionToolsDialog,
                    code == 0 || remote_display_installed(), false);
                MessageBoxW(connectionToolsDialog ? connectionToolsDialog : window, code == 0 ? L"원격 제어용 가상 모니터가 준비되었습니다."
                    : L"가상 모니터 설치에 실패했습니다. 관리자 터미널에서 fw3lan remote-display install을 실행해 원인을 확인하세요.",
                    title, MB_OK | (code == 0 ? MB_ICONINFORMATION : MB_ICONERROR));
            });
        });
    }
#endif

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
        wifiDirectSwitch = control(L"BUTTON", L"Wi-Fi Direct", WS_TABSTOP | BS_CHECKBOX, wifiDirectToggle);
#ifdef FW3_REMOTE_CONTROL
        gameManagerTool = control(L"BUTTON", L"게임 관리", WS_TABSTOP, manageGames);
        ui::add_tooltip(gameManagerTool, L"등록된 게임 관리");
#endif
        ui::add_tooltip(wifiDirectSwitch, L"Wi-Fi Direct 그룹 시작 또는 중지");
        peerLabel = control(L"STATIC", L"기기", SS_OWNERDRAW);
        peerList = control(WC_LISTVIEWW, L"기기", WS_TABSTOP | WS_CLIPCHILDREN | LVS_REPORT | LVS_SINGLESEL |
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
        for (HWND item : {sendButton, folder, gear, historyButton, refreshButton, queueButton,
                          wifiDirectSwitch, gameManagerTool, peerLabel, peerList, yes, no})
            context.set_font(item);
        context.set_font(peerLabel, ui::Type::strong);
        (void)ui::style_tool_button(sendButton, context, ui::ToolIcon::folder, ui::ToolLabel::menu);
        (void)ui::style_tool_button(folder, context, ui::ToolIcon::explorer);
        (void)ui::style_tool_button(gear, context, ui::ToolIcon::settings, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(historyButton, context, ui::ToolIcon::history, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(refreshButton, context, ui::ToolIcon::refresh, ui::ToolLabel::iconOnly);
        (void)ui::style_tool_button(queueButton, context, ui::ToolIcon::columns);
        (void)ui::style_tool_button(wifiDirectSwitch, context, ui::ToolIcon::none, ui::ToolLabel::toggle);
#ifdef FW3_REMOTE_CONTROL
        (void)ui::style_tool_button(gameManagerTool, context, ui::ToolIcon::play);
#endif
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
                      {{{folder, 82}, {queueButton, 66}},
                       {{wifiDirectSwitch, 97}
#ifdef FW3_REMOTE_CONTROL
                        , {gameManagerTool, 80}
#endif
                       }}, context.px(top), context.px(width - top));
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
        item.hIcon = ui::load_tray_icon(GetModuleHandleW(nullptr),120);
        if (!item.hIcon) item.hIcon = icon;
#ifdef FW3_REMOTE_CONTROL
        wcscpy_s(item.szTip, remote_tip(remoteActive.load()));
#else
        wcscpy_s(item.szTip, title);
#endif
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
        if (deferredWindowShow) ShowWindow(window, SW_HIDE);
        ShowWindow(window, deferredWindowShow ? std::exchange(deferredWindowShow, 0) : minimized ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(window);
        if (reopening) refresh_peers();
    }
    void remember_window() const {
        if (IsWindowVisible(window)) ui::save_window_placement(window, data.c_str());
    }
    void close_window() {
        remember_window();
        DestroyWindow(window);
    }
    void setup_android_tools(HWND owner, UINT connectAfter = 0) {
        if (androidToolsProcess) {
            if (connectAfter && !androidConnectionAfterInstall) androidConnectionAfterInstall = connectAfter;
            return;
        }
        if (MessageBoxW(owner, L"안드로이드 ADB 연결에 필요한 파일을 다운로드할까요?\n"
                              L"공식 scrcpy 패키지(ADB 포함)를 FW3 Transfer 데이터 폴더에 설치합니다.",
                        L"안드로이드 연결 도구 설치", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        try {
            androidToolsProcess = lan::install_android_tools();
            androidConnectionAfterInstall = connectAfter;
            if (owner == connectionToolsDialog) {
                const auto button = GetDlgItem(owner, androidToolsButton);
                SetWindowTextW(button, L"ADB 도구 설치 중…");
                EnableWindow(button, FALSE);
            } else {
                ui::CompletionNotice notice;
                notice.title = L"안드로이드 연결 도구";
                notice.message = L"연결 도구를 다운로드하고 있습니다.";
                toasts.push(window, theme, std::move(notice));
            }
            SetTimer(window, androidToolsTimer, 300, nullptr);
        } catch (const lan::Error& error) {
            MessageBoxW(owner, error.message.c_str(), L"안드로이드 연결 도구", MB_OK | MB_ICONWARNING);
        }
    }
    void check_android_tools() {
        if (!androidToolsProcess || WaitForSingleObject(androidToolsProcess, 0) == WAIT_TIMEOUT) return;
        KillTimer(window, androidToolsTimer);
        DWORD exitCode = 1;
        const bool succeeded = GetExitCodeProcess(androidToolsProcess, &exitCode) && exitCode == 0 &&
            lan::managed_android_tools_available();
        CloseHandle(androidToolsProcess);
        androidToolsProcess = nullptr;
        const auto connectAfter = std::exchange(androidConnectionAfterInstall, 0);
        if (connectionToolsDialog) {
            const auto button = GetDlgItem(connectionToolsDialog, androidToolsButton);
            const bool available = succeeded || lan::android_tools_available();
            SetWindowTextW(button, available ? L"ADB 도구 설치됨" : L"ADB 도구 설치");
            EnableWindow(button, !available);
            EnableWindow(GetDlgItem(connectionToolsDialog, wirelessAdbButton), lan::android_pairing_available());
        }
        if (!succeeded) {
            MessageBoxW(connectionToolsDialog ? connectionToolsDialog : window,
                        L"연결 도구를 설치하지 못했습니다. 네트워크를 확인한 뒤 다시 시도하세요.",
                        L"안드로이드 연결 도구", MB_OK | MB_ICONWARNING);
        } else if (connectAfter) {
            PostMessageW(window, WM_COMMAND, connectAfter, 0);
        } else if (!connectionToolsDialog) {
            ui::CompletionNotice notice;
            notice.title = L"안드로이드 연결 도구";
            notice.message = L"설치가 완료됐습니다.";
            toasts.push(window, theme, std::move(notice));
        }
    }
    void show_android_pairing(HWND owner = nullptr, bool openViewer = true) {
        if (!owner) owner = window;
        if (!IsWindowEnabled(owner)) return;
        const auto viewer = androidUsbProcesses[static_cast<size_t>(lan::AndroidDisplay::wifiVirtual)];
        if (viewer && WaitForSingleObject(viewer, 0) == WAIT_TIMEOUT) {
            MessageBoxW(owner, L"열려 있는 무선 ADB 화면을 닫은 뒤 페어링을 시작하세요.",
                        L"무선 ADB 페어링", MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (!lan::android_pairing_available()) {
            setup_android_tools(owner, openViewer ? androidWifiPair : 0);
            return;
        }
        AndroidPairDialog dialog{ui::DialogAppearance(theme, 4303)};
        dialog.openViewer = openViewer;
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(106), owner, android_pair_proc,
                           reinterpret_cast<LPARAM>(&dialog)) == IDOK) {
            if (openViewer) connect_android_display(androidWifiVirtual, dialog.serial);
            else MessageBoxW(owner, L"무선 ADB 페어링이 완료됐습니다.", L"무선 ADB 설정", MB_OK | MB_ICONINFORMATION);
        }
    }
    void connect_android_display(UINT command, std::wstring_view serial = {}) {
        const auto display = command == androidWifiVirtual ? lan::AndroidDisplay::wifiVirtual :
            command == androidUsbVirtual ? lan::AndroidDisplay::usbVirtual : lan::AndroidDisplay::usbMirror;
        auto& androidUsbProcess = androidUsbProcesses[static_cast<size_t>(display)];
        if (androidUsbProcess && WaitForSingleObject(androidUsbProcess, 0) == WAIT_TIMEOUT) {
            const auto process = GetProcessId(androidUsbProcess);
            EnumWindows([](HWND candidate, LPARAM target) -> BOOL {
                DWORD owner{};
                GetWindowThreadProcessId(candidate, &owner);
                if (owner != static_cast<DWORD>(target) || !IsWindowVisible(candidate)) return TRUE;
                if (IsIconic(candidate)) ShowWindow(candidate, SW_RESTORE);
                SetForegroundWindow(candidate);
                return FALSE;
            }, process);
            return;
        }
        if (androidUsbProcess) CloseHandle(androidUsbProcess);
        androidUsbProcess = nullptr;
        androidToolbars[static_cast<size_t>(display)].reset();
        try {
            if (!lan::android_tools_available()) {
                setup_android_tools(window, command);
                return;
            }
            androidUsbProcess = lan::launch_android_display(false, display, window, 240, serial);
            SetTimer(window, androidUsbTimer, 1000, nullptr);
        } catch (const lan::Error& error) {
            MessageBoxW(window, error.message.c_str(), L"Android ADB 연결", MB_OK | MB_ICONWARNING);
        }
    }
    void check_android_usb() {
        bool failed{}, wifiFailed{};
        for (size_t index = 0; index < androidUsbProcesses.size(); ++index) {
            auto& process = androidUsbProcesses[index];
            auto& androidToolbar = androidToolbars[index];
            if (!process) continue;
            if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
                if (androidToolbar && !androidToolbar->attached()) androidToolbar.reset();
                if (androidToolbar) androidToolbar->set_theme(theme);
                else if (const auto viewer = lan::android_viewer_window(process)) {
                    try { androidToolbar = std::make_unique<lan::AndroidToolbar>(viewer, theme); }
                    catch (const lan::Error&) { break; }
                }
                continue;
            }
            DWORD status{};
            const bool endedWithError = !GetExitCodeProcess(process, &status) || status != 0;
            if (index == static_cast<size_t>(lan::AndroidDisplay::wifiVirtual)) wifiFailed |= endedWithError;
            else failed |= endedWithError;
            CloseHandle(process);
            process = nullptr;
            androidToolbar.reset();
        }
        if (std::ranges::none_of(androidUsbProcesses, [](HANDLE process) { return process != nullptr; }))
            KillTimer(window, androidUsbTimer);
        if (failed) MessageBoxW(window,
            L"안드로이드 ADB 연결을 시작하지 못했거나 연결이 끊겼습니다. 폰의 디버깅 승인과 연결 상태를 확인하세요.",
            L"Android ADB 연결", MB_OK | MB_ICONWARNING);
        if (wifiFailed && MessageBoxW(window,
            L"무선 ADB 화면을 열지 못했습니다. 폰의 무선 디버깅이 켜져 있고 이 PC와 페어링되어 있어야 합니다.\n\n페어링 창을 열까요?",
            L"무선 ADB 연결", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) show_android_pairing();
    }
    void tray_menu(POINT point) {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, trayOpen, L"열기");
        AppendMenuW(menu, MF_STRING, relaySettings, L"중계 서버 설정…");
        AppendMenuW(menu, MF_STRING, connectionTools, L"연결 도구…");
#ifdef FW3_REMOTE_CONTROL
        if (remoteActive.load()) AppendMenuW(menu, MF_STRING, remoteStop, L"원격 제어 끊기");
#endif
        AppendMenuW(menu, MF_STRING, trayExit, L"종료");
        SetMenuDefaultItem(menu, trayOpen, FALSE);
        // The menu needs a foreground owner even when the main window is hidden.
        SetForegroundWindow(window);
        const auto command = ui::track_popup_menu(context, menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
            point.x, point.y, window, {{trayOpen, ui::ToolIcon::explorer}, {relaySettings, ui::ToolIcon::network},
                                      {connectionTools, ui::ToolIcon::settings},
                                      {remoteStop, ui::ToolIcon::stop}, {trayExit, ui::ToolIcon::close}});
        DestroyMenu(menu);
        PostMessageW(window, WM_NULL, 0, 0);
        if (command) PostMessageW(window, WM_COMMAND, command, 0);
    }
    std::map<std::string, std::string> local_relay_members() const {
        std::map<std::string, std::string> keys;
        std::ifstream file(data / L"managed-relay-members.txt", std::ios::binary);
        for (std::string id, key; file >> id >> key;) {
            fw3::relay::Key decoded{};
            if (!relay_peer_key(id) || !fw3::relay::decode_key(key, decoded))
                throw lan::Error{L"이 PC의 중계 기기 목록을 읽을 수 없습니다."};
            keys.insert_or_assign(id, key);
        }
        return keys;
    }

    void save_local_relay_members(const std::map<std::string, std::string>& keys) const {
        std::string contents;
        for (const auto& [id, key] : keys) contents += id + ' ' + key + '\n';
        lan::write_durable_setting(data / L"managed-relay-members.txt", contents);
    }

    bool local_relay_enabled() const {
        return std::ifstream(data / L"managed-relay-enabled").get() == '1';
    }

    std::pair<std::wstring, unsigned> local_relay_endpoint() const {
        std::ifstream saved(data / L"managed-relay-address.txt", std::ios::binary);
        std::string line;
        std::wstring address;
        unsigned port = 47641, savedPort{};
        if (std::getline(saved, line)) address = lan::wide(line);
        if (saved >> savedPort && savedPort > 0 && savedPort <= 65535) port = savedPort;
        if (address.empty()) {
            wchar_t hostname[MAX_COMPUTERNAME_LENGTH + 1]{};
            DWORD size = static_cast<DWORD>(std::size(hostname));
            if (GetComputerNameW(hostname, &size)) address.assign(hostname, size);
        }
        return {std::move(address), port};
    }

    std::wstring configure_local_relay_endpoint(HWND owner) {
        if (lan::fs::is_regular_file(data / L"cloudflare-host.txt"))
            return L"Cloudflare 연결 파일에 지정된 공개 주소를 사용합니다.";
        auto [address, port] = local_relay_endpoint();
        RelayEndpointDialog dialog{ui::DialogAppearance(theme, 4802), std::move(address), port};
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(111), owner, relay_endpoint_proc,
                            reinterpret_cast<LPARAM>(&dialog)) != IDOK) return {};
        lan::write_durable_setting(data / L"managed-relay-address.txt",
                                   lan::utf8(dialog.address) + '\n' + std::to_string(dialog.port));
        return L"공개 주소를 저장했습니다. 메인 설정에서 중계를 켜세요.";
    }

    void set_local_relay_enabled(bool enabled) {
        if (!enabled) {
            lan::write_durable_setting(data / L"managed-relay-enabled", "0");
            localRelay.request_stop();
            return;
        }
        if (localRelayRunning && !localRelay.get_stop_token().stop_requested()) return;
        if (localRelay.joinable()) localRelay.join();
        const bool cloudflare = lan::fs::is_regular_file(data / L"cloudflare-host.txt");
        auto [address, endpointPort] = cloudflare ? std::pair{std::wstring{}, 443u} : local_relay_endpoint();
        if (!cloudflare && !lan::tunnel::valid_endpoint(address, endpointPort))
            throw lan::Error{L"다른 기기에서 접속할 이 PC의 주소와 포트를 확인하세요."};
        const auto own = lan::remote::device_id(data);
        lan::tunnel::Settings local{L"127.0.0.1", 47641};
        if (!fw3::relay::decode_key(local_relay_key(own), local.key))
            throw lan::Error{L"중계 키를 만들 수 없습니다."};
        lan::write_durable_setting(data / L"managed-relay-enabled", "1");
        localRelayPublicAddress = std::move(address);
        localRelayPublicPort = endpointPort;
        const auto runRelay = [this, local, cloudflare](std::stop_token stop) {
            std::jthread origin, connector;
            const auto report = [this](const std::wstring& message) {
                post([this, message] { set_status(inbound, message.c_str(), ui::Status::error); });
            };
            try {
                fw3::relay::serve(cloudflare ? "127.0.0.1" : "::", "47641", data / L"managed-relay-members.txt", stop, [&] {
                    lan::tunnel::ensure_settings(data, local);
                    post([this] { refresh_relay_presence(); });
                    if (!cloudflare) {
                        localRelayReady = true;
                        post([this] {
                            invite_discovered_peer();
                            if (remoteSettingsDialog) PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
                            if (relayServerDialog) PostMessageW(relayServerDialog, remoteSettingsChanged, 0, 0);
                        });
                        return;
                    }
                    origin = std::jthread([&, this](std::stop_token originStop) {
                        try {
                            lan::web_relay::serve(local.port, originStop, [&] {
                                connector = std::jthread([&, this](std::stop_token connectorStop) {
                                    try {
                                        lan::web_relay::run_cloudflare(data, connectorStop, [this, stop](std::wstring endpoint) {
                                            post([this, stop, endpoint = std::move(endpoint)] {
                                                if (exiting || stop.stop_requested() || !localRelayRunning) return;
                                                localRelayPublicAddress = endpoint;
                                                localRelayReady = !endpoint.empty();
                                                if (localRelayReady) invite_discovered_peer();
                                                if (remoteSettingsDialog)
                                                    PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
                                                if (relayServerDialog)
                                                    PostMessageW(relayServerDialog, remoteSettingsChanged, 0, 0);
                                            });
                                        });
                                    } catch (const lan::Error& error) { report(error.message); }
                                    catch (const std::exception& error) { report(lan::wide(error.what())); }
                                });
                            });
                        } catch (const lan::Error& error) { report(error.message); }
                        catch (const std::exception& error) { report(lan::wide(error.what())); }
                    });
                });
            } catch (const lan::Error& error) {
                post([this, message = error.message] { MessageBoxW(window, message.c_str(), title, MB_ICONERROR); });
            } catch (const std::exception& error) {
                post([this, message = lan::wide(error.what())] {
                    const auto text = L"이 PC에서 중계 서버를 시작하지 못했습니다.\n" + message;
                    MessageBoxW(window, text.c_str(), title, MB_ICONERROR);
                });
            }
            origin.request_stop();
            if (origin.joinable()) origin.join();
            connector.request_stop();
            if (connector.joinable()) connector.join();
            localRelayReady = false;
            localRelayRunning = false;
            post([this] {
                if (remoteSettingsDialog) PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
                if (relayServerDialog) PostMessageW(relayServerDialog, remoteSettingsChanged, 0, 0);
            });
        };
        localRelayRunning = true;
        try {
            localRelay = std::jthread(runRelay);
        } catch (...) {
            localRelayRunning = false;
            throw;
        }
    }

    std::string local_relay_key(std::string_view target, std::stop_token stop = {}) {
        std::lock_guard guard(localRelayMembersMutex);
        if (stop.stop_requested()) return {};
        auto keys = local_relay_members();
        auto& key = keys[std::string(target)];
        if (key.empty()) {
            fw3::relay::Key newKey{};
            if (!fw3::relay::random_bytes(newKey)) throw lan::Error{L"상대 기기의 중계 키를 만들 수 없습니다."};
            key = relay_hex(newKey);
            save_local_relay_members(keys);
        }
        return key;
    }

    std::string prepare_local_relay_setup(std::string_view target) {
        if (!localRelayReady) throw lan::Error{L"먼저 메인 설정에서 ‘중계 서버’를 켜세요."};
        const auto own = lan::remote::device_id(data);
        if (target == own || !relay_peer_key(target)) throw lan::Error{L"상대 기기 파일을 여세요."};
        return std::string("FW3-RELAY/1\n") + std::string(target) + '\n' +
            lan::utf8(localRelayPublicAddress) + '\n' + std::to_string(localRelayPublicPort) + '\n' +
            local_relay_key(target) + '\n' + own + '\n' + lan::utf8(pcName.empty() ? lan::default_pc_name() : pcName);
    }

    bool export_local_relay_setup(HWND owner, std::string_view target) {
        return save_relay_file(owner, L"중계 연결 파일 내보내기", L"*.fw3relay", L"fw3relay", L"FW3-connection",
                               [&] { return prepare_local_relay_setup(target); });
    }

    void show_relay_server(HWND owner) {
        if (relayServerDialog || !IsWindowEnabled(owner)) return;
        RelayServerDialog dialog{ui::DialogAppearance(theme), data, {}, false,
            [this](HWND window) { return configure_local_relay_endpoint(window); },
            localRelayRunning, [this](HWND, std::wstring_view contents) {
                if (!lan::fs::is_regular_file(data / L"cloudflared.exe"))
                    throw lan::Error{L"Transfer 데이터 폴더에 cloudflared.exe를 추가하세요."};
                lan::web_relay::save_cloudflare_configuration(data, contents, false);
            }, [this]() -> std::wstring {
                if (!localRelayReady) return L"중계가 준비되는 중입니다.";
                return localRelayPublicPort == 443 && localRelayPublicAddress.starts_with(L"wss://")
                    ? L"Cloudflare 연결됨 · " + localRelayPublicAddress.substr(6) : L"이 PC의 중계가 실행 중입니다.";
            },
            [this](HWND window) -> std::wstring {
                if (!localRelayReady)
                    return localRelayRunning ? L"중계 연결이 준비된 뒤 다시 시도하세요."
                                             : L"메인 설정에서 ‘중계 서버’를 켠 뒤 내보낼 수 있습니다.";
                return register_relay_peer(window, nullptr, true)
                    ? L"상대 기기용 중계 연결 파일을 저장했습니다." : L"";
            }, relayServerDialog};
        try { dialog.saved = lan::tunnel::read_settings(data); }
        catch (const lan::Error&) { dialog.unreadable = true; }
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(107), owner, relay_server_proc,
                           reinterpret_cast<LPARAM>(&dialog)) != IDOK) return;
        if (!dialog.importedPeer.empty()) remember_relay_peer(owner, dialog.importedPeer, {dialog.importedName, false});
        else refresh_relay_presence();
        invite_discovered_peer();
    }

    void invite_discovered_peer() {
        if (exiting || !relayInvitationTarget.empty()) return;
        if (localRelayRunning && !localRelayReady) return;
        try {
            const auto route = lan::tunnel::read_settings(data);
            const bool hosting = localRelayReady;
            if (!route && !hosting) return;
            const auto own = lan::remote::device_id(data);
            const auto peer = std::ranges::find_if(peers, [&](const auto& candidate) {
                return candidate.online && relay_peer_key(candidate.deviceId) && candidate.deviceId != own &&
                    (hosting || own < candidate.deviceId) && !relayPeers.contains(candidate.deviceId) &&
                    !relayInvitationsSent.contains(candidate.deviceId);
            });
            if (peer == peers.end()) return;
            lan::RelayInvitation invitation{peer->deviceId, pcName.empty() ? lan::default_pc_name() : pcName,
                peer->address, hosting ? localRelayPublicAddress : route->host,
                hosting ? localRelayPublicPort : route->port, hosting};
            const RelayContact contact{peer->name, peer->android};
            relayInvitationsSent.insert(invitation.peer);
            relayInvitationTarget = invitation.peer;
            relayInviter = std::jthread([this, invitation, contact](std::stop_token stop) {
                bool accepted{};
                try {
                    accepted = lan::invite_relay_peer(data, invitation, stop, [&] {
                        return localRelayReady ? local_relay_key(invitation.peer, stop) : std::string{};
                    });
                } catch (const lan::Error&) {} catch (const std::exception&) {}
                post([this, id = invitation.peer, contact, accepted] {
                    relayInvitationTarget.clear();
                    if (exiting) return;
                    if (accepted && !removedDevices.contains(id)) remember_relay_peer(window, id, contact);
                    invite_discovered_peer();
                });
            });
        } catch (const lan::Error&) {} catch (const std::exception&) { relayInvitationTarget.clear(); }
    }

    bool relay_invitation_on_ui(std::function<bool(std::atomic_bool&)> action,
                                std::stop_token stop, const lan::ConnectionAlive& connected = {}) {
        struct Result {
            std::promise<bool> promise;
            std::atomic_bool cancelled{};
        };
        auto result = std::make_shared<Result>();
        auto value = result->promise.get_future();
        post([this, action = std::move(action), result] {
            bool accepted{};
            if (!exiting && !result->cancelled) {
                try { accepted = action(result->cancelled); }
                catch (const lan::Error&) {} catch (const std::exception&) {}
            }
            result->promise.set_value(accepted);
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(75);
        while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline && (!connected || connected())) {
            if (value.wait_for(std::chrono::milliseconds(150)) == std::future_status::ready) return value.get();
        }
        result->cancelled = true;
        return false;
    }

    bool compatible_relay_invitation(const lan::RelayInvitation& invitation) const {
        if (removedDevices.contains(invitation.peer)) return false;
        if (localRelayRunning && invitation.hosted) return false;
        const auto configured = lan::tunnel::read_settings(data);
        if (!configured) return invitation.hosted;
        return _wcsicmp(configured->host.c_str(), invitation.server.c_str()) == 0 &&
               configured->port == invitation.port;
    }

    bool approve_relay_invitation(const lan::RelayInvitation& invitation, std::stop_token stop,
                                  const lan::ConnectionAlive& connected) {
        return relay_invitation_on_ui([this, invitation](std::atomic_bool& cancelled) {
            if (!compatible_relay_invitation(invitation)) return false;
            if (!invitation.hosted && relayPeers.contains(invitation.peer)) return true;
            if (relayInvitationsShown.size() >= 64) return false;
            if (!relayInvitationsShown.insert(invitation.peer).second) return false;
            const auto main = invitation.name + L"을(를) 외부망 기기로 등록할까요?";
            const auto content = invitation.server + L":" + std::to_wstring(invitation.port) +
                                 L"\n기기 키 " + lan::wide(invitation.peer.substr(0, 12));
            TASKDIALOGCONFIG dialog{sizeof(dialog)};
            dialog.hwndParent = IsWindowVisible(window) ? window : nullptr;
            dialog.dwFlags = TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
            dialog.dwCommonButtons = TDCBF_YES_BUTTON | TDCBF_NO_BUTTON;
            dialog.pszWindowTitle = title;
            dialog.pszMainInstruction = main.c_str();
            dialog.pszContent = content.c_str();
            dialog.nDefaultButton = IDNO;
            dialog.lpCallbackData = reinterpret_cast<LONG_PTR>(&cancelled);
            dialog.pfCallback = [](HWND dialog, UINT message, WPARAM, LPARAM, LONG_PTR state) -> HRESULT {
                if (message == TDN_TIMER && *reinterpret_cast<std::atomic_bool*>(state))
                    SendMessageW(dialog, TDM_CLICK_BUTTON, IDNO, 0);
                return S_OK;
            };
            int response{};
            return SUCCEEDED(TaskDialogIndirect(&dialog, &response, nullptr, nullptr)) && response == IDYES && !cancelled;
        }, stop, connected);
    }

    bool apply_relay_invitation(const lan::RelayInvitation& invitation, std::string_view credential, std::stop_token stop) {
        return relay_invitation_on_ui([this, invitation, secret = std::string(credential)](std::atomic_bool&) {
            if (!compatible_relay_invitation(invitation)) return false;
            if (invitation.hosted) {
                lan::tunnel::Settings route{invitation.server, invitation.port};
                if (!fw3::relay::decode_key(secret, route.key)) return false;
                if (lan::tunnel::read_settings(data) != route) lan::tunnel::save_settings(data, route);
            }
            remember_relay_peer(window, invitation.peer, {invitation.name, invitation.android});
            return relayPeers.contains(invitation.peer);
        }, stop);
    }

    bool relay_online(const lan::Peer& peer) const {
        const auto state = relayStates.find(peer.deviceId);
        return state != relayStates.end() && state->second;
    }

    void update_relay_presence(std::uint64_t generation, const std::string& id, std::optional<bool> online) {
        if (generation != presenceGeneration) return;
        if (online) relayStates.insert_or_assign(id, *online);
        else if (relayStates.empty()) return;
        else relayStates.clear();
        const auto row = selected();
        const auto previous = row >= 0 ? peers[row].address : std::wstring{};
        sort_peers();
        populate_peers(previous);
        if (remoteSettingsDialog) PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
    }

    void refresh_relay_presence() {
        {
            std::lock_guard lock(relayPresenceMutex);
            relayPresenceStop.request_stop();
            relayPresenceStop = std::stop_source{};
            presenceContacts.clear();
            for (const auto& [id, contact] : relayPeers) {
                if (presenceContacts.size() >= fw3::relay::presenceContactLimit) break;
                presenceContacts.push_back(id);
            }
            ++presenceGeneration;
        }
        update_relay_presence(presenceGeneration, {}, std::nullopt);
        relayPresenceChanged.notify_all();
        if (relayPresence.joinable() || presenceContacts.empty()) return;
        relayPresence = std::jthread([this](std::stop_token stop) {
            std::uint64_t current{};
            std::unique_lock lock(relayPresenceMutex);
            while (relayPresenceChanged.wait(lock, stop, [&] { return presenceGeneration != current; })) {
                current = presenceGeneration;
                auto contacts = presenceContacts;
                auto source = relayPresenceStop;
                lock.unlock();
                if (!contacts.empty() && !stop.stop_requested()) {
                    std::stop_callback cancel(stop, [source]() mutable { source.request_stop(); });
                    try {
                        if (const auto settings = lan::tunnel::read_settings(data)) {
                            const auto identity = lan::remote::device_id(data);
                            std::erase(contacts, identity);
                            lan::tunnel::watch_presence(*settings, identity, contacts, source.get_token(),
                                [this, current](std::string_view id, std::optional<bool> online) {
                                    post([this, current, id = std::string(id), online] {
                                        update_relay_presence(current, id, online);
                                    });
                                });
                        }
                    } catch (const lan::Error&) {}
                }
                lock.lock();
            }
        });
    }

    bool save_relay_contacts(const std::map<std::string, RelayContact>& contacts, HWND owner) const {
        try {
            std::ostringstream text;
            for (const auto& [id, peer] : contacts)
                text << id << ' ' << peer.android << ' ' << std::quoted(lan::utf8(peer.name)) << '\n';
            lan::write_durable_setting(data / L"relay-peers.txt", text.str());
            return true;
        } catch (const lan::Error& error) {
            MessageBoxW(owner, error.message.c_str(), title, MB_OK | MB_ICONERROR);
        } catch (const std::exception& error) {
            MessageBoxW(owner, lan::wide(error.what()).c_str(), title, MB_OK | MB_ICONERROR);
        }
        return false;
    }

    bool register_relay_peer(HWND owner, const lan::Peer* selectedPeer = nullptr, bool exportOnly = false) {
        RelayPeerDialog dialog{ui::DialogAppearance(theme, 4503), data, pcName.empty() ? lan::default_pc_name() : pcName,
                               selectedPeer ? selectedPeer->name : std::wstring{},
                               selectedPeer ? selectedPeer->deviceId : std::string{}, selectedPeer && selectedPeer->android,
                               {}, exportOnly};
        if (localRelayReady) dialog.exportSetup = [this](HWND owner, std::string_view id) {
            return export_local_relay_setup(owner, id);
        };
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(108), owner, relay_peer_proc,
                            reinterpret_cast<LPARAM>(&dialog)) != IDOK) return false;
        try {
            if (dialog.id == lan::remote::device_id(data)) {
                MessageBoxW(owner, L"이 PC의 기기 키는 외부망 기기로 등록할 수 없습니다.", title, MB_OK | MB_ICONERROR);
                return false;
            }
        } catch (const lan::Error& error) {
            MessageBoxW(owner, error.message.c_str(), title, MB_OK | MB_ICONERROR);
            return false;
        }
        return remember_relay_peer(owner, dialog.id, {dialog.name, dialog.android});
    }

    bool remember_relay_peer(HWND owner, const std::string& id, const RelayContact& contact) {
        auto draft = relayPeers;
        draft.insert_or_assign(id, contact);
        if (!save_relay_contacts(draft, owner)) return false;
        relayPeers.swap(draft);
        removedDevices.erase(id);
        auto existing = std::ranges::find(peers, id, &lan::Peer::deviceId);
        std::wstring address;
        if (existing == peers.end()) {
            address = relay_address(id);
            peers.push_back({contact.name, address, {}, false, id, contact.android});
        } else {
            address = existing->address;
            existing->name = contact.name;
            if (!existing->online) existing->android = contact.android;
        }
        sort_peers();
        populate_peers(address);
        update_commands();
        refresh_relay_presence();
        return true;
    }

    bool forget_relay_peer(const lan::Peer& peer, HWND owner) {
        if (relay_peer_key(peer.deviceId)) {
            try {
                std::lock_guard guard(localRelayMembersMutex);
                auto keys = local_relay_members();
                if (keys.erase(peer.deviceId)) save_local_relay_members(keys);
            } catch (const lan::Error& error) {
                MessageBoxW(owner, error.message.c_str(), title, MB_OK | MB_ICONERROR);
                return false;
            }
        }
        auto draft = relayPeers;
        if (!draft.erase(peer.deviceId)) return true;
        if (!save_relay_contacts(draft, owner)) return false;
        relayPeers.swap(draft);
        bool keepPeer = peer.online;
#ifdef FW3_REMOTE_CONTROL
        keepPeer |= remoteAllowed.contains(peer.deviceId);
#endif
        if (!keepPeer) std::erase_if(peers, [&](const auto& item) { return item.deviceId == peer.deviceId; });
        populate_peers(peer.online ? peer.address : std::wstring{});
        update_commands();
        refresh_relay_presence();
        return true;
    }

    void erase_device(const lan::Peer& peer) {
        if (relayInvitationTarget == peer.deviceId) relayInviter.request_stop();
        if (!forget_relay_peer(peer, window)) return;
        const auto choice = peer_choice(peer);
        removedDevices.insert(choice);
        favorites.erase(choice);
        {
            std::lock_guard lock(automaticMutex);
            automaticPeers.erase(peer.deviceId);
        }
        relayInvitationsSent.erase(peer.deviceId);
        relayInvitationsShown.erase(peer.deviceId);
        save_peer_choices();
#ifdef FW3_REMOTE_CONTROL
        const bool wasAllowed = remoteAllowed.erase(peer.deviceId) != 0;
        const bool wasTrusted = remoteTrusted.erase(peer.deviceId) != 0;
        if (wasAllowed || wasTrusted) save_remote_peers();
        if (remoteViewerDevice == peer.deviceId) {
            remoteViewer.reset();
            remoteViewerDevice.clear();
        }
        if (wasAllowed) start_remote_host();
#endif
        std::erase_if(peers, [&](const auto& entry) { return peer_choice(entry) == choice; });
        std::erase_if(peersSeenDuringScan, [&](const auto& entry) { return peer_choice(entry) == choice; });
        populate_peers({});
        update_commands();
    }

    void delete_device(const lan::Peer& peer) {
        const auto prompt = peer.name + L"을(를) 삭제할까요?\n\n"
            L"이 기기의 등록, 즐겨찾기와 승인이 해제됩니다. 온라인 기기는 다음 검색에 다시 나타날 수 있습니다.";
        if (MessageBoxW(window, prompt.c_str(), title, MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
#ifdef FW3_REMOTE_CONTROL
        if (remote::valid_device_id(peer.deviceId) && remote::managed_host_peer_approved(peer.deviceId)) {
            toggle_remote_admin(peer, true, true);
            return;
        }
#endif
        erase_device(peer);
    }

    void show_remote_settings(HWND owner, const lan::Peer& peer) {
        if (remoteSettingsDialog || !IsWindowEnabled(owner)) return;
        RemoteSettingsDialog dialog{*this, ui::DialogAppearance(theme), peer};
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(109), owner,
                        remote_settings_proc, reinterpret_cast<LPARAM>(&dialog));
    }

    void show_connection_tools(HWND owner) {
        if (connectionToolsDialog || !IsWindowEnabled(owner)) return;
        ConnectionToolsDialog dialog{*this, ui::DialogAppearance(theme)};
        DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(112), owner,
                        connection_tools_proc, reinterpret_cast<LPARAM>(&dialog));
    }

    void update_wifi_direct_controls() const {
        SendMessageW(wifiDirectSwitch, BM_SETCHECK,
                     (wifiDirectCliProcess || wifiDirectState == WifiDirectState::active) ? BST_CHECKED : BST_UNCHECKED, 0);
        ui::set_tool_button_enabled(wifiDirectSwitch, !exiting && !wifiDirectCliProcess &&
            (wifiDirectState == WifiDirectState::idle || wifiDirectState == WifiDirectState::active));
        if (!connectionToolsDialog) return;
        const auto button = GetDlgItem(connectionToolsDialog, wifiDirectButton);
        const bool idle = wifiDirectState == WifiDirectState::idle;
        SetWindowTextW(button, idle ? L"Wi-Fi Direct 시작" : L"Wi-Fi Direct 중지");
        EnableWindow(button, !wifiDirectCliProcess && wifiDirectState != WifiDirectState::stopping);
        const wchar_t* status = L"꺼짐";
        switch (wifiDirectState) {
        case WifiDirectState::idle:
            if (!wifiDirectDetail.empty()) status = wifiDirectDetail.c_str();
            break;
        case WifiDirectState::starting: status = L"그룹 여는 중…"; break;
        case WifiDirectState::active: status = wifiDirectDetail.c_str(); break;
        case WifiDirectState::stopping: status = L"그룹 닫는 중…"; break;
        }
        if (wifiDirectCliProcess) status = L"CLI에서 그룹을 열었습니다.";
        SetDlgItemTextW(connectionToolsDialog, wifiDirectStatus, status);
    }

    void toggle_wifi_direct() {
        if (exiting || wifiDirectCliProcess || wifiDirectState == WifiDirectState::stopping) return;
        if (wifiDirectState != WifiDirectState::idle) {
            wifiDirectState = WifiDirectState::stopping;
            wifiDirectHost.request_stop();
            update_wifi_direct_controls();
            return;
        }
        wifiDirectState = WifiDirectState::starting;
        wifiDirectClient.request_stop();
        wifiDirectDetail.clear();
        update_wifi_direct_controls();
        try {
            wifiDirectHost = std::jthread([this, previousClient = std::move(wifiDirectClient)](std::stop_token stop) mutable {
                if (previousClient.joinable()) previousClient.join();
                std::wstring error;
                try {
                    lan::WifiDirectHostCallbacks callbacks;
                    callbacks.started = [this](std::wstring_view name, std::wstring_view, std::wstring_view ssid) {
                        post([this, name = std::wstring(name), ssid = std::wstring(ssid)] {
                            if (wifiDirectState != WifiDirectState::starting) return;
                            wifiDirectState = WifiDirectState::active;
                            advertised.set_wifi_direct(name, ssid);
                            wifiDirectDetail = ssid.empty() ? L"그룹 열림 · Windows 기본 이름" : L"그룹 열림 · " + ssid;
                            update_wifi_direct_controls();
                        });
                    };
                    lan::run_wifi_direct_host(stop, callbacks);
                } catch (const lan::Error& failure) {
                    error = failure.message;
                } catch (const std::exception& failure) {
                    error = lan::wide(failure.what());
                }
                post([this, error = std::move(error)] {
                    if (exiting) return;
                    const bool failed = !error.empty() && wifiDirectState != WifiDirectState::stopping;
                    wifiDirectState = WifiDirectState::idle;
                    advertised.set_wifi_direct({}, {});
                    wifiDirectDetail = failed ? L"그룹을 열 수 없습니다." : L"";
                    update_wifi_direct_controls();
                    if (failed)
                        MessageBoxW(connectionToolsDialog ? connectionToolsDialog : window,
                                    error.c_str(), L"Wi-Fi Direct", MB_OK | MB_ICONWARNING);
                    maybe_join_wifi_direct();
                });
            });
        } catch (const std::system_error&) {
            wifiDirectState = WifiDirectState::idle;
            wifiDirectDetail = L"그룹을 열 수 없습니다.";
            update_wifi_direct_controls();
            MessageBoxW(connectionToolsDialog ? connectionToolsDialog : window, wifiDirectDetail.c_str(),
                        L"Wi-Fi Direct", MB_OK | MB_ICONWARNING);
        }
    }

    std::wstring preferred_address(const lan::Peer& peer) const {
        if (peer.deviceId == wifiDirectClientKey && !wifiDirectClientAddress.empty())
            return wifiDirectClientAddress;
        return peer.address;
    }

    void clear_cli_wifi_direct() {
        if (!wifiDirectCliProcess) return;
        CloseHandle(wifiDirectCliProcess);
        wifiDirectCliProcess = nullptr;
        wifiDirectCliPid = 0;
        KillTimer(window, wifiDirectCliTimer);
        if (wifiDirectState == WifiDirectState::idle) advertised.set_wifi_direct({}, {});
        update_wifi_direct_controls();
    }

    bool cli_wifi_direct_notice(const COPYDATASTRUCT* message) {
        if (!message || message->dwData != lan::wifi_direct_host_copydata ||
            message->cbData != sizeof(lan::WifiDirectHostNotice) || !message->lpData) return false;
        const auto& notice = *static_cast<const lan::WifiDirectHostNotice*>(message->lpData);
        if (notice.deviceName[std::size(notice.deviceName) - 1] || notice.ssid[std::size(notice.ssid) - 1]) return false;
        if (!notice.deviceName[0]) {
            if (notice.process == wifiDirectCliPid) {
                clear_cli_wifi_direct();
                maybe_join_wifi_direct();
            }
            return true;
        }
        if (wifiDirectState != WifiDirectState::idle || !lan::valid_pc_name(notice.deviceName) ||
            (notice.ssid[0] && !lan::valid_pc_name(notice.ssid))) return false;
        try {
            if (lan::utf8(notice.ssid).size() > 32) return false;
        } catch (const lan::Error&) { return false; }
        const auto process = OpenProcess(SYNCHRONIZE, FALSE, notice.process);
        if (!process) return false;
        clear_cli_wifi_direct();
        wifiDirectCliProcess = process;
        wifiDirectCliPid = notice.process;
        wifiDirectClient.request_stop();
        advertised.set_wifi_direct(notice.deviceName, notice.ssid);
        update_wifi_direct_controls();
        SetTimer(window, wifiDirectCliTimer, 1000, nullptr);
        return true;
    }

    void accept_wifi_direct_offer(const lan::WifiDirectOffer& offer) {
        const auto peer = std::ranges::find(peers, offer.deviceId, &lan::Peer::deviceId);
        if (peer == peers.end() || !peer->online || peer->session != offer.session) return;
        const auto old = wifiDirectOffers.find(offer.deviceId);
        if (old != wifiDirectOffers.end() && old->second.session == offer.session && old->second.revision >= offer.revision)
            return;
        wifiDirectOffers.insert_or_assign(offer.deviceId, offer);
        wifiDirectAttempts.erase(offer.deviceId);
        wifiDirectRefused.erase(offer.deviceId);
        if (offer.deviceName.empty() && wifiDirectClientKey == offer.deviceId) {
            wifiDirectClientAddress.clear();
            wifiDirectClient.request_stop();
        }
        maybe_join_wifi_direct();
    }

    void maybe_join_wifi_direct() {
        KillTimer(window, wifiDirectRetryTimer);
        if (exiting || wifiDirectCliProcess || wifiDirectState != WifiDirectState::idle || !wifiDirectClientKey.empty()) return;
        const auto now = GetTickCount64();
        ULONGLONG nextRetry{};
        for (const auto& peer : peers) {
            const auto found = wifiDirectOffers.find(peer.deviceId);
            if (!peer.online || found == wifiDirectOffers.end() || found->second.session != peer.session ||
                found->second.deviceName.empty() || wifiDirectRefused.contains(peer.deviceId)) continue;
            if (const auto retry = wifiDirectAttempts.find(peer.deviceId);
                retry != wifiDirectAttempts.end() && retry->second > now) {
                if (!nextRetry || retry->second < nextRetry) nextRetry = retry->second;
                continue;
            }
            const auto offer = found->second;
            wifiDirectClientKey = offer.deviceId;
            try {
                wifiDirectClient = std::jthread([this, offer](std::stop_token stop) {
                    auto result = lan::WifiDirectClientResult::retry;
                    try {
                        result = lan::run_wifi_direct_client(stop, offer.deviceName, [this, &offer, stop](std::wstring_view address) {
                            post([this, stop, key = offer.deviceId, address = std::wstring(address)] {
                                if (!stop.stop_requested() && !wifiDirectCliProcess && wifiDirectClientKey == key &&
                                    wifiDirectState == WifiDirectState::idle)
                                    wifiDirectClientAddress = address;
                            });
                        });
                    } catch (const std::exception&) {}
                    post([this, offer, stop, result] {
                        const auto current = wifiDirectOffers.find(offer.deviceId);
                        if (!stop.stop_requested() && current != wifiDirectOffers.end() &&
                            current->second.session == offer.session && current->second.revision == offer.revision) {
                            if (result == lan::WifiDirectClientResult::refused) wifiDirectRefused.insert(offer.deviceId);
                            else wifiDirectAttempts.insert_or_assign(offer.deviceId, GetTickCount64() + 30000);
                        }
                        wifiDirectClientKey.clear();
                        wifiDirectClientAddress.clear();
                        maybe_join_wifi_direct();
                    });
                });
            } catch (const std::system_error&) {
                wifiDirectClientKey.clear();
                wifiDirectAttempts.insert_or_assign(offer.deviceId, now + 30000);
                if (!nextRetry) nextRetry = now + 30000;
                continue;
            }
            return;
        }
        if (nextRetry) SetTimer(window, wifiDirectRetryTimer, static_cast<UINT>(std::max<ULONGLONG>(1, nextRetry - now)), nullptr);
    }

    void show_settings() {
        if (!IsWindowEnabled(window)) return;
        const bool relayEnabled = local_relay_enabled();
        PreferencesDialog dialog{ui::DialogAppearance(theme, 3004), data, pcName, icons, rateEnabled, rateLimit,
            relayEnabled, [this](HWND owner) { show_relay_server(owner); },
            [this](HWND owner) { show_connection_tools(owner); }, &settingsDialog, data / L"Options"};
        const auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(102), window, settings_proc,
                                           reinterpret_cast<LPARAM>(&dialog));
        settingsDialog = nullptr;
        if (result != IDOK) return;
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
        if (dialog.relayEnabled != relayEnabled) {
            try {
                set_local_relay_enabled(dialog.relayEnabled);
            } catch (const lan::Error& error) {
                MessageBoxW(window, error.message.c_str(), title, MB_OK | MB_ICONERROR);
            } catch (const std::exception& error) {
                MessageBoxW(window, lan::wide(error.what()).c_str(), title, MB_OK | MB_ICONERROR);
            }
        }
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
        const auto load = [](HICON& target, SHSTOCKICONID identifier) {
            if (target) return;
            SHSTOCKICONINFO device{};
            device.cbSize = sizeof(device);
            if (SUCCEEDED(SHGetStockIconInfo(identifier, SHGSI_ICON | SHGSI_LARGEICON, &device)))
                target = device.hIcon;
        };
        load(pcImage, SIID_DESKTOPPC);
        load(phoneImage, SIID_DEVICECELLPHONE);
        pcIcon = peerImages.add(pcImage);
        phoneIcon = phoneImage ? peerImages.add(phoneImage) : pcIcon;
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
        const bool online = peer.online || relay_online(peer);
        ui::paint_device_tile(item.hdc, frame, context, peer.android ? ui::DeviceKind::phone : ui::DeviceKind::computer,
                             online, (state & LVIS_SELECTED) != 0,
                             (state & LVIS_FOCUSED) != 0 && GetFocus() == peerList,
                             (state & LVIS_DROPHILITED) != 0, favorites.contains(peer_choice(peer)));
        RECT caption{frame.left - context.px(ui::space::sm), frame.bottom + context.px(2),
                     frame.right + context.px(ui::space::sm), frame.bottom + context.px(ui::metrics::bodyText + ui::space::sm)};
        const auto label = peer_tile_name(peer.name);
        context.text(item.hdc, caption, label.c_str(), ui::Type::body, online ? colors.text : colors.muted,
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
            const bool aOnline = a.online || relay_online(a), bOnline = b.online || relay_online(b);
            if (aOnline != bOnline) return aOnline;
            return a.name == b.name ? a.address < b.address : a.name < b.name;
        });
    }
    bool has_relay() const {
        try { return lan::tunnel::read_settings(data).has_value(); }
        catch (const lan::Error&) { return false; }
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
                        peerAutomatic, L"파일 수신 자동 승인");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
#ifdef FW3_REMOTE_CONTROL
        if (remote::valid_device_id(peer.deviceId)) {
            const bool connectable = peer.online || has_relay();
            if (peer.android) {
                AppendMenuW(menu, MF_STRING | (connectable ? 0 : MF_GRAYED), remoteConnectAndroid, L"안드로이드 원격 화면");
            } else {
                AppendMenuW(menu, MF_STRING | (connectable ? 0 : MF_GRAYED), remoteConnectCurrent, L"원격 제어 · 현재 화면");
                AppendMenuW(menu, MF_STRING | (connectable ? 0 : MF_GRAYED), remoteConnectExtended, L"원격 제어 · 확장 화면");
                AppendMenuW(menu, MF_STRING | (peer.online ? 0 : MF_GRAYED), peerGame, L"게임 실행");
            }
        }
#endif
        if (relay_peer_key(peer.deviceId)) AppendMenuW(menu, MF_STRING, remoteSettings, L"기기 설정…");
        if (peer.android) {
            if (const auto adb = CreatePopupMenu()) {
                AppendMenuW(adb, MF_STRING, androidUsb, L"USB 화면 보기");
                AppendMenuW(adb, MF_STRING, androidUsbVirtual, L"USB · PC 해상도 가상 화면");
                AppendMenuW(adb, MF_STRING, androidWifiVirtual, L"무선 ADB · PC 해상도 가상 화면");
                if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(adb), L"USB · 무선 ADB"))
                    DestroyMenu(adb);
            }
        }
        AppendMenuW(menu, MF_STRING, peerDelete, L"기기 삭제…");
        const auto command = ui::track_popup_menu(context, menu, TPM_RETURNCMD, point.x, point.y, window,
            {{peerAutomatic, ui::ToolIcon::apply}, {remoteSettings, ui::ToolIcon::settings},
             {remoteConnectAndroid, ui::ToolIcon::fullscreen}, {remoteConnectCurrent, ui::ToolIcon::preview},
             {remoteConnectExtended, ui::ToolIcon::dockPanel}, {peerGame, ui::ToolIcon::play},
             {peerDelete, ui::ToolIcon::close}});
        DestroyMenu(menu);
        if (command == remoteSettings) { show_remote_settings(window, peer); return; }
        if (command == peerDelete) { delete_device(peer); return; }
        if (command == androidUsb || command == androidUsbVirtual || command == androidWifiVirtual) {
            connect_android_display(command);
            return;
        }
#ifdef FW3_REMOTE_CONTROL
        if (command == peerGame) { show_game_picker(window, &peer); return; }
        if (command == remoteConnectAndroid || command == remoteConnectCurrent || command == remoteConnectExtended) {
            std::optional<remote::View> view;
            if (command == remoteConnectCurrent) view = remote::View::current;
            if (command == remoteConnectExtended) view = remote::View::extended;
            connect_remote(peer, view);
            return;
        }
#endif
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
        if (row < 0 || static_cast<size_t>(row) >= peers.size()) return -1;
        const auto& peer = peers[row];
        if (!peer.online && !relay_online(peer)) return -1;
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
        if (removedDevices.contains(peer_choice(event))) return false;
        const auto matches = [&](const auto& peer) { return same_peer(event, peer); };
        const auto existing = std::ranges::find_if(peers, matches);
        const auto saved = relayPeers.find(event.deviceId);
        const auto& name = saved == relayPeers.end() ? event.name : saved->second.name;
        if (existing == peers.end()) {
            if (!event.online) return false;
            peers.push_back(event);
            peers.back().name = name;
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
            if (existing->online && existing->session == event.session && existing->name == name &&
                existing->address == event.address && existing->deviceId == event.deviceId &&
                existing->android == event.android) return false;
            if (existing->address == selectedAddress) selectedAddress = event.address;
            *existing = event;
            existing->name = name;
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
            if (remoteSettingsDialog) PostMessageW(remoteSettingsDialog, remoteSettingsChanged, 0, 0);
        }
        if (event.online) invite_discovered_peer();
        else if (event.deviceId == wifiDirectClientKey) {
            wifiDirectClientAddress.clear();
            wifiDirectClient.request_stop();
        }
        maybe_join_wifi_direct();
    }
    void set_peer_heading(const wchar_t* label) const {
        SetWindowTextW(peerLabel, label);
        InvalidateRect(peerLabel, nullptr, FALSE);
    }
    void finish_peer_refresh(std::optional<std::vector<lan::Peer>> found) {
        scanningPeers = false;
        set_peer_heading(found ? L"기기" : L"기기 · LAN 확인 실패");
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
        invite_discovered_peer();
    }
    void refresh_peers() {
        if (scanningPeers || exiting) return;
        removedDevices.clear();
        scanningPeers = true;
        peersSeenDuringScan.clear();
        set_peer_heading(L"기기 · LAN 확인 중");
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
            item.iImage = peer.android ? phoneIcon : pcIcon;
            item.pszText = peer.name.data();
            ListView_InsertItem(peerList, &item);
            const bool external = !peer.online && relayPeers.contains(peer.deviceId);
            ListView_SetItemText(peerList, row, 1, external ? const_cast<wchar_t*>(L"외부망") : peer.address.data());
            const auto state = relayStates.find(peer.deviceId);
            const auto text = peer.online ? L"연결됨" : !external ? L"꺼짐" :
                              state == relayStates.end() ? L"등록됨" : state->second ? L"연결됨" : L"꺼짐";
            ListView_SetItemText(peerList, row, 2, const_cast<wchar_t*>(text));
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
        if (peer.address.starts_with(L"relay/") && !has_relay()) {
            set_status(outbound, L"외부망으로 보내려면 설정에서 중계 서버를 등록하세요.", ui::Status::error);
            return;
        }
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
        job.peer.address = preferred_address(job.peer);
        auto control = std::make_shared<lan::Control>();
        const bool preferRelay = !job.peer.online && fw3::relay::valid_id(job.peer.deviceId) && has_relay();
        const auto speedLimit = rateEnabled ? static_cast<std::uint64_t>(rateLimit) * 1024 : 0;
        auto worker = std::jthread([this, peer = std::move(job.peer), control, paths = std::move(job.paths),
                                    speedLimit, preferRelay, senderName = pcName](std::stop_token stop) {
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
            options.relayFallback = true;
            options.identityFolder = data;
            options.senderName = senderName;
            options.expectedDevice = peer.deviceId;
            if (!peer.session.empty()) options.modern = true;
            options.changed = [this](lan::TransferState state, bool remote) {
                post([this, state, remote] { transfer_state(outbound, state, remote); });
            };
            options.connected = [this, peerName = peer.name](lan::ConnectionPath path) {
                post([this, peerName, path] {
                    outbound.activity = std::wstring(lan::connection_path_label(path)) + L" · " + peerName + L"에 전송 중";
                    if (outbound.state == lan::TransferState::running) set_status(outbound, outbound.activity.c_str());
                });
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
                lan::send_batch(preferRelay ? L"relay" : peer.address, paths, stop, [&](const lan::ProgressInfo& info) {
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
        inbound.activity = std::wstring(lan::connection_path_label(offer.path)) + L" · 전송 중";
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
        if (local_relay_enabled()) {
            try { set_local_relay_enabled(true); }
            catch (const lan::Error& error) { set_status(inbound, error.message.c_str(), ui::Status::error); }
            catch (const std::exception& error) { set_status(inbound, lan::wide(error.what()).c_str(), ui::Status::error); }
        }
        refresh_relay_presence();
        relayInviteListener = std::jthread([this](std::stop_token stop) {
            try {
                lan::listen_relay_invitations(data, stop,
                    [this](const auto& invitation, auto token, const auto& connected) {
                        return approve_relay_invitation(invitation, token, connected);
                    },
                    [this](const auto& invitation, auto credential, auto token) {
                        return apply_relay_invitation(invitation, credential, token);
                    });
            } catch (const lan::Error&) {} catch (const std::exception&) {}
        });
#ifdef FW3_REMOTE_CONTROL
        remote::restore_remote_display(data);
        remote::restore_audio_outputs(data);
        SetTimer(window, idleDisplayTimer, 200, nullptr);
        start_remote_host();
#endif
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
            callbacks.wifiDirectChanged = [this](const lan::WifiDirectOffer& offer) {
                post([this, offer] { accept_wifi_direct_offer(offer); });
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
                        using Count = ui::CompletionNotice::Metric::Count;
                        ui::CompletionNotice notice;
                        notice.title = L"받기 완료";
                        notice.detail = (result.fileRenamed ? L"중복 이름 변경 · " : L"최근 받은 파일 · ") + name;
                        notice.group = L"receive-completed";
                        const auto elapsed = inbound.last ? inbound.last->elapsed : 0;
                        notice.metrics = {{
                            {L"받은 파일", {}, Count{1, L"개"}},
                            {L"전체 용량", {}, Count{result.bytes, {}, [](std::uint64_t bytes) {
                                return lan::format_progress_bytes(static_cast<double>(bytes));
                            }}},
                            {L"소요 시간", {}, Count{static_cast<std::uint64_t>(std::max(0.0, elapsed) * 1000), {},
                                [](std::uint64_t ms) { return format_transfer_duration(ms / 1000.0); }}}
                        }};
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
            close_window();
            return;
        }
        if (exiting) return;
        remember_window();
        exiting = true;
        update_commands();
        request_transfer_stops();
        SetTimer(window, 714, 600, nullptr);
    }
    void stop_network() {
        wifiDirectHost.request_stop();
        wifiDirectClient.request_stop();
#ifdef FW3_REMOTE_CONTROL
        remoteHost.request_stop();
        if (remoteControl) SetEvent(remoteControl[remote::HostControl::stop]);
        remoteAdminWorker.request_stop();
        remoteInstaller.request_stop();
        remoteViewer.reset();
#endif
        if (outbound.control) outbound.control->cancel();
        if (inbound.control) inbound.control->cancel();
        sender.request_stop();
        receiver.request_stop();
        peerSearch.request_stop();
        relayPresence.request_stop();
        relayInviteListener.request_stop();
        relayInviter.request_stop();
    }

};

INT_PTR CALLBACK remote_settings_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int name = 4600, status = 4601, allow = 4605, admin = 4606, key = 4607, forget = 4609;
    auto* input = reinterpret_cast<RemoteSettingsDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        input = reinterpret_cast<RemoteSettingsDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(input));
        input->app.remoteSettingsDialog = dialog;
        input->appearance.apply(dialog, GetDpiForWindow(dialog));
        input->appearance.core.set_font(GetDlgItem(dialog, name), ui::Type::strong);
        ui::style_dialog_label(GetDlgItem(dialog, 4614), input->appearance.core, ui::ToolIcon::shield);
        for (const auto& [id, icon] : {std::pair{key, ui::ToolIcon::clipboard}, {relayPeerButton, ui::ToolIcon::network},
                                      {forget, ui::ToolIcon::remove}})
            (void)ui::style_button(GetDlgItem(dialog, id), ui::Button::secondary, icon, ui::ButtonIconPlacement::leading);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::primary);
        for (int id : {allow, admin})
            (void)ui::style_tool_button(GetDlgItem(dialog, id), input->appearance.core, ui::ToolIcon::none, ui::ToolLabel::toggle);
    }
    if (!input) return FALSE;
    auto& app = input->app;
    if (message == WM_DESTROY) {
        app.remoteSettingsDialog = nullptr;
        return FALSE;
    }
    if (message == WM_DRAWITEM)
        return ui::draw_button(input->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message != WM_INITDIALOG && message != remoteSettingsChanged && message != WM_COMMAND) return FALSE;

    if (message == WM_INITDIALOG || message == remoteSettingsChanged) {
        const auto found = std::ranges::find(app.peers, input->device.deviceId, &lan::Peer::deviceId);
        if (found != app.peers.end()) input->device = *found;
        else input->device.online = false;
        const auto& peer = input->device;
        const bool registered = app.relayPeers.contains(peer.deviceId);
        SetDlgItemTextW(dialog, name, peer.name.c_str());
        SetDlgItemTextW(dialog, status, peer.online ? (registered ? L"내부망 온라인 · 외부망 등록됨" : L"내부망 온라인")
            : registered ? (app.relay_online(peer) ? L"외부망 온라인" : L"외부망 등록됨 · 오프라인") : L"오프라인");
        SetDlgItemTextW(dialog, relayPeerButton, registered ? L"외부망 기기 편집…" : L"외부망 기기 등록…");
        EnableWindow(GetDlgItem(dialog, forget), registered);
#ifdef FW3_REMOTE_CONTROL
        const bool allowed = app.remoteAllowed.contains(peer.deviceId);
        const bool elevated = allowed && remote::managed_host_peer_approved(peer.deviceId);
        const bool pending = app.remotePermissionWorker.joinable() &&
                             !app.remotePermissionWorker.get_stop_token().stop_requested();
        EnableWindow(GetDlgItem(dialog, allow), !pending);
        EnableWindow(GetDlgItem(dialog, admin), allowed && !pending);
        SendDlgItemMessageW(dialog, allow, BM_SETCHECK, allowed ? BST_CHECKED : BST_UNCHECKED, 0);
        SendDlgItemMessageW(dialog, admin, BM_SETCHECK, elevated ? BST_CHECKED : BST_UNCHECKED, 0);
        SetDlgItemTextW(dialog, allow, allowed ? L"원격 제어 승인됨" : L"원격 제어 허용");
        SetDlgItemTextW(dialog, admin, elevated ? L"관리자 창 제어 승인됨" : L"관리자 창 제어 승인");
#else
        for (int id : {allow, admin, key}) EnableWindow(GetDlgItem(dialog, id), FALSE);
#endif
        return TRUE;
    }
    const auto command = LOWORD(wp);
    if (command == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (const auto button = GetDlgItem(dialog, command); !button || !IsWindowEnabled(button)) return FALSE;
    const auto target = input->device;
    switch (command) {
#ifdef FW3_REMOTE_CONTROL
    case allow: app.toggle_remote_allow(target); break;
    case admin: app.toggle_remote_admin(target); break;
    case key: app.show_remote_identity(dialog); return TRUE;
#endif
    case relayPeerButton: app.register_relay_peer(dialog, &target); break;
    case forget:
        if (MessageBoxW(dialog, L"이 기기의 외부망 등록을 해제할까요?", title,
                        MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES)
            app.forget_relay_peer(target, dialog);
        break;
    default: return FALSE;
    }
    PostMessageW(dialog, remoteSettingsChanged, 0, 0);
    return TRUE;
}

INT_PTR CALLBACK connection_tools_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int key = 4607, card = 4612;
    auto* state = reinterpret_cast<ConnectionToolsDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<ConnectionToolsDialog*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        auto& [app, appearance] = *state;
        app.connectionToolsDialog = dialog;
        appearance.apply(dialog, GetDpiForWindow(dialog));
        for (const auto& [id, icon] : {std::pair{remoteDisplayButton, ui::ToolIcon::preview},
                                      {androidToolsButton, ui::ToolIcon::terminal}, {wirelessAdbButton, ui::ToolIcon::settings},
                                      {key, ui::ToolIcon::clipboard}, {card, ui::ToolIcon::saveAs},
                                      {wifiDirectButton, ui::ToolIcon::network}})
            (void)ui::style_button(GetDlgItem(dialog, id), ui::Button::secondary, icon, ui::ButtonIconPlacement::leading);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, gamePickerButton), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(dialog, gameManagerButton), ui::Button::secondary);
#ifdef FW3_REMOTE_CONTROL
        update_remote_display_button(dialog, App::remote_display_installed(), app.remoteSetupRunning);
#else
        for (int id : {remoteDisplayButton, key, gamePickerButton, gameManagerButton})
            EnableWindow(GetDlgItem(dialog, id), FALSE);
#endif
        const bool androidReady = lan::android_tools_available();
        if (androidReady || app.androidToolsProcess) {
            SetDlgItemTextW(dialog, androidToolsButton, androidReady ? L"ADB 도구 설치됨" : L"ADB 도구 설치 중…");
            EnableWindow(GetDlgItem(dialog, androidToolsButton), FALSE);
        }
        EnableWindow(GetDlgItem(dialog, wirelessAdbButton), lan::android_pairing_available());
        app.update_wifi_direct_controls();
        return TRUE;
    }
    if (!state) return FALSE;
    auto& [app, appearance] = *state;
    if (message == WM_DESTROY) { app.connectionToolsDialog = nullptr; return FALSE; }
    if (message == WM_DRAWITEM) return ui::draw_button(appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message != WM_COMMAND) return FALSE;
    const auto command = LOWORD(wp);
    if (command == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (const auto button = GetDlgItem(dialog, command); !button || !IsWindowEnabled(button)) return FALSE;
    switch (command) {
#ifdef FW3_REMOTE_CONTROL
    case gamePickerButton: app.show_game_picker(dialog); return TRUE;
    case gameManagerButton: app.show_game_manager(dialog); return TRUE;
    case key: app.show_remote_identity(dialog); return TRUE;
    case remoteDisplayButton: app.setup_remote_display(dialog); return TRUE;
#endif
    case androidToolsButton: app.setup_android_tools(dialog); return TRUE;
    case wirelessAdbButton: app.show_android_pairing(dialog, false); return TRUE;
    case wifiDirectButton: app.toggle_wifi_direct(); return TRUE;
    case card:
        try {
            save_device_card(dialog, app.data, app.pcName.empty() ? lan::default_pc_name() : app.pcName);
        } catch (const lan::Error& error) {
            MessageBoxW(dialog, error.message.c_str(), title, MB_OK | MB_ICONERROR);
        }
        return TRUE;
    default: return FALSE;
    }
}

#ifdef FW3_REMOTE_CONTROL
INT_PTR CALLBACK game_manager_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int list = 4920, add = 4921, remove = 4922, name = 4923, path = 4924, status = 4925, save = 4926;
    auto* state = reinterpret_cast<GameManager*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<GameManager*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state) return FALSE;
    if (message == WM_DRAWITEM)
        return ui::draw_button(state->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    const auto selected = [&]() -> const remote::GameEntry* {
        const auto index = SendDlgItemMessageW(dialog, list, LB_GETCURSEL, 0, 0);
        return index >= 0 && static_cast<std::size_t>(index) < state->games.size() ? &state->games[index] : nullptr;
    };
    const auto update_form = [&](const remote::GameEntry* entry, bool saved) {
        SetDlgItemTextW(dialog, name, entry ? entry->title.c_str() : L"");
        SetDlgItemTextW(dialog, path, !entry ? L"" : entry->applicationId.empty() ?
                       entry->executable.c_str() : entry->applicationId.c_str());
        EnableWindow(GetDlgItem(dialog, name), entry != nullptr);
        EnableWindow(GetDlgItem(dialog, remove), saved && entry != nullptr);
        EnableWindow(GetDlgItem(dialog, save), entry != nullptr && !saved && !entry->title.empty());
    };
    const auto refresh = [&](std::string_view id) {
        state->pending.reset();
        state->games = remote::game_entries(state->data);
        SendDlgItemMessageW(dialog, list, LB_RESETCONTENT, 0, 0);
        for (std::size_t index = 0; index < state->games.size(); ++index) {
            const auto& game = state->games[index];
            SendDlgItemMessageW(dialog, list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(game.title.c_str()));
            if (game.id == id || (id.empty() && index == 0))
                SendDlgItemMessageW(dialog, list, LB_SETCURSEL, index, 0);
        }
        update_form(selected(), true);
    };
    try {
        if (message == WM_INITDIALOG) {
            state->appearance.apply(dialog, GetDpiForWindow(dialog));
            for (int id : {name, path}) ui::style_dialog_field(GetDlgItem(dialog, id), state->appearance.core);
            for (int id : {add, remove, IDCANCEL}) (void)ui::style_button(GetDlgItem(dialog, id), ui::Button::secondary);
            (void)ui::style_button(GetDlgItem(dialog, save), ui::Button::primary);
            SendDlgItemMessageW(dialog, name, EM_SETLIMITTEXT, 80, 0);
            refresh({});
            if (state->games.empty()) SetDlgItemTextW(dialog, status, L"등록된 게임이 없습니다.");
            return TRUE;
        }
        if (message != WM_COMMAND) return FALSE;
        const auto command = LOWORD(wp);
        if (command == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        if (command == list && HIWORD(wp) == LBN_SELCHANGE) {
            state->pending.reset();
            update_form(selected(), true);
            SetDlgItemTextW(dialog, status, L"");
            return TRUE;
        }
        if (command == name && HIWORD(wp) == EN_CHANGE) {
            wchar_t value[81]{};
            GetDlgItemTextW(dialog, name, value, static_cast<int>(std::size(value)));
            const auto entry = state->pending ? &*state->pending : selected();
            EnableWindow(GetDlgItem(dialog, save), entry && *value && (state->pending || entry->title != value));
            return TRUE;
        }
        if (command == add) {
            constexpr GUID picker{0x034812ba,0x2594,0x45bc,{0x9e,0x36,0x39,0x89,0x67,0x1c,0x4a,0xdc}};
            lan::fs::path executable;
            const auto result = ui::choose_open_file(dialog, picker, executable, L"게임 실행 파일 선택", L"실행 파일", L"*.exe");
            if (result == S_FALSE || result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return TRUE;
            if (FAILED(result)) throw lan::Error{L"게임 실행 파일을 열 수 없습니다."};
            const auto existing = std::ranges::find_if(state->games, [&](const auto& game) {
                return !game.executable.empty() &&
                    CompareStringOrdinal(game.executable.c_str(), -1, executable.c_str(), -1, TRUE) == CSTR_EQUAL;
            });
            if (existing != state->games.end()) {
                const auto id = existing->id;
                refresh(id);
                SetDlgItemTextW(dialog, status, L"이미 등록된 실행 파일입니다.");
                return TRUE;
            }
            SendDlgItemMessageW(dialog, list, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
            auto display = executable.stem().wstring();
            if (display.size() > 80) display.resize(IS_HIGH_SURROGATE(display[79]) ? 79 : 80);
            state->pending = remote::GameEntry{{}, std::move(display), std::move(executable), {}, {}};
            update_form(&*state->pending, false);
            SetDlgItemTextW(dialog, status, L"표시 이름을 확인하고 저장하세요.");
            SetFocus(GetDlgItem(dialog, name));
            SendDlgItemMessageW(dialog, name, EM_SETSEL, 0, -1);
            return TRUE;
        }
        if (command == save) {
            const auto entry = state->pending ? &*state->pending : selected();
            if (!entry || !IsWindowEnabled(GetDlgItem(dialog, save))) return TRUE;
            auto game = *entry;
            wchar_t value[81]{};
            GetDlgItemTextW(dialog, name, value, static_cast<int>(std::size(value)));
            game.title = value;
            if (game.id.empty()) {
                GUID id{};
                wchar_t guid[39]{};
                if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, guid, static_cast<int>(std::size(guid))))
                    throw lan::Error{L"게임 ID를 만들 수 없습니다."};
                for (auto ch : std::wstring_view(guid)) {
                    if (ch >= L'A' && ch <= L'F') ch += L'a' - L'A';
                    if ((ch >= L'a' && ch <= L'f') || (ch >= L'0' && ch <= L'9')) game.id += static_cast<char>(ch);
                }
            }
            remote::register_game(state->data, game);
            refresh(game.id);
            SetDlgItemTextW(dialog, status, L"저장했습니다.");
            return TRUE;
        }
        if (command == remove) {
            if (const auto entry = selected()) {
                const auto question = L"‘" + entry->title + L"’을(를) 원격 게임 목록에서 삭제할까요?";
                if (MessageBoxW(dialog, question.c_str(), title, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
                    remote::remove_game(state->data, entry->id);
                    refresh({});
                    SetDlgItemTextW(dialog, status, L"목록에서 삭제했습니다.");
                }
            }
            return TRUE;
        }
    } catch (const lan::Error& error) {
        MessageBoxW(dialog, error.message.c_str(), title, MB_OK | MB_ICONWARNING);
        return TRUE;
    } catch (const std::exception& error) {
        MessageBoxW(dialog, lan::wide(error.what()).c_str(), title, MB_OK | MB_ICONWARNING);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK game_picker_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    constexpr int addressBox = 4900, keyBox = 4901, load = 4902, list = 4903, status = 4904;
    auto* state = reinterpret_cast<GamePicker*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<GamePicker*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LPARAM>(state));
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        SendDlgItemMessageW(dialog, addressBox, EM_SETLIMITTEXT, 15, 0);
        SendDlgItemMessageW(dialog, keyBox, EM_SETLIMITTEXT, 64, 0);
        SetDlgItemTextW(dialog, addressBox, state->address.c_str());
        SetDlgItemTextW(dialog, keyBox, lan::wide(state->key).c_str());
        if (state->fixedTarget) {
            EnableWindow(GetDlgItem(dialog, addressBox), FALSE);
            EnableWindow(GetDlgItem(dialog, keyBox), FALSE);
        }
        (void)ui::style_button(GetDlgItem(dialog, load), ui::Button::secondary);
        (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
        EnableWindow(GetDlgItem(dialog, IDOK), FALSE);
        if (!state->address.empty() && !state->key.empty()) PostMessageW(dialog, WM_COMMAND, load, 0);
        return TRUE;
    }
    if (!state) return FALSE;
    if (message == WM_DRAWITEM)
        return ui::draw_button(state->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message == WM_DESTROY) {
        state->worker.request_stop();
        return FALSE;
    }
    if (message == gameCatalogReady && state->result.valid()) {
        auto result = state->result.get();
        state->games = std::move(result.games);
        for (const auto& game : state->games)
            SendDlgItemMessageW(dialog, list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(game.title.c_str()));
        SetDlgItemTextW(dialog, status, !result.error.empty() ? result.error.c_str() :
            state->games.empty() ? L"이 호스트에 등록된 게임이 없습니다." : L"실행할 게임을 선택하세요.");
        if (!state->fixedTarget) {
            EnableWindow(GetDlgItem(dialog, addressBox), TRUE);
            EnableWindow(GetDlgItem(dialog, keyBox), TRUE);
        }
        EnableWindow(GetDlgItem(dialog, load), TRUE);
        if (!state->games.empty()) {
            SetFocus(GetDlgItem(dialog, list));
            SendDlgItemMessageW(dialog, list, LB_SETCURSEL, 0, 0);
            EnableWindow(GetDlgItem(dialog, IDOK), TRUE);
        }
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    const auto command = LOWORD(wp);
    if (command == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (command == list && HIWORD(wp) == LBN_SELCHANGE) {
        EnableWindow(GetDlgItem(dialog, IDOK), SendDlgItemMessageW(dialog, list, LB_GETCURSEL, 0, 0) != LB_ERR);
        return TRUE;
    }
    if (command == IDOK || (command == list && HIWORD(wp) == LBN_DBLCLK)) {
        const auto selected = SendDlgItemMessageW(dialog, list, LB_GETCURSEL, 0, 0);
        if (selected >= 0 && static_cast<std::size_t>(selected) < state->games.size()) {
            state->selected = std::move(state->games[static_cast<std::size_t>(selected)]);
            EndDialog(dialog, IDOK);
        }
        return TRUE;
    }
    if ((command == addressBox || command == keyBox) && HIWORD(wp) == EN_CHANGE) {
        state->games.clear();
        SendDlgItemMessageW(dialog, list, LB_RESETCONTENT, 0, 0);
        SetDlgItemTextW(dialog, status, L"");
        EnableWindow(GetDlgItem(dialog, IDOK), FALSE);
        return TRUE;
    }
    if (command != load || state->result.valid()) return FALSE;
    wchar_t address[16]{}, key[65]{};
    GetDlgItemTextW(dialog, addressBox, address, static_cast<int>(std::size(address)));
    GetDlgItemTextW(dialog, keyBox, key, static_cast<int>(std::size(key)));
    state->address = address;
    state->key = lan::utf8(key);
    std::ranges::transform(state->key, state->key.begin(), [](char ch) {
        return ch >= 'A' && ch <= 'F' ? static_cast<char>(ch + ('a' - 'A')) : ch;
    });
    if (state->address.empty() || state->address.find_first_not_of(L"0123456789.") != std::wstring::npos ||
        !remote::valid_device_id(state->key)) {
        SetDlgItemTextW(dialog, status, L"게임 PC의 IPv4 주소와 FW3 접속 키 64자를 입력하세요.");
        return TRUE;
    }
    state->games.clear();
    SendDlgItemMessageW(dialog, list, LB_RESETCONTENT, 0, 0);
    SetDlgItemTextW(dialog, status, L"게임 목록을 불러오는 중…");
    for (int id : {addressBox, keyBox, load, IDOK}) EnableWindow(GetDlgItem(dialog, id), FALSE);
    std::promise<GamePicker::Result> completion;
    state->result = completion.get_future();
    state->worker = std::jthread([dialog, done = std::move(completion), address = state->address,
                                  key = state->key, data = state->data](std::stop_token stop) mutable {
        GamePicker::Result result;
        try {
            const remote::Mode mode{1920, 1080, remote::View::game, remote::Codec::h264};
            auto channel = remote::connect(address, key, data, mode, stop);
            result.games = remote::read_game_catalog(*channel);
        } catch (const lan::Error& error) { result.error = error.message; }
        catch (const std::exception& error) { result.error = lan::wide(error.what()); }
        done.set_value(std::move(result));
        if (!stop.stop_requested()) PostMessageW(dialog, gameCatalogReady, 0, 0);
    });
    return TRUE;
}
#endif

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
        if (current >= 0 && !paths.empty()) {
            const auto& target = app_->peers[current];
            const bool samePeer = !peer.deviceId.empty() ? target.deviceId == peer.deviceId :
                target.deviceId.empty() && target.address == peer.address && target.session == peer.session;
            if (samePeer) {
                app_->start_send(target, std::move(paths));
                *effect = DROPEFFECT_COPY;
            }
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
                    const auto name = peer.online || app->relay_online(peer) ? peer.name :
                        peer.name + (app->relayPeers.contains(peer.deviceId) && !app->relayStates.contains(peer.deviceId)
                            ? L" · 외부망" : L" · 꺼짐");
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
        case relaySettings: app->show_relay_server(window); return 0;
        case connectionTools: app->show_connection_tools(window); return 0;
        case wifiDirectToggle: app->toggle_wifi_direct(); return 0;
#ifdef FW3_REMOTE_CONTROL
        case manageGames: app->show_game_manager(window); return 0;
#endif
        case trayOpen: app->restore(); return 0;
        case androidUsb: case androidUsbVirtual: case androidWifiVirtual:
            app->connect_android_display(LOWORD(wp)); return 0;
        case androidWifiPair: app->show_android_pairing(); return 0;
#ifdef FW3_REMOTE_CONTROL
        case remoteStop: app->disconnect_remote(); return 0;
#endif
        case trayExit: app->request_exit(); return 0;
        case acceptFile:
        case declineFile:
            if (LOWORD(wp) == acceptFile) app->accept_pending();
            else if (app->pending) app->pending->reply(false);
            return 0;
        }
        break;
    case dispatch: app->drain(); return 0;
    case WM_COPYDATA: return app->cli_wifi_direct_notice(reinterpret_cast<const COPYDATASTRUCT*>(lp));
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
#ifdef FW3_REMOTE_CONTROL
    case WM_DISPLAYCHANGE:
        SetTimer(window, idleDisplayTimer, 200, nullptr);
        break;
#endif
    case WM_TIMER:
        if (wp == wifiDirectRetryTimer) { app->maybe_join_wifi_direct(); return 0; }
        if (wp == wifiDirectCliTimer) {
            if (app->wifiDirectCliProcess && WaitForSingleObject(app->wifiDirectCliProcess, 0) == WAIT_OBJECT_0) {
                app->clear_cli_wifi_direct();
                app->maybe_join_wifi_direct();
            }
            return 0;
        }
#ifdef FW3_REMOTE_CONTROL
        if (wp == idleDisplayTimer) {
            KillTimer(window, idleDisplayTimer);
            remote::park_remote_display();
            return 0;
        }
#endif
        if (wp == androidUsbTimer) { app->check_android_usb(); return 0; }
        if (wp == androidToolsTimer) { app->check_android_tools(); return 0; }
        if (wp == 713) { app->speed_tick(); return 0; }
        if (wp == 714) {
            KillTimer(window, 714);
            app->close_window();
            return 0;
        }
        break;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION:
        if (wp) app->request_exit();
        return 0;
    case WM_CLOSE:
        if (app->trayInstalled) {
            app->remember_window();
            ShowWindow(window, SW_HIDE);
        }
        else app->close_window();
        return 0;
    case WM_DESTROY: {
        app->localRelay.request_stop();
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

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int show) {
    const bool trayStart = std::wstring_view(commandLine) == L"--tray";
#ifdef FW3_REMOTE_CONTROL
    int arguments{};
    if (auto argv = CommandLineToArgvW(GetCommandLineW(), &arguments)) {
        struct Arguments { LPWSTR* data; ~Arguments() { LocalFree(data); } } release{argv};
        if (arguments == 3) {
            const std::wstring_view option = argv[1];
            if (option == L"--remote-admin-approve" || option == L"--remote-admin-revoke")
                return remote::set_managed_host_peer(lan::utf8(argv[2]), option == L"--remote-admin-approve") ? 0 : 1;
        }
        if (arguments >= 5 && std::wstring_view(argv[1]) == L"--remote-host-managed") {
            wchar_t* end{};
            const auto parent = std::wcstoul(argv[2], &end, 10);
            if (!parent || *end) return 2;
            (void)ui::enable_per_monitor_dpi();
            try { return remote::run_managed_host(parent, argv[3], {argv + 4, static_cast<size_t>(arguments - 4)}); }
            catch (...) { return 1; }
        }
        if (arguments >= 4 && arguments <= 6 && std::wstring_view(argv[1]) == L"--remote-view") {
            (void)ui::enable_per_monitor_dpi();
            try {
                const lan::Network network;
                auto view = remote::View::current;
                auto codec = remote::Codec::hevc;
                auto address = std::wstring(argv[2]);
                auto caption = address;
                auto host = lan::utf8(argv[3]);
                std::string game;
                const auto theme = ui::system_theme();
                for (int i = 4; i < arguments; ++i) {
                    const std::wstring_view option = argv[i];
                    if (option == L"--extend") view = remote::View::extended;
                    else if (option == L"--h264") codec = remote::Codec::h264;
                    else if (option == L"--game" && i == 4 && arguments == 6) {
                        view = remote::View::game;
                        codec = remote::Codec::h264;
                        game = lan::utf8(argv[++i]);
                    }
                    else if (option == L"--choose-game" && i == 4 && arguments == 5) {
                        GamePicker picker{ui::DialogAppearance(theme), lan::data_folder(), address, host};
                        if (DialogBoxParamW(instance, MAKEINTRESOURCEW(113), nullptr, game_picker_proc,
                                           reinterpret_cast<LPARAM>(&picker)) != IDOK || !picker.selected) return 0;
                        view = remote::View::game;
                        codec = remote::Codec::h264;
                        address = std::move(picker.address);
                        host = std::move(picker.key);
                        caption = std::move(picker.selected->title);
                        game = std::move(picker.selected->id);
                    }
                    else return 2;
                }
                remote::Viewer viewer(nullptr, std::move(caption), std::move(address), std::move(host),
                                      lan::data_folder(), view, theme, codec, false, std::move(game));
                MSG message{};
                while (viewer.open()) {
                    const auto result = GetMessageW(&message, nullptr, 0, 0);
                    if (result <= 0) return result == 0 ? static_cast<int>(message.wParam) : 1;
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                return viewer.failed() ? 1 : 0;
            } catch (const lan::Error& error) { MessageBoxW(nullptr, error.message.c_str(), title, MB_ICONERROR); }
            catch (const std::exception& error) { MessageBoxW(nullptr, lan::wide(error.what()).c_str(), title, MB_ICONERROR); }
            return 1;
        }
    }
#endif
    const HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\FW3TransferWindow");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (const HWND existing = trayStart ? nullptr : FindWindowW(className, nullptr)) {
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
        app.populate_peers({});
        app.add_tray();
        const auto restored = ui::restore_window_placement(window, app.data.c_str(), trayStart ? SW_SHOWNORMAL : show);
        if (trayStart && app.trayInstalled) app.deferredWindowShow = restored;
        else ShowWindow(window, restored);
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
