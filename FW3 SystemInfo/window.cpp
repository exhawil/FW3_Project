#include "Fw3Ui.hpp"
#include "inventory.hpp"
#include "network_map.hpp"
#include "wifi.hpp"
#include "program_ui.hpp"
#include "service_advice.hpp"

#include <shellapi.h>
#include <algorithm>
#include <array>
#include <exception>
#include <functional>
#include <memory>
#include <map>
#include <span>
#include <thread>

namespace {

using namespace sysinfo;
namespace ui = fw3::ui;

constexpr wchar_t settings_key[] = L"FW3 SystemInfo";
constexpr UINT ready_message = WM_APP + 1;
constexpr UINT selection_message = WM_APP + 2;
constexpr UINT batch_progress_message = WM_APP + 3;
constexpr UINT uninstall_wait_message = WM_APP + 4;
constexpr UINT install_wait_message = WM_APP + 5;
constexpr UINT network_progress_message = WM_APP + 6;
constexpr UINT_PTR startup_search_timer = 321;
constexpr int icon_resource = 101, editor_resource = 102, task_editor_resource = 103;
constexpr int service_editor_resource = 104;
constexpr int file_association_icon = 108, start_menu_icon = 109, storage_icon = 110, app_paths_icon = 111, shell_icon = 112;
constexpr int task_cleanup_icon = 113;
constexpr int edit_label = 1001, edit_field = 1002, enabled_field = 1003, service_mode_field = 1004;
constexpr int date_column = 7;
enum Command { view_button = 1010, edit_button, delete_button, restore_button, refresh_button, settings_button, stop_button,
               run_view, service_view, folder_view, task_view, stopped_view, deleted_view, backup_view, program_view,
               light_theme, dark_theme, task_target, task_state, service_mode, service_command, history_button,
               install_button, uninstall_button, program_scan_button, program_force_button,
               program_batch_button = program_force_button + 2, hide_button, hidden_view, program_detail_button,
               program_trace_button, system_cleanup_view, cleanup_grid, all_services_button, service_source_button, benchmark_view,
               file_audit_button, target_filter_button, target_all, target_missing, target_unknown,
               startup_audit_button, startup_capture, startup_compare, startup_search_edit, startup_search_focus,
               service_links_button, file_audit_selected, file_audit_listing, file_reveal, startup_registration,
               network_view, network_range_button, network_name_button, network_detail_button, wifi_view };
enum class SearchMode { basic, detailed, forced };

constexpr wchar_t system_cleanup_title[] = L"시스템 정리";
constexpr wchar_t network_title[] = L"내부망 네트워크 맵";
constexpr int cleanup_icon_dip = 256;

struct CleanupTool {
    const wchar_t* title;
    int icon;
    void (*open)(HWND, ui::Theme);
};

constexpr CleanupTool cleanup_tools[]{
    {L"파일 연결 정리", file_association_icon, show_association_cleanup},
    {L"App Paths 정리", app_paths_icon, show_app_paths_cleanup},
    {L"탐색기 셸 확장 진단", shell_icon, show_shell_extension_diagnostics},
    {L"끊어진 예약 작업 진단", task_cleanup_icon, show_task_cleanup},
    {L"시작 메뉴 바로가기 정리", start_menu_icon, show_start_menu_cleanup},
    {L"프로그램 잔여물 정리", icon_resource, show_residue_cleanup},
    {L"저장 공간 정리", storage_icon, show_storage_cleanup},
};

struct Response {
    Inventory inventory;
    std::vector<Change> backups;
    ProgramList programs;
    std::optional<ProgramScan> program_scan;
    std::optional<ProgramForcePlan> program_force;
    std::optional<ProgramForcePlan> awaiting_uninstall;
    std::vector<ProgramScanSummary> batch_results;
    std::optional<std::vector<HiddenItem>> hidden_items;
    std::optional<wifi::Snapshot> wireless;
    std::optional<network::ScanResults> network_results;
    size_t network_ports_saved = 0;
    bool visibility_only = false;
    bool scan_requested = false;
    bool refresh_programs = false;
    bool show_result = false;
    bool return_to_list = false;
    Text message;
    Text error;
};

struct App {
    HWND window{}, list{}, detail{}, status{}, view{}, edit{}, stop{}, remove{}, restore{}, refresh{}, settings{};
    HWND history_menu{}, hide{};
    HWND install{}, uninstall{}, program_scan{}, program_force{}, program_batch{}, program_detail{}, program_trace{};
    HWND cleanup{};
    HWND all_services{}, service_source{}, service_links{};
    HWND file_audit{}, target_filter{}, startup_audit{}, startup_search{};
    HWND network_range{}, network_name{}, network_detail{};
    std::unique_ptr<std::remove_pointer_t<HIMAGELIST>, decltype(&ImageList_Destroy)> cleanup_images{nullptr, ImageList_Destroy};
    ui::Context ui;
    ui::ToolbarLayout toolbar;
    ui::DetailImages rows;
    ui::ReportSort sort;
    ui::ReportSort history_sort{date_column, false};
    ui::ReportSort program_sort;
    ui::ReportSort network_sort{0, true};
    int column_widths[8]{190, 118, 126, 132, 92, 64, 350, 168};
    int program_widths[8]{220, 146, 101, 114, 92, 104, 300, 104};
    wifi::Snapshot wireless;
    RECT spectrum{};
    int wifi_widths[8]{190,90,268,116,110,320,180,165};
    ui::ReportSort wifi_sort{4,false};
    int network_widths[8]{117, 126, 160, 145, 76, 136, 205};
    int service_impact_width = 100;
    ui::Theme theme = ui::Theme::light;
    std::array<std::optional<Inventory>, task_view - run_view + 1> startup_inventories;
    std::vector<Change> backups;
    std::vector<Text> history_warnings;
    ProgramList programs;
    network::Profile network_profile;
    network::ScanResults network_results;
    std::vector<HiddenItem> hidden_items;
    std::vector<Text> visibility_warnings;
    std::map<Text, ProgramScanSummary> measured;
    std::vector<size_t> visible;
    std::vector<Text> row_ids;
    std::unique_ptr<Response> completed;
    std::jthread worker;
    int page = run_view;
    int inventory_page = run_view;
    int rendered_page = 0;
    unsigned collapsed_groups[backup_view - run_view + 1]{};
    unsigned hidden_collapsed = 0;
    bool closing = false;
    bool batch_running = false;
    bool trace_running = false;
    SearchMode active_search = SearchMode::basic;
    bool updating = false;
    bool selection_pending = false;
    bool show_all_services = false;
    std::optional<Health> target_health_filter;
    Text startup_query;
    LONG detail_height = -1;
    Text detail_text;
};

void post_response(App& app, HWND window, std::unique_ptr<Response> result) {
    app.completed = std::move(result);
    while (!PostMessageW(window, ready_message, 0, 0)) {
        if (GetLastError() != ERROR_NOT_ENOUGH_QUOTA || !IsWindow(window)) break;
        Sleep(1);
    }
}

constexpr const wchar_t* titles[] = {L"Run", L"서비스", L"시작프로그램 폴더", L"예약 작업",
                                    L"정지 항목", L"삭제 항목", L"백업 기록", L"프로그램 설치/제거"};
constexpr const wchar_t* columns[] = {L"이름", L"출처", L"시작 조건", L"상태", L"대상 누락", L"PID",
                                     L"명령 / 백업 ID", L"작업 날짜"};
constexpr const wchar_t* program_columns[] = {L"이름", L"게시자", L"버전", L"설치 날짜", L"범위",
                                             L"등록 용량", L"설치 위치", L"스캔 용량"};
constexpr const wchar_t* wifi_columns[]{L"SSID",L"대역",L"사용 채널 [중심] · 빨강은 겹침",L"대역폭 (MHz)",L"신호",L"겹침 · 상대 AP / 공유 폭 (비율)",L"AP 제조사",L"BSSID"};
constexpr const wchar_t* network_columns[] = {L"IP", L"장비 종류", L"제조사", L"MAC 주소", L"연결 방식", L"이름", L"열린 포트"};

bool in_history(const App& app) { return (app.page >= stopped_view && app.page <= backup_view) || app.page == hidden_view; }
bool startup_page(int page) { return page >= run_view && page <= task_view; }

std::span<const Source> startup_sources(int page) {
    static constexpr Source run[]{Source::run_user, Source::once_user, Source::run_machine,
                                  Source::once_machine, Source::run_machine32, Source::once_machine32};
    static constexpr Source services[]{Source::service};
    static constexpr Source folders[]{Source::startup_user, Source::startup_common};
    static constexpr Source tasks[]{Source::task};
    switch (page) {
    case run_view: return run;
    case service_view: return services;
    case folder_view: return folders;
    case task_view: return tasks;
    default: return {};
    }
}

const Inventory& startup_inventory(const App& app) {
    static const Inventory empty;
    if (!startup_page(app.page)) return empty;
    const auto& inventory = app.startup_inventories[app.page - run_view];
    return inventory ? *inventory : empty;
}

void invalidate_startup_inventories(App& app) {
    for (int page = run_view; page <= task_view; ++page)
        if (page != app.page) app.startup_inventories[page - run_view].reset();
}

ui::ReportSort& sort_for(App& app) {
    if (app.page == wifi_view) return app.wifi_sort;
    if (app.page == network_view) return app.network_sort;
    if (app.page == program_view) return app.program_sort;
    return in_history(app) ? app.history_sort : app.sort;
}
bool busy(const App& app) { return app.worker.joinable(); }

const std::vector<Text>& warnings_of(const App& app) {
    if (app.page == hidden_view) return app.visibility_warnings;
    if (app.page == program_view) return app.programs.warnings;
    return in_history(app) ? app.history_warnings : startup_inventory(app).warnings;
}

Text source_label(Source source) {
    switch (source) {
    case Source::run_user: return L"사용자 Run";
    case Source::once_user: return L"사용자 RunOnce";
    case Source::run_machine: return L"컴퓨터 Run";
    case Source::once_machine: return L"컴퓨터 RunOnce";
    case Source::run_machine32: return L"32비트 Run";
    case Source::once_machine32: return L"32비트 RunOnce";
    case Source::startup_user: return L"사용자 시작 폴더";
    case Source::startup_common: return L"공용 시작 폴더";
    case Source::service: return L"서비스";
    case Source::task: return L"예약 작업";
    }
    return {};
}

Text health_label(Health health) {
    if (health == Health::missing) return L"누락";
    if (health == Health::present) return L"파일 있음";
    return L"판정 보류";
}

Text local_state(View value) {
    constexpr std::pair<View, View> labels[] = {
        {L"enabled", L"사용"}, {L"disabled", L"사용 안 함"}, {L"registered", L"등록됨"},
        {L"running", L"실행 중"}, {L"stopped", L"중지됨"}, {L"starting", L"시작 중"},
        {L"stopping", L"중지 중"}, {L"paused", L"일시 중지"}, {L"resuming", L"다시 시작 중"},
        {L"pausing", L"일시 중지 중"}, {L"startup trigger disabled", L"시작 조건 꺼짐"},
        {L"one-time", L"한 번 실행"}, {L"unreadable", L"읽기 실패"}, {L"unknown", L"알 수 없음"},
        {L"logon", L"로그온"}, {L"logon once", L"로그온 한 번"}, {L"boot", L"부팅"},
        {L"boot + logon", L"부팅 및 로그온"}, {L"automatic", L"자동"},
        {L"automatic (delayed)", L"자동 (지연)"}, {L"delayed", L"자동 (지연)"}, {L"manual", L"수동"},
        {L"unregistered", L"등록 없음"}, {L"startup condition changed", L"시작 조건 변경됨"},
        {L"edit-command", L"명령 수정"}, {L"edit-target", L"바로가기 수정"},
        {L"task-cleanup", L"누락 예약 작업 비활성화"},
        {L"edit-enabled", L"사용 상태 수정"}, {L"edit-start", L"시작 유형 변경"}, {L"delete", L"삭제"}, {L"stop", L"정지"}
    };
    for (const auto& [key, label] : labels)
        if (key == value) return Text(label);
    if (const auto separator = value.find(L" / "); separator != View::npos)
        return local_state(value.substr(0, separator)) + L" / " + local_state(value.substr(separator + 3));
    return Text(value);
}

int selected(const App& app) {
    const int focus = ListView_GetNextItem(app.list, -1, LVNI_FOCUSED);
    if (focus >= 0 && ListView_GetItemState(app.list, focus, LVIS_SELECTED)) return focus;
    return ListView_GetNextItem(app.list, -1, LVNI_SELECTED);
}

int single_selection(const App& app) {
    return ListView_GetSelectedCount(app.list) == 1 ? selected(app) : -1;
}

const Entry* entry_at(const App& app, int row) {
    if (!startup_page(app.page) || row < 0 || static_cast<size_t>(row) >= app.visible.size()) return nullptr;
    const auto index = app.visible[row];
    const auto& entries = startup_inventory(app).entries;
    return index < entries.size() ? &entries[index] : nullptr;
}

const Program* program_at(const App& app, int row) {
    if (app.page != program_view || row < 0 || static_cast<size_t>(row) >= app.visible.size()) return nullptr;
    const auto index = app.visible[row];
    return index < app.programs.entries.size() ? &app.programs.entries[index] : nullptr;
}

Text program_date(View raw) {
    if (raw.size() == 8 && raw.find_first_not_of(L"0123456789") == View::npos)
        return Text(raw.substr(0, 4)) + L"-" + Text(raw.substr(4, 2)) + L"-" + Text(raw.substr(6));
    return Text(raw);
}

const wchar_t* program_scope_label(ProgramScope scope) {
    switch (scope) {
    case ProgramScope::user: return L"사용자";
    case ProgramScope::machine32: return L"컴퓨터 32비트";
    case ProgramScope::machine64: return L"컴퓨터 64비트";
    }
    return L"";
}

std::optional<ULONGLONG> measured_bytes(const App& app, const Program& program) {
    const auto match = app.measured.find(program_id(program));
    return match == app.measured.end() || !match->second.error.empty() ? std::nullopt : std::optional(match->second.bytes);
}

const Change* backup_at(const App& app, int row) {
    if (!in_history(app) || app.page == hidden_view || row < 0 || static_cast<size_t>(row) >= app.visible.size()) return nullptr;
    const auto index = app.visible[row];
    return index < app.backups.size() ? &app.backups[index] : nullptr;
}

const HiddenItem* hidden_at(const App& app, int row) {
    if (app.page != hidden_view || row < 0 || static_cast<size_t>(row) >= app.visible.size()) return nullptr;
    const auto index = app.visible[row];
    return index < app.hidden_items.size() ? &app.hidden_items[index] : nullptr;
}

Text hidden_source(View id) {
    if (is_program_id(id)) return L"프로그램 설치/제거";
    try { return source_label(parse_id(id).source); }
    catch (const Failure&) { return L"기타"; }
}

bool can_edit(const Entry& entry) {
    if (entry.id.source == Source::task || entry.id.source == Source::service) return true;
    if (!entry.target_editable) return false;
    if (entry.id.source == Source::startup_user || entry.id.source == Source::startup_common)
        return entry.state != L"unreadable" && equal(fs::path(entry.id.name).extension().wstring(), L".lnk");
    return true;
}

Text displayed_pids(const Entry& entry) {
    if (entry.pid) return number(entry.pid);
    Text value;
    for (const auto pid : entry.matching_processes) {
        if (!value.empty()) value += L", ";
        value += number(pid);
    }
    return value;
}

Text cell(const App& app, int row, int column) {
    if (app.page == wifi_view) return app.wireless.items[app.visible[row]].cell(column);
    if (app.page == network_view) {
        const auto& device = app.network_results.devices[app.visible[row]];
        switch (column) {
        case 0: return network::address_text(device.address);
        case 1: return Text(network::kind_label(network::device_kind(device), true));
        case 2: return device.vendor.empty() ? L"미확인" : device.vendor;
        case 3: return device.mac;
        case 4: return Text(network::link_label(device.link, true));
        case 5: return app.network_profile.name(device);
        case 6: {
            if (!device.ports && !device.udp_ports) return L"미스캔";
            Text value;
            if (device.ports) value = L"TCP " + (device.ports->empty() ? L"없음" : network::port_text(*device.ports));
            if (device.udp_ports) {
                if (!value.empty()) value += L" · ";
                value += L"UDP " + (device.udp_ports->empty() ? L"응답 없음" : network::port_text(*device.udp_ports));
            }
            return value;
        }
        default: return {};
        }
    }
    if (const auto* program = program_at(app,row)) {
        switch (column) {
        case 0: return program->traced ? L"[설치 추적] " + program->name : program->name;
        case 1: return program->publisher;
        case 2: return program->version;
        case 3: return program_date(program->install_date);
        case 4: return program_scope_label(program->scope);
        case 5: return display_bytes(program->estimated_bytes);
        case 6: return program->location;
        case 7: return display_bytes(measured_bytes(app,*program));
        }
    } else if (const auto* hidden = hidden_at(app, row)) {
        switch (column) {
        case 0: return hidden->name;
        case 1: return hidden_source(hidden->id);
        case 3: return L"숨겨짐";
        case 6: return hidden->id;
        case date_column: return format_timestamp(hidden->timestamp, true);
        }
    } else if (const auto* entry = entry_at(app, row)) {
        switch (column) {
        case 0: return entry->title;
        case 1: return source_label(entry->id.source);
        case 2: return local_state(entry->trigger);
        case 3: return local_state(entry->state) + (entry->differs ? L" · 상태 다름" : L"");
        case 4: return health_label(entry->target.health);
        case 5: return displayed_pids(*entry);
        case 6: return entry->command;
        case date_column:
            if (entry->service_details) return Text(service_impact_label(entry->service_details->advice.impact));
            break;
        }
    } else if (const auto* change = backup_at(app, row)) {
        switch (column) {
        case 0: return change->id.name;
        case 1: return source_label(change->id.source);
        case 2: return local_state(action_name(change->action));
        case 3:
            if (change->restored) return L"복원됨";
            if (change->review == Review::differs) return L"상태 다름";
            if (change->review == Review::unavailable) return L"확인 불가";
            if (change->review == Review::superseded) return L"후속 작업 있음";
            return L"저장됨";
        case 6: return change->token;
        case date_column: return format_timestamp(change->timestamp, true);
        }
    }
    return {};
}

bool active_backup(const Change* change) {
    return change && !change->restored &&
        !(change->id.source == Source::task && change->token.starts_with(L"u-"));
}

void enable_commands(App& app) {
    const int row = selected(app);
    const bool single = ListView_GetSelectedCount(app.list) == 1;
    const auto* entry = entry_at(app, single ? row : -1);
    const auto* backup = backup_at(app, single ? row : -1);
    const auto* program = program_at(app, single ? row : -1);
    const bool available = !busy(app);
    const bool network_page = app.page == network_view;
    bool can_remove = entry_at(app, row) != nullptr;
    if (app.page == stopped_view) {
        for (int item = -1; (item = ListView_GetNextItem(app.list, item, LVNI_SELECTED)) >= 0;) {
            if (active_backup(backup_at(app, item))) {
                can_remove = true;
                break;
            }
        }
    }
    ui::set_tool_button_enabled(app.view, available);
    ui::set_tool_button_enabled(app.refresh, available ||
        (network_page && !app.worker.get_stop_token().stop_requested()));
    ui::set_tool_button_enabled(app.network_range, available && network_page);
    ui::set_tool_button_enabled(app.network_name, available && network_page && single);
    ui::set_tool_button_enabled(app.network_detail, available && network_page && row >= 0);
    ui::set_tool_button_enabled(app.history_menu, available);
    ui::set_tool_button_enabled(app.all_services, available && app.page == service_view);
    ui::set_tool_button_enabled(app.service_source, available && entry && entry->service_details &&
                                 !entry->service_details->advice.source.empty());
    ui::set_tool_button_enabled(app.service_links, available && entry && app.page == service_view);
    ui::set_tool_button_enabled(app.file_audit, available && startup_page(app.page) && !app.visible.empty());
    ui::set_tool_button_enabled(app.target_filter, available && startup_page(app.page));
    ui::set_tool_button_enabled(app.startup_audit, available && startup_page(app.page));
    ui::set_tool_button_enabled(app.edit, available && entry && can_edit(*entry));
    ui::set_tool_button_enabled(app.stop, available && entry &&
        (entry->id.source != Source::task || entry->state != L"disabled") &&
        (entry->id.source != Source::service || entry->trigger != L"disabled"));
    ui::set_tool_button_enabled(app.remove, available && can_remove);
    ui::set_tool_button_enabled(app.restore, available && active_backup(backup));
    ui::set_tool_button_enabled(app.hide, available && row >= 0 && !network_page && app.page != wifi_view && (!in_history(app) || app.page == hidden_view));
    ui::set_tool_button_enabled(app.install, available && app.page == program_view);
    ui::set_tool_button_enabled(app.uninstall, available && program && program->removable);
    ui::set_tool_button_enabled(app.program_scan, available && program);
    const bool can_cancel = busy(app) && !app.worker.get_stop_token().stop_requested();
    ui::set_tool_button_enabled(app.program_force, (available && program) ||
        (app.active_search == SearchMode::forced && can_cancel));
    ui::set_tool_button_enabled(app.program_detail, (available && program) ||
        (app.active_search == SearchMode::detailed && can_cancel));
    ui::set_tool_button_enabled(app.program_trace, (available && app.page == program_view) || (app.trace_running && can_cancel));
    ui::set_tool_button_enabled(app.program_batch, app.batch_running ? !app.worker.get_stop_token().stop_requested() :
        available && app.page == program_view && !app.visible.empty());
}

void layout_content(App& app, bool resized);
bool create_cleanup_grid(App& app);

Text service_control_status(const Entry& entry, const ServiceDetails& data) {
    Text text;
    if (entry.state == L"stopped") text = L"이미 중지됨";
    else text = data.accepts_stop ? L"중지 요청 수락" : L"현재 중지 요청을 받지 않음";
    if (data.active_dependents && (data.dependent_count_complete || *data.active_dependents > 0)) {
        text += L"   ·   활성 직접 종속 서비스 " + number(*data.active_dependents) + L"개";
        if (!data.dependent_count_complete) text += L" 이상";
    } else text += L"   ·   활성 직접 종속 서비스 확인 불가";
    return text;
}

void show_details(App& app) {
    Text text;
    const int row = selected(app);
    if (app.page == wifi_view) {
        if (row>=0 && static_cast<size_t>(row)<app.visible.size())
            text=app.wireless.details(app.visible[row]);
        InvalidateRect(app.window,&app.spectrum,FALSE);
    } else if (app.page == network_view) {
        if (row >= 0) {
            const auto& device = app.network_results.devices[app.visible[row]];
            if (!device.hostname.empty()) text = L"호스트 이름   " + device.hostname;
            if (device.tcp_checked_at || device.udp_checked_at) {
                if (!text.empty()) text += L"\r\n";
                text += L"포트 확인 시각";
                if (device.tcp_checked_at) text += L"   TCP " + format_timestamp(device.tcp_checked_at, true);
                if (device.udp_checked_at) text += L"   UDP " + format_timestamp(device.udp_checked_at, true);
            }
        }
    } else if (const auto* program = program_at(app,row)) {
        const auto id = program_id(*program);
        text = L"프로그램 ID   " + id + L"\r\n제거 등록   " + program_registry_path(*program);
        if (program->traced) text += L"\r\n설치 추적   기록 저장됨";
        if (program->msi) text += L"\r\n설치 형식   Windows Installer (MSI)";
        if (!program->uninstall.empty()) text += L"\r\n제거 명령   " + program->uninstall;
        if (const auto found = app.measured.find(id); found != app.measured.end()) {
            const auto& result = found->second;
            if (!result.error.empty()) text += L"\r\n스캔 실패   " + result.error;
            else {
                text += L"\r\n확인된 용량   " + display_bytes(result.bytes) + L"   ·   파일 " +
                    std::to_wstring(result.files) + L"개   ·   레지스트리 " + std::to_wstring(result.registry) + L"개";
                if (!result.warnings.empty()) text += L"\r\n스캔 참고   " + result.warnings.front();
            }
        }
    } else if (const auto* hidden = hidden_at(app, row)) {
        text = L"항목 ID   " + hidden->id + L"\r\n숨긴 날짜   " + format_timestamp(hidden->timestamp, true);
    } else if (const auto* entry = entry_at(app, row)) {
        text = L"항목 ID   " + id_text(entry->id);
        if (!entry->target.path.empty()) text += L"\r\n대상 파일   " + entry->target.path;
        if (!entry->command.empty()) text += L"\r\n명령   " + entry->command;
        if (!entry->matching_processes.empty() && !entry->pid)
            text += L"\r\n동일 실행 파일 PID   " + displayed_pids(*entry);
        if (entry->differs) text += L"\r\nSystemInfo에 저장된 상태와 다릅니다. 해당 백업 기록에서 비교할 수 있습니다.";
        if (entry->service_details) {
            const auto& data = *entry->service_details;
            text += L"\r\n중지 영향   " + Text(service_impact_label(data.advice.impact)) + L" · " + Text(data.advice.note);
            if (!data.description.empty()) text += L"\r\n등록 설명   " + data.description;
            text += L"\r\nSCM 상태   " + service_control_status(*entry, data);
            if (!data.advice.source.empty()) text += L"\r\n근거   공식 문서 · 출처 열기";
            else if (data.advice.reviewed) text += L"\r\n근거   로컬에 등록된 설명";
        }
    } else if (const auto* backup = backup_at(app, row)) {
        text = L"백업 ID   " + backup->token + L"\r\n항목 ID   " + id_text(backup->id) +
               L"\r\n작업   " + local_state(action_name(backup->action)) +
               L"    " + format_timestamp(backup->timestamp, true);
        if (!backup->previous.empty()) text += L"\r\n변경 전   " + local_state(backup->previous);
        if (!backup->expected.empty()) text += L"\r\n기록된 상태   " + local_state(backup->expected);
        if (backup->review == Review::matches || backup->review == Review::differs)
            text += L"\r\n현재 상태   " + local_state(backup->observed);
    } else {
        for (const auto& warning : warnings_of(app)) {
            if (!text.empty()) text += L"\r\n";
            text += warning;
        }
        if (text.empty() && ((in_history(app) && app.backups.empty()) ||
                             (app.page == program_view && app.programs.entries.empty())))
            text = L"표시할 항목이 없습니다.";
    }
    if (text != app.detail_text) {
        app.detail_text = std::move(text);
        SetWindowTextW(app.detail, app.detail_text.c_str());
        layout_content(app, false);
    }
    enable_commands(app);
}

int section(const App& app, const Entry& entry) {
    if (app.page == run_view) return static_cast<int>(entry.id.source) / 2;
    if (app.page == service_view) return static_cast<int>(entry.service_group);
    return 0;
}

constexpr const wchar_t* source_sections[] = {L"사용자 Run", L"컴퓨터 Run", L"32비트 Run",
    L"사용자 시작 폴더", L"공용 시작 폴더", L"서비스", L"예약 작업", L"프로그램 설치/제거", L"기타"};
constexpr const wchar_t* service_sections[] = {L"OS 서비스", L"MS 서비스", L"기타 서비스"};

std::span<const wchar_t* const> section_titles(int page) {
    switch (page) {
    case run_view: return std::span(source_sections).first<3>();
    case service_view: return service_sections;
    case stopped_view: case deleted_view: case backup_view: return std::span(source_sections).first<7>();
    case hidden_view: return source_sections;
    default: return {};
    }
}

int history_section(Source source);

int hidden_section(View id) {
    if (is_program_id(id)) return 7;
    try { return history_section(parse_id(id).source); }
    catch (const Failure&) { return 8; }
}

unsigned& collapsed_for(App& app, int page) {
    return page == hidden_view ? app.hidden_collapsed : app.collapsed_groups[page - run_view];
}

bool hidden_id(const App& app, View id) {
    return std::ranges::any_of(app.hidden_items, [&](const HiddenItem& item) { return equal(item.id, id); });
}

bool matches_startup_query(const Entry& entry, View query) {
    if (query.empty()) return true;
    const auto contains = [&](View text) {
        return text.size() >= query.size() &&
            FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE, text.data(),
                            static_cast<int>(text.size()), query.data(), static_cast<int>(query.size()),
                            nullptr, nullptr, nullptr, 0) >= 0;
    };
    return contains(entry.title) || contains(entry.id.name) || contains(entry.command) ||
        contains(entry.target.path) || contains(entry.trigger) || contains(entry.state);
}

int history_section(Source source) {
    switch (source) {
    case Source::run_user: case Source::once_user: return 0;
    case Source::run_machine: case Source::once_machine: return 1;
    case Source::run_machine32: case Source::once_machine32: return 2;
    case Source::startup_user: return 3;
    case Source::startup_common: return 4;
    case Source::service: return 5;
    case Source::task: return 6;
    }
    return 0;
}

void show_columns(App& app);

struct ListPosition {
    std::vector<Text> ids;
    std::vector<int> selection;
    int focus = -1, anchor = -1, top = -1;
    LONG top_y = 0;
    int horizontal = 0;
    bool focus_visible = false;
};

bool row_in_view(HWND list, int row, LONG top, LONG bottom, RECT& rect) {
    return row >= 0 && ListView_GetItemRect(list, row, &rect, LVIR_BOUNDS) &&
        rect.bottom > top && rect.top < bottom;
}

ListPosition save_list_position(App& app) {
    ListPosition position;
    position.ids = std::move(app.row_ids);
    if (position.ids.empty()) return position;
    position.focus = ListView_GetNextItem(app.list, -1, LVNI_FOCUSED);
    position.anchor = ListView_GetSelectionMark(app.list);
    position.horizontal = GetScrollPos(app.list, SB_HORZ);
    for (int row = -1; (row = ListView_GetNextItem(app.list, row, LVNI_SELECTED)) >= 0;)
        position.selection.push_back(row);

    RECT client{}, header{}, item{};
    GetClientRect(app.list, &client);
    GetWindowRect(ListView_GetHeader(app.list), &header);
    const LONG top = header.bottom - header.top;
    position.focus_visible = row_in_view(app.list, position.focus, top, client.bottom, item);
    // Group view does not provide a usable top index on all versions of the common control.
    int row = ListView_IsGroupViewEnabled(app.list) ? 0 : ListView_GetTopIndex(app.list);
    for (; row >= 0 && row < static_cast<int>(position.ids.size()); ++row) {
        if (!row_in_view(app.list, row, top, client.bottom, item)) continue;
        position.top = row;
        position.top_y = item.top;
        break;
    }
    return position;
}

void restore_list_position(App& app, const ListPosition& position) {
    if (position.ids.empty() || app.row_ids.empty()) return;
    std::map<View, int, OrdinalLess> rows;
    for (int row = 0; row < static_cast<int>(app.row_ids.size()); ++row)
        rows.emplace(app.row_ids[row], row);
    const auto find = [&](int old) {
        if (old < 0 || old >= static_cast<int>(position.ids.size())) return -1;
        const auto it = rows.find(position.ids[old]);
        return it == rows.end() ? -1 : it->second;
    };
    const auto expanded = [&](int row) {
        if (row < 0 || !ListView_IsGroupViewEnabled(app.list)) return row >= 0;
        LVITEMW item{};
        item.mask = LVIF_GROUPID;
        item.iItem = row;
        return ListView_GetItem(app.list, &item) &&
            !(ListView_GetGroupState(app.list, item.iGroupId, LVGS_COLLAPSED) & LVGS_COLLAPSED);
    };
    const auto neighbor = [&](int old) {
        if (old < 0) return -1;
        const int count = static_cast<int>(position.ids.size());
        for (int distance = 0; distance < count; ++distance) {
            const int below = find(old + distance);
            if (expanded(below)) return below;
            if (distance) {
                const int above = find(old - distance);
                if (expanded(above)) return above;
            }
        }
        const int last = static_cast<int>(app.row_ids.size()) - 1;
        const int fallback = std::min(old, last);
        for (int row = fallback; row <= last; ++row)
            if (expanded(row)) return row;
        for (int row = fallback - 1; row >= 0; --row)
            if (expanded(row)) return row;
        return -1;
    };

    bool restored_selection = false;
    for (int old : position.selection) {
        if (const int row = find(old); row >= 0) {
            ListView_SetItemState(app.list, row, LVIS_SELECTED, LVIS_SELECTED);
            restored_selection = true;
        }
    }
    const int old_focus = position.focus >= 0 || position.selection.empty() ? position.focus : position.selection.front();
    int focus = find(old_focus);
    if (focus < 0) focus = neighbor(old_focus);
    if (focus >= 0) {
        ListView_SetItemState(app.list, focus, LVIS_FOCUSED, LVIS_FOCUSED);
        if (!restored_selection && !position.selection.empty())
            ListView_SetItemState(app.list, focus, LVIS_SELECTED, LVIS_SELECTED);
    }
    const int anchor = find(position.anchor);
    ListView_SetSelectionMark(app.list, anchor >= 0 ? anchor : focus);

    if (const int top = neighbor(position.top); top >= 0) {
        RECT item{};
        ListView_EnsureVisible(app.list, top, FALSE);
        if (ListView_GetItemRect(app.list, top, &item, LVIR_BOUNDS))
            ListView_Scroll(app.list, 0, item.top - position.top_y);
    }
    if (focus >= 0 && position.focus_visible) ListView_EnsureVisible(app.list, focus, TRUE);
    const int scroll = position.horizontal - GetScrollPos(app.list, SB_HORZ);
    if (scroll) ListView_Scroll(app.list, scroll, 0);
}

void fill_list(App& app) {
    const bool saved = in_history(app);
    const bool hidden = app.page == hidden_view;
    const bool installed = app.page == program_view;
    const bool network_page = app.page == network_view;
    const auto current_sections = section_titles(app.page);
    const auto previous_sections = section_titles(app.rendered_page);
    const bool changing_page = app.rendered_page != app.page;
    const auto position = changing_page ? ListPosition{} : save_list_position(app);
    if (!previous_sections.empty()) {
        unsigned& collapsed = collapsed_for(app, app.rendered_page);
        for (int id = 1; id <= static_cast<int>(previous_sections.size()); ++id) {
            if (!ListView_HasGroup(app.list, id)) continue;
            const unsigned bit = 1u << (id - 1);
            if (ListView_GetGroupState(app.list, id, LVGS_COLLAPSED) & LVGS_COLLAPSED) collapsed |= bit;
            else collapsed &= ~bit;
        }
    }
    app.rendered_page = app.page;
    app.updating = true;
    SendMessageW(app.list, WM_SETREDRAW, FALSE, 0);
    ListView_EnableGroupView(app.list, FALSE);
    ListView_DeleteAllItems(app.list);
    ListView_RemoveAllGroups(app.list);
    app.visible.clear();
    app.row_ids.clear();
    if (changing_page) show_columns(app);
    const auto& startup = startup_inventory(app).entries;
    const size_t count = app.page == wifi_view ? app.wireless.items.size() : network_page ? app.network_results.devices.size() : installed ? app.programs.entries.size() : hidden ? app.hidden_items.size() :
        saved ? app.backups.size() : startup.size();
    for (size_t i = 0; i < count; ++i) {
        if (startup_page(app.page) && app.target_health_filter && startup[i].target.health != *app.target_health_filter)
            continue;
        if (startup_page(app.page) && !matches_startup_query(startup[i], app.startup_query)) continue;
        if (app.page == wifi_view || network_page || saved || (installed ? app.hidden_items.empty() || !hidden_id(app, program_id(app.programs.entries[i])) :
            app.hidden_items.empty() || !hidden_id(app, id_text(startup[i].id))))
            app.visible.push_back(i);
    }

    struct SortKey { size_t index; int group; Text text; std::optional<ULONGLONG> numeric; };
    std::vector<SortKey> keys;
    keys.reserve(app.visible.size());
    const auto& sort = sort_for(app);
    const int column = sort.column;
    for (int row = 0; row < static_cast<int>(app.visible.size()); ++row) {
        const auto* entry = entry_at(app, row);
        const auto* program = program_at(app, row);
        std::optional<ULONGLONG> numeric;
        const bool by_date = saved && column == date_column;
        if (app.page == wifi_view) {
            const auto& item=app.wireless.items[app.visible[row]];
            const auto& r=item.radio;
            if (column==1) numeric=r.band();
            if (column==2) numeric=r.center;
            if (column==3) numeric=r.width;
            if (column==4) numeric=r.rssi+256;
            if (column==5) numeric=item.overlaps;
        } else if (network_page && column == 0) {
            numeric = app.network_results.devices[app.visible[row]].address;
        } else if (by_date) {
            const auto index = app.visible[row];
            numeric = hidden ? app.hidden_items[index].timestamp : app.backups[index].timestamp;
        } else if (program) {
            if (column == 5) numeric = program->estimated_bytes;
            if (column == 7) numeric = measured_bytes(app, *program);
        } else if (entry && column == 5) {
            const DWORD pid = entry->pid ? entry->pid :
                entry->matching_processes.empty() ? 0 : entry->matching_processes.front();
            if (pid) numeric = pid;
        } else if (entry && column == date_column && entry->service_details &&
                   entry->service_details->advice.impact != ServiceImpact::unverified) {
            numeric = static_cast<unsigned>(entry->service_details->advice.impact);
        }
        const int group = hidden ? hidden_section(app.hidden_items[app.visible[row]].id) :
            saved ? history_section(app.backups[app.visible[row]].id.source) :
            entry ? section(app, *entry) : 0;
        auto text = by_date ? Text{} : program && column == 0 ? program->name : cell(app, row, column);
        keys.push_back({app.visible[row], group, std::move(text), numeric});
    }
    std::ranges::stable_sort(keys, [&](const SortKey& a, const SortKey& b) {
        if (a.group != b.group) return a.group < b.group;
        if (a.numeric != b.numeric) {
            if (!a.numeric || !b.numeric) return a.numeric.has_value();
            return sort.ascending ? *a.numeric < *b.numeric : *a.numeric > *b.numeric;
        }
        const auto order = CompareStringOrdinal(a.text.c_str(), -1, b.text.c_str(), -1, TRUE);
        return order == (sort.ascending ? CSTR_LESS_THAN : CSTR_GREATER_THAN);
    });
    app.row_ids.reserve(keys.size());
    bool groups_used[std::size(source_sections)]{};
    for (int row = 0; row < static_cast<int>(keys.size()); ++row) {
        app.visible[row] = keys[row].index;
        groups_used[keys[row].group] = true;
        auto name = cell(app, row, 0);
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.pszText = name.data();
        ListView_InsertItem(app.list, &item);
        for (int col = 1; col < static_cast<int>(std::size(columns)); ++col) {
            auto text = cell(app, row, col);
            ListView_SetItemText(app.list, row, col, text.data());
        }
        app.row_ids.push_back(app.page == wifi_view ? cell(app,row,7)+L"/"+cell(app,row,1) : network_page ? std::move(name) : installed ? program_id(*program_at(app, row)) : hidden ? hidden_at(app, row)->id :
            saved ? backup_at(app, row)->token : id_text(entry_at(app, row)->id));
    }
    if (!current_sections.empty() && !keys.empty()) {
        for (int i = 0; i < static_cast<int>(current_sections.size()); ++i) {
            if (!groups_used[i]) continue;
            const bool collapsed = (collapsed_for(app, app.page) & (1u << i)) != 0;
            ui::insert_report_group(app.list, i + 1, current_sections[i], collapsed);
        }
        for (int row = 0; row < static_cast<int>(keys.size()); ++row) {
            LVITEMW placement{};
            placement.iItem = row;
            placement.mask = LVIF_GROUPID;
            placement.iGroupId = keys[row].group + 1;
            ListView_SetItem(app.list, &placement);
        }
        ListView_EnableGroupView(app.list, TRUE);
    }
    restore_list_position(app, position);
    SendMessageW(app.list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(app.list, nullptr, TRUE);
    app.updating = false;
    show_details(app);
}

LRESULT paint_channels(const App& app, NMLVCUSTOMDRAW& draw) {
    const auto row=static_cast<int>(draw.nmcd.dwItemSpec);
    RECT box{};
    if (row<0 || static_cast<size_t>(row)>=app.visible.size() ||
        !ListView_GetSubItemRect(app.list,row,2,LVIR_BOUNDS,&box)) return CDRF_DODEFAULT;
    const auto& item=app.wireless.items[app.visible[row]];
    const auto& theme=app.ui;
    const auto& colors=theme.colors();
    const bool active=(ListView_GetItemState(app.list,row,LVIS_SELECTED)&LVIS_SELECTED)!=0;
    const bool contrast=theme.high_contrast();
    const auto fg=contrast && active ? GetSysColor(COLOR_HIGHLIGHTTEXT) : colors.text;
    const auto bg=!active ? colors.surface : contrast ? GetSysColor(COLOR_HIGHLIGHT) :
        GetFocus()==app.list ? colors.pressed : colors.hover;
    HDC dc=draw.nmcd.hdc;
    ui::fill(dc,box,bg);
    box.left+=theme.px(5);
    box.right-=theme.px(4);
    for (const auto& label:item.channels) {
        const auto type=label.center ? ui::Type::strong : ui::Type::body;
        const auto old=SelectObject(dc,theme.font(type));
        SIZE extent{};
        GetTextExtentPoint32W(dc,label.text.c_str(),static_cast<int>(label.text.size()),&extent);
        SelectObject(dc,old);
        if (box.left+extent.cx>box.right) {
            theme.text(dc,box,L"…",ui::Type::body,fg);
            break;
        }
        RECT part{box.left,box.top,box.left+extent.cx,box.bottom};
        theme.text(dc,part,label.text.c_str(),type,label.shared && !contrast ? colors.error : fg,
                   DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
        if (contrast && label.shared)
            ui::fill(dc,{part.left,part.bottom-theme.px(3),part.right,part.bottom-theme.px(2)},fg);
        box.left=part.right;
    }
    return CDRF_SKIPDEFAULT;
}

void paint_wifi(const App& app, HDC dc) {
    const auto area=app.spectrum;
    const auto& theme=app.ui;
    const auto& c=theme.colors();
    int left=theme.px(92), right=area.right-theme.px(20);
    int block=(area.bottom-area.top)/3;
    if (right<=left || block<theme.px(37)) return;
    int saved=SaveDC(dc);
    IntersectClipRect(dc,0,area.top,area.right,area.bottom);
    SelectObject(dc,theme.font());
    SetBkMode(dc,TRANSPARENT);
    const auto row=selected(app);
    const wifi::Radio* focus=row>=0 && static_cast<size_t>(row)<app.visible.size()
        ? &app.wireless.items[app.visible[row]].radio : nullptr;
    constexpr int lo[]{2400,5150,5925}, hi[]{2496,5895,7125};
    constexpr const wchar_t* names[]{L"2.4 GHz",L"5 GHz",L"6 GHz"};
    for (int band=0;band<3;++band) {
        int top=area.top+block*band+theme.px(3), base=top+block-theme.px(24);
        auto x=[&](int mhz) { return left+MulDiv(right-left,mhz-lo[band],hi[band]-lo[band]); };
        auto y=[&](int dbm) { return base-MulDiv(base-top,std::clamp(dbm+100,3,80),80); };
        ui::fill(dc,{left,top,right,base},c.subtle);
        SetTextColor(dc,c.text);
        RECT title{theme.px(5),top,left,base};
        DrawTextW(dc,names[band],-1,&title,DT_SINGLELINE|DT_VCENTER);
        SetTextColor(dc,c.muted);
        if (block>=theme.px(81)) {
            TextOutW(dc,title.left,top,L"-20 dBm",7);
            TextOutW(dc,title.left,base-theme.px(17),L"-100 dBm",8);
        }
        int last=left-theme.px(36);
        auto tick=[&](int ch) {
            int xx=x(ch*5+(band==0 ? 2407 : band==1 ? 5000 : 5950));
            if (xx-last<theme.px(34)) return;
            last=xx;
            ui::fill(dc,{xx,top,xx+1,base},c.line);
            RECT label{xx-theme.px(20),base,xx+theme.px(20),base+theme.px(20)};
            DrawTextW(dc,std::to_wstring(ch).c_str(),-1,&label,DT_CENTER|DT_SINGLELINE);
        };
        if (!band) for (int ch=1;ch<=13;++ch) tick(ch);
        if (band==1) for (int ch:{36,44,52,60,100,108,116,124,132,140,149,157,165,173}) tick(ch);
        if (band==2) for (int ch=1;ch<=233;ch+=16) tick(ch);
        const int clip=SaveDC(dc);
        IntersectClipRect(dc,left,top,right,base+1);
        for (int pass=0;pass<3;++pass) for (const auto& item:app.wireless.items) {
            const auto& r=item.radio;
            if (r.band()!=band) continue;
            bool overlap=focus && wifi::shared(*focus,r);
            int layer=focus==&r ? 2 : overlap || (!focus && r.connected) ? 1 : 0;
            if (layer!=pass) continue;
            int a=x(r.center-r.span()/2), b=x(r.center+r.span()/2), peak=y(r.rssi);
            int slope=(b-a)/5;
            POINT points[]{{a,base},{a+slope,peak},{b-slope,peak},{b,base}};
            auto pen=CreatePen(PS_SOLID,theme.px(layer==2 ? 3 : 1),
                layer==2 ? c.text : layer==1 ? c.accent : c.muted);
            const auto old=SelectObject(dc,pen);
            Polyline(dc,points,4);
            SelectObject(dc,old);
            DeleteObject(pen);
            if (layer==2 && base-top>=theme.px(22)) {
                Text tag=item.cell(0)+L"  ·  "+item.cell(4);
                int w=std::min(theme.px(240),right-left);
                int start=std::clamp(x(r.center)-w/2,left,right-w);
                int yy=peak-top>=theme.px(21) ? peak-theme.px(21) : peak+1;
                RECT label{start,yy,start+w,yy+theme.px(20)};
                ui::fill(dc,label,c.accent);
                SetTextColor(dc,c.onAccent);
                DrawTextW(dc,tag.c_str(),-1,&label,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            }
        }
        RestoreDC(dc,clip);
    }
    RestoreDC(dc,saved);
}

void layout(App& app) {
    RECT client{};
    GetClientRect(app.window, &client);
    const auto& theme = app.ui;
    const int pad = theme.px(ui::space::sm);
    const int row = theme.px(ui::metrics::toolbarRow);
    const int button = theme.px(ui::metrics::toolbarButton);
    const int top = (row - button) / 2;
    const int right = client.right - pad;
    const int gap = theme.px(ui::space::xs);
    const int history_left = right - (2 * button + gap);
    const int refresh_left = history_left - button - gap;
    ui::place(app.settings, {right - button, top, right, top + button});
    ui::place(app.history_menu, {history_left, top, history_left + button, top + button});
    ui::place(app.refresh, {refresh_left, top, refresh_left + button, top + button});
    const bool programs = app.page == program_view;
    const bool hidden = app.page == hidden_view;
    const bool cleanup = app.page == system_cleanup_view;
    const bool services = app.page == service_view;
    const bool network_page = app.page == network_view;
    for (const auto control : {app.edit, app.stop, app.remove, app.restore})
        ShowWindow(control, programs || hidden || cleanup || app.page == wifi_view || network_page ? SW_HIDE : SW_SHOWNA);
    for (const auto control : {app.install, app.uninstall, app.program_scan, app.program_force, app.program_batch,
                               app.program_detail, app.program_trace})
        ShowWindow(control, programs ? SW_SHOWNA : SW_HIDE);
    ShowWindow(app.hide, !cleanup && !network_page && app.page != wifi_view && (!in_history(app) || hidden) ? SW_SHOWNA : SW_HIDE);
    ShowWindow(app.refresh, cleanup ? SW_HIDE : SW_SHOWNA);
    ShowWindow(app.all_services, services ? SW_SHOWNA : SW_HIDE);
    ShowWindow(app.service_source, services ? SW_SHOWNA : SW_HIDE);
    ShowWindow(app.service_links, services ? SW_SHOWNA : SW_HIDE);
    for (const auto control : {app.file_audit, app.target_filter, app.startup_audit, app.startup_search})
        ShowWindow(control, startup_page(app.page) ? SW_SHOWNA : SW_HIDE);
    for (const auto control : {app.network_range, app.network_name, app.network_detail})
        ShowWindow(control, network_page ? SW_SHOWNA : SW_HIDE);
    for (const auto control : {app.list, app.detail, app.status})
        ShowWindow(control, cleanup ? SW_HIDE : SW_SHOWNA);
    if (app.cleanup) ShowWindow(app.cleanup, cleanup ? SW_SHOWNA : SW_HIDE);
    const RECT commands{pad, top, refresh_left - gap, top + button};
    if (cleanup) {
        app.toolbar.place({pad, top, history_left - gap, top + button}, {{{app.view, 151}}}, pad, right);
    } else if (app.page == wifi_view) {
        app.toolbar.place(commands, {{{app.view, 151}}}, pad, right);
    } else if (network_page) {
        app.toolbar.place(commands, {{{app.view, 165}},
            {{app.network_range, 99}, {app.network_name, 99}, {app.network_detail, 99}}}, pad, right);
    } else if (programs) {
        app.toolbar.place(commands, {{{app.view, 151}},
            {{app.install, 72}, {app.program_trace, 97}, {app.uninstall, 70}, {app.program_force, 88}},
            {{app.program_scan, 97}, {app.program_detail, 97}, {app.program_batch, 97}}, {{app.hide, 82}}},
                          pad, right);
    } else if (hidden) {
        app.toolbar.place(commands, {{{app.view, 151}}, {{app.hide, 91}}}, pad, right);
    } else if (in_history(app)) {
        app.toolbar.place(commands, {{{app.view, 151}}, {{app.edit, 64}, {app.stop, 64}, {app.remove, 64}, {app.restore, 64}}}, pad, right);
    } else if (services) {
        app.toolbar.place(commands, {{{app.view, 151}}, {{app.edit, 64}, {app.stop, 64}, {app.remove, 64}, {app.restore, 64}},
                                      {{app.all_services, 114}, {app.service_source, 88}, {app.service_links, 91}}, {{app.hide, 82}},
                                      {{app.target_filter, 110}, {app.file_audit, 91}}, {{app.startup_audit, 106}},
                                      {{app.startup_search, 176, {26, 4, 6, 4}}}}, pad, right);
    } else {
        app.toolbar.place(commands, {{{app.view, 151}}, {{app.edit, 64}, {app.stop, 64}, {app.remove, 64}, {app.restore, 64}},
                          {{app.hide, 82}}, {{app.target_filter, 110}, {app.file_audit, 91}}, {{app.startup_audit, 106}},
                          {{app.startup_search, 176, {26, 4, 6, 4}}}},
                          pad, right);
    }
    layout_content(app, true);
    InvalidateRect(app.window, nullptr, FALSE);
}

void layout_cleanup_grid(App& app, RECT client, LONG top) {
    const auto& core = app.ui;
    const int pad = core.px(ui::space::lg);
    ui::place(app.cleanup, {pad, top + pad, std::max<LONG>(pad, client.right - pad),
                           std::max<LONG>(top + pad, client.bottom - pad)});
    const int available = core.dip(std::min(client.right - 2 * pad, client.bottom - top - 2 * pad));
    const int size = core.px(std::clamp((available - 48) / 32 * 32, 64, cleanup_icon_dip));
    int previous = 0, height = 0;
    if (app.cleanup_images) ImageList_GetIconSize(app.cleanup_images.get(), &previous, &height);
    if (size != previous) {
        const auto images = ImageList_Create(size, size, ILC_COLOR32, static_cast<int>(std::size(cleanup_tools)), 0);
        if (images) {
            for (int i = 0; i < static_cast<int>(std::size(cleanup_tools)); ++i) {
                const auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
                    MAKEINTRESOURCEW(cleanup_tools[i].icon), IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
                LVITEMW item{};
                item.mask = LVIF_IMAGE;
                item.iItem = i;
                const int image = icon ? ImageList_AddIcon(images, icon) : -1;
                item.iImage = image >= 0 ? image : I_IMAGENONE;
                if (icon) DestroyIcon(icon);
                ListView_SetItem(app.cleanup, &item);
            }
            ListView_SetImageList(app.cleanup, images, LVSIL_NORMAL);
            app.cleanup_images.reset(images);
        }
    }
    const auto spacing = core.px(44);
    ListView_SetIconSpacing(app.cleanup, size + spacing, size + spacing);
    ListView_Arrange(app.cleanup, LVA_DEFAULT);
}

void layout_content(App& app, bool resized) {
    RECT client{};
    GetClientRect(app.window, &client);
    const auto& ui = app.ui;
    const int pad = ui.px(ui::space::sm);
    const int gap = ui.px(ui::space::xs);
    const LONG list_top = app.toolbar.rows() * ui.px(ui::metrics::toolbarRow);
    if (app.page == system_cleanup_view) {
        if (resized && app.cleanup) layout_cleanup_grid(app, client, list_top);
        return;
    }
    const LONG status_top = std::max(list_top, client.bottom - ui.px(ui::space::xl));
    const LONG right = std::max<LONG>(pad, client.right - pad);
    LONG height = 0;
    if (!app.detail_text.empty() && right > pad) {
        if (const auto dc = GetDC(app.detail)) {
            const auto font = SelectObject(dc, ui.font());
            RECT text{0, 0, std::max<LONG>(1, right - pad - 2 * gap), 0};
            DrawTextW(dc, app.detail_text.c_str(), -1, &text,
                      DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
            SelectObject(dc, font);
            ReleaseDC(app.detail, dc);
            height = std::min(text.bottom + 2 * gap, (status_top - list_top) * 2 / 3);
        }
    }
    if (!resized && height == app.detail_height) return;
    app.detail_height = height;
    const LONG detail_top = status_top - height;
    LONG bottom=detail_top;
    if (app.page==wifi_view) {
        bottom-=std::min<LONG>(ui.px(300),(detail_top-list_top)/2);
        app.spectrum={0,bottom,client.right,detail_top};
        InvalidateRect(app.window,nullptr,FALSE);
    }
    ui::place(app.list, {0, list_top, client.right, bottom});
    ui::place(app.detail, {pad, detail_top + std::min<LONG>(height, gap), right,
                           std::max(detail_top + std::min<LONG>(height, gap), status_top - gap)});
    if (resized) ui::place(app.status, {pad, status_top, right, client.bottom});
}

void show_columns(App& app) {
    const bool saved = in_history(app);
    const bool installed = app.page == program_view;
    const bool services = app.page == service_view;
    const bool network_page = app.page == network_view;
    ListView_SetExtendedListViewStyleEx(app.list, LVS_EX_GRIDLINES, app.page==wifi_view || network_page ? LVS_EX_GRIDLINES : 0);
    int inventory_order[]{0, 1, 2, 3, 4, 5, 6, date_column};
    int history_order[]{0, 1, 2, 3, date_column, 4, 5, 6};
    int service_order[]{0, 1, 2, 3, date_column, 4, 5, 6};
    ListView_SetColumnOrderArray(app.list, static_cast<int>(std::size(columns)),
                                saved ? history_order : services ? service_order : inventory_order);
    for (int i = 0; i < static_cast<int>(std::size(app.column_widths)); ++i) {
        LVCOLUMNW label{};
        label.mask = LVCF_TEXT;
        label.pszText = const_cast<LPWSTR>(app.page==wifi_view ? wifi_columns[i] : network_page ? (i < std::size(network_columns) ? network_columns[i] : L"") :
            installed ? program_columns[i] : services && i == date_column ? L"중지 영향" :
            app.page == hidden_view && i == date_column ? L"숨긴 날짜" : app.page == hidden_view && i == 6 ? L"항목 ID" : columns[i]);
        ListView_SetColumn(app.list, i, &label);
        const bool hidden = app.page==wifi_view ? false : network_page ? i >= std::size(network_columns) :
            !installed && (saved ? i == 4 || i == 5 || (app.page == hidden_view && i == 2) : !services && i == date_column);
        const int width = app.page==wifi_view ? app.wifi_widths[i] : network_page ? app.network_widths[i] : installed ? app.program_widths[i] :
                          services && i == date_column ? app.service_impact_width : app.column_widths[i];
        ListView_SetColumnWidth(app.list, i, hidden ? 0 : app.ui.px(width));
    }
    sort_for(app).show(app.list);
}

void appearance(App& app, UINT dpi) {
    if (!app.ui.update_resources(dpi, app.theme)) return;
    app.ui.apply_window_theme(app.window);
    for (HWND child : {app.list, app.detail, app.status, app.view, app.edit, app.stop, app.remove,
                       app.restore, app.refresh, app.history_menu, app.settings, app.install, app.uninstall,
                       app.program_scan, app.program_force, app.program_batch, app.program_detail, app.program_trace,
                       app.hide, app.all_services, app.service_source, app.service_links, app.file_audit, app.target_filter, app.startup_audit,
                       app.startup_search, app.network_range, app.network_name, app.network_detail}) app.ui.set_font(child);
    (void)ui::style_list(app.ui, app.list);
    if (app.cleanup) (void)ui::style_list(app.ui, app.cleanup);
    (void)app.rows.reset(app.list, dpi);
    (void)ui::style_tool_button(app.view, app.ui, ui::ToolIcon::columns, ui::ToolLabel::menu);
    (void)ui::style_tool_button(app.edit, app.ui, ui::ToolIcon::edit);
    (void)ui::style_tool_button(app.stop, app.ui, ui::ToolIcon::stop);
    (void)ui::style_tool_button(app.remove, app.ui, ui::ToolIcon::remove);
    (void)ui::style_tool_button(app.restore, app.ui, ui::ToolIcon::restore);
    (void)ui::style_tool_button(app.install, app.ui, ui::ToolIcon::extract);
    (void)ui::style_tool_button(app.uninstall, app.ui, ui::ToolIcon::remove);
    (void)ui::style_tool_button(app.program_scan, app.ui, ui::ToolIcon::search);
    (void)ui::style_tool_button(app.program_batch, app.ui, ui::ToolIcon::search);
    (void)ui::style_tool_button(app.program_detail, app.ui, ui::ToolIcon::search);
    (void)ui::style_tool_button(app.program_trace, app.ui, ui::ToolIcon::history);
    (void)ui::style_tool_button(app.hide, app.ui, app.page == hidden_view ? ui::ToolIcon::preview : ui::ToolIcon::hide);
    (void)ui::style_tool_button(app.program_force, app.ui, ui::ToolIcon::remove);
    (void)ui::style_tool_button(app.all_services, app.ui, ui::ToolIcon::files, ui::ToolLabel::toggle);
    (void)ui::style_tool_button(app.service_source, app.ui, ui::ToolIcon::hyperlink);
    (void)ui::style_tool_button(app.service_links, app.ui, ui::ToolIcon::hierarchy);
    (void)ui::style_tool_button(app.file_audit, app.ui, ui::ToolIcon::search, ui::ToolLabel::menu);
    (void)ui::style_tool_button(app.target_filter, app.ui, ui::ToolIcon::filter, ui::ToolLabel::menu);
    (void)ui::style_tool_button(app.startup_audit, app.ui, ui::ToolIcon::history, ui::ToolLabel::menu);
    (void)ui::style_tool_button(app.network_range, app.ui, ui::ToolIcon::network);
    (void)ui::style_tool_button(app.network_name, app.ui, ui::ToolIcon::edit);
    (void)ui::style_tool_button(app.network_detail, app.ui, ui::ToolIcon::search);
    (void)ui::style_tool_button(app.history_menu, app.ui, ui::ToolIcon::history, ui::ToolLabel::iconOnly);
    (void)ui::style_tool_button(app.refresh, app.ui, ui::ToolIcon::refresh, ui::ToolLabel::iconOnly);
    (void)ui::style_tool_button(app.settings, app.ui, ui::ToolIcon::settings, ui::ToolLabel::iconOnly);
    show_columns(app);
    app.ui.release_previous_fonts();
    layout(app);
}

void status_text(App& app, View message = {}) {
    Text text(message);
    if (app.page==wifi_view) {
        if (!text.empty()) text+=L"   ·   ";
        if (!app.wireless.time) text+=L"새로 고침을 눌러 주변 WiFi를 검색하세요.";
        else text+=format_timestamp(app.wireless.time,true)+L"   ·   "+std::to_wstring(app.wireless.items.size())+
            L"개 AP   ·   ● 스캔 시 연결   ·   ~20 폭 미확인   ·   굵은 선은 선택한 AP, 강조색은 겹치는 AP";
        SetWindowTextW(app.status,text.c_str());
        return;
    }
    if (app.page == network_view) {
        if (!text.empty()) text += L"   ·   ";
        if (app.network_results.discovered_at) {
            text += L"저장된 목록 " + app.network_results.range + L"   ·   " +
                format_timestamp(app.network_results.discovered_at, true);
        } else if (app.network_results.devices.empty()) {
            text += L"저장된 스캔 없음";
        } else {
            text += L"저장된 상세 스캔";
        }
        if (app.network_results.discovered_at || !app.network_results.devices.empty())
            text += L"   ·   " + number(static_cast<DWORD>(app.network_results.devices.size())) + L"개 장비";
        if (!app.network_profile.range.empty() && app.network_profile.range != app.network_results.range)
            text += L"   ·   다음 스캔 " + app.network_profile.range;
        SetWindowTextW(app.status, text.c_str());
        return;
    }
    if (!text.empty()) text += L"   ·   ";
    const auto count = app.visible.size();
    text += std::to_wstring(count) + L"개";
    if (!warnings_of(app).empty())
        text += L"   ·   조회 경고 " + std::to_wstring(warnings_of(app).size()) + L"개";
    SetWindowTextW(app.status, text.c_str());
}

Inventory scan_with_history(std::span<const Source> sources, bool include_all_services) {
    auto inventory = sources.size() == 1 && sources.front() == Source::service ?
                     scan_service_inventory(include_all_services, true) : scan_sources(sources, true);
    for (const auto& change : history(inventory.warnings, {}, true, sources)) {
        const bool differs = change.review == Review::differs;
        const bool tracked_service = change.action == Action::start_type && !change.restored &&
            change.review != Review::none && change.review != Review::superseded;
        if (!differs && !tracked_service) continue;
        const auto existing = std::ranges::find_if(inventory.entries, [&](const Entry& entry) {
            return entry.id.source == change.id.source && equal(entry.id.name, change.id.name);
        });
        if (existing != inventory.entries.end()) {
            existing->differs = differs;
        } else if (change.id.source == Source::service && change.observed != L"unregistered") {
            try {
                auto service = inspect_service_details(change.id);
                service.differs = differs;
                inventory.entries.push_back(std::move(service));
            } catch (const Failure& error) {
                if (error.code != ERROR_SERVICE_DOES_NOT_EXIST && error.code != ERROR_SERVICE_MARKED_FOR_DELETE)
                    inventory.warnings.push_back(id_text(change.id) + L": " + error.message);
            }
        }
    }
    return inventory;
}

void run_job(App& app, std::function<Text()> mutation = {}, std::optional<Program> scan_target = {},
             SearchMode search = SearchMode::basic, bool show_result = false, bool return_to_list = false) {
    if (busy(app)) return;
    auto result = std::make_unique<Response>();
    result->scan_requested = scan_target.has_value();
    result->show_result = show_result;
    result->return_to_list = return_to_list;
    const HWND window = app.window;
    const bool saved = in_history(app);
    const bool hidden = app.page == hidden_view;
    const bool installed = app.page == program_view;
    const auto sources = startup_sources(app.page);
    const bool all_services = app.show_all_services;
    const std::optional<Action> filter = app.page == stopped_view ? std::optional(Action::stop) :
        app.page == deleted_view ? std::optional(Action::remove) : std::nullopt;
    if (mutation) invalidate_startup_inventories(app);
    SetWindowTextW(app.status, scan_target ? search == SearchMode::basic ? L"연결 파일과 레지스트리 스캔 중…" :
        L"파일과 레지스트리 상세 검색 중…" : mutation ? L"변경 적용 중…" : L"조회 중…");
    app.worker = std::jthread([&app, window, saved, hidden, installed, sources, all_services, filter, search, scan_target = std::move(scan_target),
        mutation = std::move(mutation), result = std::move(result)](std::stop_token cancellation) mutable {
        try {
            if (mutation) result->message = mutation();
        } catch (const Failure& error) {
            result->error = error.message;
        } catch (const std::exception&) {
            result->error = L"변경 중 오류가 발생했습니다.";
        }
        if (hidden || (!saved && !scan_target)) {
            try { result->hidden_items = sysinfo::hidden_items(); }
            catch (const Failure& error) { result->inventory.warnings.push_back(error.message); }
            catch (const std::exception&) { result->inventory.warnings.emplace_back(L"숨긴 항목을 불러올 수 없습니다."); }
        }
        try {
            if (scan_target) {
                const auto program = inspect_program(program_id(*scan_target));
                if (search == SearchMode::forced) result->program_force = plan_program_removal(program, cancellation);
                else if (search == SearchMode::detailed) result->program_scan = scan_program_detailed(program, cancellation);
                else result->program_scan = scan_program(program, cancellation);
            } else if (installed) result->programs = list_programs(true);
            else if (saved && !hidden) result->backups = history(result->inventory.warnings, filter, true);
            else if (!saved) {
                auto inventory = scan_with_history(sources, all_services);
                for (auto& warning : result->inventory.warnings) inventory.warnings.push_back(std::move(warning));
                result->inventory = std::move(inventory);
            }
        } catch (const Failure& error) {
            if (scan_target && cancellation.stop_requested()) result->message = L"상세 검색을 취소했습니다.";
            else if (scan_target) result->error = error.message;
            else result->inventory.warnings.push_back(error.message);
        } catch (const std::exception&) {
            if (scan_target) result->error = L"연결 정보를 스캔하는 중 오류가 발생했습니다.";
            else result->inventory.warnings.emplace_back(L"조회 중 오류가 발생했습니다.");
        }
        if (scan_target && !cancellation.stop_requested() && !result->program_scan && !result->program_force && result->error.empty())
            result->error = L"연결 정보를 스캔할 수 없습니다.";
        post_response(app, window, std::move(result));
    });
    app.active_search = search;
    if (search != SearchMode::basic)
        SetWindowTextW(search == SearchMode::forced ? app.program_force : app.program_detail, L"검색 취소");
    enable_commands(app);
}

void change_visibility(App& app) {
    if (busy(app)) return;
    std::vector<HiddenItem> items;
    for (int row = -1; (row = ListView_GetNextItem(app.list, row, LVNI_SELECTED)) >= 0;) {
        if (const auto* program = program_at(app, row)) items.push_back({program_id(*program), program->name});
        else if (const auto* startup = entry_at(app, row)) items.push_back({id_text(startup->id), startup->title});
        else if (const auto* hidden = hidden_at(app, row)) items.push_back(*hidden);
    }
    if (items.empty()) return;
    app.worker = std::jthread([&app, window = app.window, items = std::move(items), hide = app.page != hidden_view] {
        auto result = std::make_unique<Response>();
        result->visibility_only = true;
        result->return_to_list = true;
        try {
            result->hidden_items = set_items_hidden(items, hide);
            result->message = std::to_wstring(items.size()) + (hide ?
                L"개 숨김 · 히스토리의 숨긴 항목에서 다시 표시할 수 있습니다." : L"개 다시 표시됨");
        } catch (const Failure& error) {
            result->error = error.message;
        } catch (const std::exception&) {
            result->error = L"숨김 상태를 저장할 수 없습니다.";
        }
        post_response(app, window, std::move(result));
    });
    enable_commands(app);
}

struct Input {
    ui::DialogAppearance appearance;
    Text label;
    Text value;
    bool allow_empty = false;
    unsigned limit = 32767;
    const wchar_t* title = nullptr;
};

INT_PTR CALLBACK edit_dialog(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
    auto* input = reinterpret_cast<Input*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        input = reinterpret_cast<Input*>(lp);
        SetWindowLongPtrW(dialog, DWLP_USER, lp);
        SetDlgItemTextW(dialog, edit_label, input->label.c_str());
        input->appearance.apply(dialog, GetDpiForWindow(dialog));
        if (const HWND combo = GetDlgItem(dialog, service_mode_field)) {
            int selected_mode = 0;
            for (int i = 0; i < static_cast<int>(std::size(service_start_options)); ++i) {
                const auto option = service_start_options[i];
                const auto label = local_state(option);
                SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
                if (input->value == option) selected_mode = i;
            }
            SendMessageW(combo, CB_SETCURSEL, selected_mode, 0);
        } else if (const HWND control = GetDlgItem(dialog, enabled_field)) {
            SendMessageW(control, BM_SETCHECK, input->value == L"on" ? BST_CHECKED : BST_UNCHECKED, 0);
            (void)ui::style_tool_button(control, input->appearance.core, ui::ToolIcon::settings, ui::ToolLabel::toggle);
        } else {
            SetDlgItemTextW(dialog, edit_field, input->value.c_str());
            SendDlgItemMessageW(dialog, edit_field, EM_SETLIMITTEXT, input->limit, 0);
            if (input->title) SetWindowTextW(dialog, input->title);
        }
        (void)ui::style_button(GetDlgItem(dialog, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(dialog, IDCANCEL), ui::Button::secondary);
        return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(wp) == IDOK) {
        if (const HWND combo = GetDlgItem(dialog, service_mode_field)) {
            const auto selected_mode = SendMessageW(combo, CB_GETCURSEL, 0, 0);
            if (selected_mode >= 0 && selected_mode < static_cast<LRESULT>(std::size(service_start_options))) {
                input->value = service_start_options[selected_mode];
                EndDialog(dialog, IDOK);
            }
            return TRUE;
        }
        if (const HWND control = GetDlgItem(dialog, enabled_field)) {
            input->value = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"on" : L"off";
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        const HWND field = GetDlgItem(dialog, edit_field);
        const auto length = GetWindowTextLengthW(field);
        input->value.resize(static_cast<size_t>(length) + 1);
        GetWindowTextW(field, input->value.data(), length + 1);
        input->value.resize(length);
        if (!input->allow_empty && input->value.find_first_not_of(L" \t") == Text::npos) {
            MessageBeep(MB_ICONWARNING);
            SetFocus(field);
        } else {
            EndDialog(dialog, IDOK);
        }
        return TRUE;
    }
    if (message == WM_COMMAND && LOWORD(wp) == IDCANCEL) {
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

bool ask_network(App& app, Input& input) {
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(editor_resource),
        app.window, edit_dialog, reinterpret_cast<LPARAM>(&input)) == IDOK;
}

bool configure_network_range(App& app) {
    Input input{ui::DialogAppearance(app.theme), L"IPv4 한 개, CIDR 또는 시작 IP - 끝 IP",
                app.network_profile.range, false, 63, L"스캔 범위"};
    while (ask_network(app, input)) {
        try {
            app.network_profile = network::save_range(network::parse_range(input.value));
            status_text(app);
            return true;
        } catch (const Failure& error) {
            MessageBoxW(app.window, error.message.c_str(), network_title, MB_OK | MB_ICONERROR);
        }
    }
    return false;
}

void network_scan(App& app, std::vector<DWORD> targets = {}, network::PortPlan ports = {}) {
    const auto range = targets.empty() ? network::parse_range(app.network_profile.range) : network::Range{};
    const auto count = targets.size();
    app.worker = std::jthread([&app, window = app.window, range, discovery = app.network_results.discovered_at,
        targets = std::move(targets),
        ports = std::move(ports)](std::stop_token stop) {
        auto result = std::make_unique<Response>();
        try {
            if (targets.empty()) {
                auto devices = network::discover(range, stop);
                if (!stop.stop_requested()) result->network_results = network::save_discovery(range, std::move(devices));
            } else {
                size_t failures = 0;
                Text first_error;
                std::vector<network::PortResult> scanned_devices;
                scanned_devices.reserve(targets.size());
                for (size_t i = 0; i < targets.size() && !stop.stop_requested(); ++i) {
                    PostMessageW(window, network_progress_message, i + 1, targets.size());
                    try {
                        auto scanned = network::scan_detail(targets[i], ports, stop);
                        if (!stop.stop_requested()) scanned_devices.push_back(std::move(scanned));
                    } catch (const Failure& error) {
                        if (++failures == 1)
                            first_error = network::address_text(targets[i]) + L" · " + error.message;
                    }
                }
                if (!scanned_devices.empty()) {
                    result->network_results = network::save_details(discovery, scanned_devices);
                    result->network_ports_saved = scanned_devices.size();
                }
                if (failures) result->error = std::to_wstring(failures) + L"개 장비 스캔 실패\r\n" + first_error;
            }
        } catch (const Failure& error) {
            result->error = error.message;
        } catch (const std::exception&) {
            result->error = L"내부망 스캔 중 오류가 발생했습니다.";
        }
        post_response(app, window, std::move(result));
    });
    SetWindowTextW(app.refresh, L"스캔 취소");
    (void)ui::style_tool_button(app.refresh, app.ui, ui::ToolIcon::stop, ui::ToolLabel::iconOnly);
    const auto status = count ? std::to_wstring(count) + L"개 장비 포트 확인 중…" : app.network_profile.range + L" 장비 확인 중…";
    SetWindowTextW(app.status, status.c_str());
    enable_commands(app);
}

void network_scan_selected(App& app) {
    std::vector<DWORD> targets;
    for (int row = -1; (row = ListView_GetNextItem(app.list, row, LVNI_SELECTED)) >= 0;)
        targets.push_back(app.network_results.devices[app.visible[row]].address);
    if (targets.empty()) return;
    const auto target = targets.size() == 1 ? network::address_text(targets.front()) :
        std::to_wstring(targets.size()) + L"개 장비";
    const Text title = L"상세 스캔 · " + target;
    Input input{ui::DialogAppearance(app.theme), L"포트 지정 (common 또는 tcp:80,443;udp:53)",
                L"common", false, 1024, title.c_str()};
    while (ask_network(app, input)) {
        try {
            auto plan = network::detail_ports(input.value);
            network_scan(app, std::move(targets), std::move(plan));
            return;
        } catch (const Failure& error) {
            MessageBoxW(app.window, error.message.c_str(), network_title, MB_OK | MB_ICONERROR);
        }
    }
}

void network_command(App& app, int command) {
    if (app.page != network_view) return;
    if (busy(app)) {
        if (command == refresh_button) {
            app.worker.request_stop();
            SetWindowTextW(app.status, L"스캔 취소 중…");
            enable_commands(app);
        }
        return;
    }
    try {
        if (command == network_range_button) {
            (void)configure_network_range(app);
        } else if (command == refresh_button) {
            app.network_profile = network::load_profile();
            if (!app.network_profile.range.empty() || configure_network_range(app)) network_scan(app);
        } else if (command == network_detail_button) {
            network_scan_selected(app);
        } else if (const int row = single_selection(app); command == network_name_button && row >= 0) {
            const auto& device = app.network_results.devices[app.visible[row]];
            const auto ip = network::address_text(device.address);
            Input input{ui::DialogAppearance(app.theme), L"표시 이름 (비워 두면 초기화)",
                app.network_profile.name(device), true, 128, L"장비 이름 수정"};
            if (ask_network(app, input)) {
                app.network_profile = network::save_name(device.mac.empty() ? ip : device.mac, input.value, device.address);
                fill_list(app);
                status_text(app, L"이름 저장됨");
            }
        }
    } catch (const Failure& error) {
        MessageBoxW(app.window, error.message.c_str(), network_title, MB_OK | MB_ICONERROR);
    }
}

UINT popup(App& app, HWND button, std::initializer_list<std::pair<UINT, const wchar_t*>> items, UINT selected_item,
           std::initializer_list<ui::MenuIcon> icons = {});

void edit_selected(App& app) {
    const auto* entry = entry_at(app, single_selection(app));
    if (!entry || !IsWindowEnabled(app.edit) || busy(app)) return;
    const Id id = entry->id;
    const bool task = id.source == Source::task;
    const bool service = id.source == Source::service;
    const bool shortcut = id.source == Source::startup_user || id.source == Source::startup_common;
    UINT choice = task_state;
    if (task && entry->target_editable) {
        choice = popup(app, app.edit, {{task_target, L"대상 파일 수정…"}, {task_state, L"사용 상태 변경…"}}, 0);
        if (!choice) return;
    }
    if (service) {
        choice = entry->target_editable ?
            popup(app, app.edit, {{service_mode, L"시작 유형 변경…"}, {service_command, L"실행 명령 변경…"}}, 0) :
            service_mode;
        if (!choice) return;
    }
    const bool start_type = service && choice == service_mode;
    const bool toggle = task && choice == task_state;
    const bool target = shortcut || (task && !toggle);
    const Edit kind = start_type ? Edit::start_type : toggle ? Edit::enabled : target ? Edit::target : Edit::command;
    Input input{ui::DialogAppearance(app.theme),
        start_type || toggle ? entry->title : target ? L"새 대상 파일의 절대 경로" : L"시작 명령 및 인수",
        start_type ? (entry->trigger == L"automatic (delayed)" ? L"delayed" : entry->trigger) :
        toggle ? (entry->state == L"disabled" ? L"off" : L"on") : target ? entry->target.path : entry->command};
    const auto original = input.value;
    const auto result = DialogBoxParamW(GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(start_type ? service_editor_resource : toggle ? task_editor_resource : editor_resource),
        app.window, edit_dialog, reinterpret_cast<LPARAM>(&input));
    if (result != IDOK || original == input.value) return;
    run_job(app, [id, kind, value = std::move(input.value)] { return L"수정 완료   " + sysinfo::edit(id, kind, value); });
}

void stop_selected(App& app) {
    const auto* entry = entry_at(app, single_selection(app));
    if (!entry || !IsWindowEnabled(app.stop) || busy(app)) return;
    const auto id = entry->id;
    const bool runtime = id.source == Source::service || id.source == Source::task;
    Text question = id_text(id) + (runtime ?
        L"\n\n자동 시작을 끄고 실행 중인 항목에 정지를 요청하시겠습니까?" :
        L"\n\n이 항목의 다음 자동 시작을 정지하시겠습니까?");
    if (entry->service_details) {
        const auto& data = *entry->service_details;
        question += L"\n\n중지 영향   " + Text(service_impact_label(data.advice.impact)) + L"\n" + Text(data.advice.note);
        question += L"\nSCM 상태   " + service_control_status(*entry, data);
    }
    if (MessageBoxW(app.window, question.c_str(), L"시작 항목 정지", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
        return;
    run_job(app, [id] { return L"정지 적용   " + sysinfo::stop(id); });
}

void remove_selected(App& app) {
    if (busy(app) || !IsWindowEnabled(app.remove)) return;
    struct Registration { Id id; Text token; };
    std::vector<Registration> items;
    for (int row = -1; (row = ListView_GetNextItem(app.list, row, LVNI_SELECTED)) >= 0;) {
        if (const auto* entry = entry_at(app, row)) items.push_back({entry->id, {}});
        else if (const auto* backup = backup_at(app, row); app.page == stopped_view && active_backup(backup))
            items.push_back({backup->id, backup->token});
    }
    if (items.empty()) return;
    const Text question = (items.size() == 1 ? id_text(items.front().id) + L"\n\n이 시작 등록을" :
        L"선택한 시작 등록 " + std::to_wstring(items.size()) + L"개를") +
        L" 삭제하시겠습니까? 삭제 항목에서 복원할 수 있습니다.";
    if (MessageBoxW(app.window, question.c_str(), L"시작 등록 삭제", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
        return;
    run_job(app, [items = std::move(items)] {
        const auto remove = [](const Registration& item) {
            return item.token.empty() ? sysinfo::remove(item.id) : sysinfo::remove_stopped(item.token);
        };
        if (items.size() == 1) return L"삭제 완료   " + remove(items.front());
        size_t failed = 0;
        Text errors;
        for (const auto& item : items) {
            try {
                (void)remove(item);
            } catch (const Failure& error) {
                if (++failed <= 4) errors += L"\r\n" + id_text(item.id) + L" · " + error.message;
            }
        }
        auto summary = L"삭제 완료 " + std::to_wstring(items.size() - failed) + L"개";
        if (failed) fail(summary + L" · 실패 " + std::to_wstring(failed) + L"개" + errors, ERROR_PARTIAL_COPY);
        return summary;
    }, {}, SearchMode::basic, false, true);
}

void restore_selected(App& app) {
    const auto* backup = backup_at(app, single_selection(app));
    if (!backup || busy(app) || !IsWindowEnabled(app.restore)) return;
    const auto token = backup->token;
    const Text question = id_text(backup->id) + L"\n\n백업에 저장된 시작 등록을 복원하시겠습니까?";
    if (MessageBoxW(app.window, question.c_str(), L"백업 복원", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
        return;
    run_job(app, [token] {
        sysinfo::restore(token);
        return L"복원 완료   " + token;
    });
}

UINT popup(App& app, HWND button, std::initializer_list<std::pair<UINT, const wchar_t*>> items, UINT selected_item,
           std::initializer_list<ui::MenuIcon> icons) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return 0;
    for (const auto& [id, label] : items)
        AppendMenuW(menu, MF_STRING | (id == selected_item ? MF_CHECKED : 0), id, label);
    RECT rect{};
    GetWindowRect(button, &rect);
    const bool alignRight = button == app.settings || button == app.history_menu;
    const auto result = ui::track_popup_menu(app.ui, menu, TPM_RETURNCMD | TPM_NONOTIFY |
        (alignRight ? TPM_RIGHTALIGN : TPM_LEFTALIGN), alignRight ? rect.right : rect.left, rect.bottom, app.window, icons);
    DestroyMenu(menu);
    return result;
}

void select_view(App& app, int page) {
    if (busy(app) || !page || page == app.page) return;
    if (page == system_cleanup_view && !app.cleanup && !create_cleanup_grid(app)) {
        MessageBoxW(app.window, L"정리 도구 화면을 열 수 없습니다.", system_cleanup_title, MB_OK | MB_ICONERROR);
        return;
    }
    app.visible.clear();
    app.page = page;
    SetWindowTextW(app.hide, page == hidden_view ? L"다시 표시" : L"숨기기");
    (void)ui::style_tool_button(app.hide, app.ui, page == hidden_view ? ui::ToolIcon::preview : ui::ToolIcon::hide);
    if (!in_history(app)) {
        app.inventory_page = page;
        SetWindowTextW(app.view, page == wifi_view ? L"WiFi Map" : page == network_view ? network_title :
            page == system_cleanup_view ? system_cleanup_title : titles[page - run_view]);
    }
    ui::set_tool_button_active(app.view, !in_history(app));
    ui::set_tool_button_active(app.history_menu, in_history(app));
    if (page == system_cleanup_view) {
        layout(app);
        SetFocus(app.cleanup);
    } else if (page == wifi_view) {
        try { app.wireless=wifi::load(); }
        catch (const Failure& error) { MessageBoxW(app.window,error.message.c_str(),L"WiFi Map",MB_ICONERROR); }
        fill_list(app);
        layout(app);
        status_text(app);
        SetFocus(app.list);
    } else if (page == network_view) {
        try {
            app.network_profile = network::load_profile();
            app.network_results = network::load_results();
        }
        catch (const Failure& error) { MessageBoxW(app.window, error.message.c_str(), network_title, MB_OK | MB_ICONERROR); }
        fill_list(app);
        layout(app);
        status_text(app);
        SetFocus(app.list);
    } else if (page == hidden_view) {
        fill_list(app);
        layout(app);
        run_job(app);
    } else if (page == program_view) {
        app.programs = {};
        app.measured.clear();
        fill_list(app);
        layout(app);
        run_job(app);
    } else if (in_history(app) || !app.startup_inventories[page - run_view]) {
        app.backups.clear();
        app.history_warnings.clear();
        fill_list(app);
        layout(app);
        run_job(app);
    } else {
        fill_list(app);
        layout(app);
        status_text(app);
    }
}

void change_view(App& app) {
    if (busy(app)) return;
    const int page = popup(app, app.view,
        {{run_view, titles[0]}, {service_view, titles[1]}, {folder_view, titles[2]}, {task_view, titles[3]},
         {program_view, titles[program_view - run_view]}, {network_view, network_title}, {wifi_view,L"WiFi Map"}, {system_cleanup_view, system_cleanup_title},
         {benchmark_view, L"벤치마크"}},
        in_history(app) ? 0 : app.inventory_page);
    if (page == benchmark_view) show_disk_benchmark(app.window, app.theme);
    else select_view(app, page);
}

Text force_summary(const ProgramForceResult& result) {
    auto message = L"영구 삭제된 항목 " + std::to_wstring(result.changed) + L"개";
    if (!result.errors.empty()) {
        message += L"\r\n처리 오류 " + std::to_wstring(result.errors.size()) + L"건";
        for (size_t i = 0; i < std::min<size_t>(result.errors.size(), 4); ++i)
            message += L"\r\n" + result.errors[i];
        fail(std::move(message), ERROR_PARTIAL_COPY);
    }
    return message;
}

void change_history_view(App& app) {
    if (busy(app)) return;
    const auto command = popup(app, app.history_menu,
        {{stopped_view, titles[stopped_view - run_view]}, {deleted_view, titles[deleted_view - run_view]},
         {hidden_view, L"숨긴 항목"}, {backup_view, titles[backup_view - run_view]}},
         in_history(app) ? app.page : 0, {{stopped_view, ui::ToolIcon::stop}, {deleted_view, ui::ToolIcon::remove},
         {hidden_view, ui::ToolIcon::hide}, {backup_view, ui::ToolIcon::archive}});
    select_view(app, command);
}

void settings(App& app) {
    const auto theme = popup(app, app.settings,
        {{light_theme, L"밝은 테마"}, {dark_theme, L"어두운 테마"}},
        app.theme == ui::Theme::dark ? dark_theme : light_theme);
    if (!theme) return;
    app.theme = theme == dark_theme ? ui::Theme::dark : ui::Theme::light;
    (void)ui::write_setting(settings_key, L"Theme", app.theme == ui::Theme::dark);
    appearance(app, GetDpiForWindow(app.window));
}

void review_uninstall(App& app, Program program, std::optional<ProgramForcePlan> baseline = {}) {
    if (busy(app)) return;
    invalidate_startup_inventories(app);
    SetWindowTextW(app.status, baseline ? L"제거 후 남은 연결 확인 중…" : L"제거 전 파일과 레지스트리 스캔 중…");
    app.worker = std::jthread([&app, window = app.window, program = std::move(program), baseline = std::move(baseline)]
        (std::stop_token cancellation) mutable {
        auto result = std::make_unique<Response>();
        result->scan_requested = true;
        try {
            if (!baseline) {
                baseline = plan_uninstall_review(program, cancellation);
                if (!cancellation.stop_requested()) {
                    const auto process = launch_uninstaller(window, baseline->program);
                    if (process) {
                        PostMessageW(window, uninstall_wait_message, 0, 0);
                        while (!cancellation.stop_requested()) {
                            const auto wait = WaitForSingleObject(process.get(), 150);
                            if (wait == WAIT_OBJECT_0) break;
                            if (wait == WAIT_FAILED) win_fail(L"Wait for the removal program");
                        }
                        if (!cancellation.stop_requested() && program.msi) {
                            DWORD code = 0;
                            if (!GetExitCodeProcess(process.get(), &code)) win_fail(L"Read the removal result");
                            if (code == ERROR_SUCCESS_REBOOT_REQUIRED || code == ERROR_SUCCESS_REBOOT_INITIATED) {
                                result->message = L"일반 제거를 완료하려면 Windows를 다시 시작해야 합니다.";
                                result->show_result = true;
                                baseline.reset();
                            } else if (code != ERROR_SUCCESS) {
                                result->message = L"일반 제거가 완료되지 않았습니다. (Windows Installer " +
                                    std::to_wstring(code) + L")";
                                result->show_result = true;
                                baseline.reset();
                            }
                        }
                    }
                    if (baseline && !cancellation.stop_requested() && (!process || !program_unregistered(baseline->program))) {
                        result->awaiting_uninstall = std::move(*baseline);
                        baseline.reset();
                    }
                }
            }
            if (baseline && !cancellation.stop_requested()) {
                result->program_force = scan_uninstall_leftovers(std::move(*baseline), cancellation);
                result->programs = list_programs(true);
                result->refresh_programs = true;
                result->return_to_list = true;
            }
        } catch (const Failure& error) {
            if (!cancellation.stop_requested()) result->error = error.message;
        } catch (const std::exception&) {
            result->error = L"일반 제거 또는 연결 비교 중 오류가 발생했습니다.";
        }
        post_response(app, window, std::move(result));
    });
    enable_commands(app);
}

void trace_install(App& app, fs::path installer) {
    if (busy(app)) return;
    invalidate_startup_inventories(app);
    SetWindowTextW(app.status, L"실시간 설치 추적 준비 중…");
    app.worker = std::jthread([&app, window = app.window, installer = std::move(installer)](std::stop_token finish) {
        auto result = std::make_unique<Response>();
        result->scan_requested = true;
        try {
            ULONGLONG last_update = 0;
            const auto trace = trace_installation(installer, finish, [&](size_t files, size_t registry) {
                const auto now = GetTickCount64();
                if (now - last_update < 600) return;
                last_update = now;
                PostMessageW(window, install_wait_message, files, registry);
            });
            if (trace.event_log.empty()) {
                result->message = L"설치 추적을 시작하기 전에 중단했습니다.";
            } else {
                result->programs = list_programs(true);
                result->refresh_programs = true;
                result->show_result = true;
                result->message = trace.finished_early ? L"현재까지의 설치 추적을 저장했습니다." : L"설치 추적을 저장했습니다.";
                result->message += L"\r\n프로그램 " + std::to_wstring(trace.programs) +
                    L"개 · 파일 경로 " + std::to_wstring(trace.files) + L"개 · 레지스트리 키 " + std::to_wstring(trace.registry) + L"개";
                if (!trace.programs) result->message += L"\r\n연결된 프로그램 등록을 확인하지 못했습니다.";
                result->message += L"\r\n이벤트 로그   " + trace.event_log.wstring();
                if (!trace.warnings.empty()) result->message += L"\r\n확인 사항 " + std::to_wstring(trace.warnings.size()) +
                    L"건 · " + trace.warnings.front();
            }
        } catch (const Failure& error) {
            result->error = error.message;
        } catch (const std::exception&) {
            result->error = L"설치 추적 중 오류가 발생했습니다.";
        }
        post_response(app, window, std::move(result));
    });
    app.trace_running = true;
    SetWindowTextW(app.program_trace, L"기록 완료");
    enable_commands(app);
}

void program_action(App& app, int command) {
    if (app.page != program_view) return;
    if (busy(app)) {
        if ((command == program_trace_button && app.trace_running) ||
            (command == program_detail_button && app.active_search == SearchMode::detailed) ||
            (command == program_force_button && app.active_search == SearchMode::forced)) {
            app.worker.request_stop();
            SetWindowTextW(app.status, command == program_trace_button ? L"설치 추적 저장 중…" : L"취소 중…");
            enable_commands(app);
        }
        return;
    }
    const auto* selected_program = program_at(app, single_selection(app));
    try {
        if (command == install_button || command == program_trace_button) {
            fs::path file;
            const auto result = choose_installer(app.window, file);
            if (result == S_FALSE) return;
            check_hresult(result, L"Select an installation file");
            const auto prompt = (command == program_trace_button ? L"설치 프로그램과 자식 프로세스의 파일·레지스트리 변경을 실시간으로 기록하시겠습니까?\n\n" :
                L"이 설치 파일을 실행하시겠습니까?\n\n") + file.wstring();
            if (MessageBoxW(app.window, prompt.c_str(), L"프로그램 설치", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
                return;
            if (command == program_trace_button) trace_install(app, std::move(file));
            else {
                install_program(app.window, file);
                invalidate_startup_inventories(app);
                status_text(app, L"설치 프로그램 시작됨");
            }
        } else if (selected_program && command == uninstall_button && selected_program->removable) {
            const auto prompt = selected_program->name + L"\n\n연결을 스캔한 뒤 이 프로그램의 제거 도구를 실행하시겠습니까?";
            if (MessageBoxW(app.window, prompt.c_str(), L"프로그램 제거", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
                return;
            review_uninstall(app, *selected_program);
        } else if (selected_program && command == program_scan_button) {
            run_job(app, {}, *selected_program);
        } else if (selected_program && command == program_detail_button) {
            run_job(app, {}, *selected_program, SearchMode::detailed);
        } else if (selected_program && command == program_force_button) {
            run_job(app, {}, *selected_program, SearchMode::forced);
        }
    } catch (const Failure& error) {
        MessageBoxW(app.window, error.message.c_str(), L"프로그램 설치/제거", MB_OK | MB_ICONERROR);
    }
}

void batch_scan(App& app) {
    if (app.page != program_view) return;
    if (app.batch_running) {
        app.worker.request_stop();
        SetWindowTextW(app.status, L"일괄 스캔 취소 중…");
        enable_commands(app);
        return;
    }
    if (busy(app) || app.visible.empty()) return;
    std::vector<Program> programs;
    programs.reserve(app.visible.size());
    for (const auto index : app.visible) programs.push_back(app.programs.entries[index]);
    app.worker = std::jthread([&app, window = app.window, programs = std::move(programs)](std::stop_token cancellation) {
        auto result = std::make_unique<Response>();
        result->scan_requested = true;
        try {
            scan_programs(programs, [&](ProgramScanSummary summary) {
                result->batch_results.push_back(std::move(summary));
                PostMessageW(window, batch_progress_message, result->batch_results.size(), programs.size());
            }, cancellation);
        } catch (const Failure& error) {
            result->error = error.message;
        } catch (const std::exception&) {
            result->error = L"일괄 스캔 중 오류가 발생했습니다.";
        }
        post_response(app, window, std::move(result));
    });
    app.batch_running = true;
    SetWindowTextW(app.program_batch, L"스캔 취소");
    SetWindowTextW(app.status, L"일괄 스캔 중 · 레지스트리 목록 조회 중…");
    enable_commands(app);
}

HWND child(App& app, const wchar_t* class_name, const wchar_t* text, DWORD style, int id = 0) {
    return CreateWindowExW(0, class_name, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, app.window,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
}

bool create_cleanup_grid(App& app) {
    app.cleanup = CreateWindowExW(0, WC_LISTVIEWW, system_cleanup_title,
        WS_CHILD | WS_TABSTOP | LVS_ICON | LVS_SINGLESEL | LVS_AUTOARRANGE | LVS_SHAREIMAGELISTS,
        0, 0, 0, 0, app.window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(cleanup_grid)),
        GetModuleHandleW(nullptr), nullptr);
    if (!app.cleanup) return false;
    (void)ui::style_list(app.ui, app.cleanup);
    ListView_SetExtendedListViewStyle(app.cleanup, LVS_EX_DOUBLEBUFFER | LVS_EX_ONECLICKACTIVATE);
    for (int i = 0; i < static_cast<int>(std::size(cleanup_tools)); ++i) {
        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = const_cast<wchar_t*>(cleanup_tools[i].title);
        if (ListView_InsertItem(app.cleanup, &item) < 0) {
            DestroyWindow(app.cleanup);
            app.cleanup = nullptr;
            return false;
        }
    }
    ListView_SetItemState(app.cleanup, 0, LVIS_FOCUSED, LVIS_FOCUSED);
    return true;
}

bool create_children(App& app) {
    app.view = child(app, WC_BUTTONW, titles[0], WS_TABSTOP, view_button);
    app.edit = child(app, WC_BUTTONW, L"수정", WS_TABSTOP, edit_button);
    app.stop = child(app, WC_BUTTONW, L"정지", WS_TABSTOP, stop_button);
    app.remove = child(app, WC_BUTTONW, L"삭제", WS_TABSTOP, delete_button);
    app.restore = child(app, WC_BUTTONW, L"복원", WS_TABSTOP, restore_button);
    app.hide = child(app, WC_BUTTONW, L"숨기기", WS_TABSTOP, hide_button);
    app.install = child(app, WC_BUTTONW, L"설치…", WS_TABSTOP, install_button);
    app.uninstall = child(app, WC_BUTTONW, L"제거", WS_TABSTOP, uninstall_button);
    app.program_scan = child(app, WC_BUTTONW, L"연결 스캔", WS_TABSTOP, program_scan_button);
    app.program_batch = child(app, WC_BUTTONW, L"일괄 스캔", WS_TABSTOP, program_batch_button);
    app.program_detail = child(app, WC_BUTTONW, L"상세 검색", WS_TABSTOP, program_detail_button);
    app.program_trace = child(app, WC_BUTTONW, L"설치 추적", WS_TABSTOP, program_trace_button);
    app.program_force = child(app, WC_BUTTONW, L"강제 제거", WS_TABSTOP, program_force_button);
    app.all_services = child(app, WC_BUTTONW, L"전체 서비스", WS_TABSTOP | BS_AUTOCHECKBOX, all_services_button);
    app.service_source = child(app, WC_BUTTONW, L"출처 열기", WS_TABSTOP, service_source_button);
    app.service_links = child(app, WC_BUTTONW, L"종속 관계", WS_TABSTOP, service_links_button);
    app.file_audit = child(app, WC_BUTTONW, L"파일 검사", WS_TABSTOP, file_audit_button);
    app.target_filter = child(app, WC_BUTTONW, L"대상 전체", WS_TABSTOP, target_filter_button);
    app.startup_audit = child(app, WC_BUTTONW, L"변경 비교", WS_TABSTOP, startup_audit_button);
    app.startup_search = child(app, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, startup_search_edit);
    app.network_range = child(app, WC_BUTTONW, L"스캔 범위", WS_TABSTOP, network_range_button);
    app.network_name = child(app, WC_BUTTONW, L"이름 수정", WS_TABSTOP, network_name_button);
    app.network_detail = child(app, WC_BUTTONW, L"상세 스캔", WS_TABSTOP, network_detail_button);
    app.history_menu = child(app, WC_BUTTONW, L"히스토리", WS_TABSTOP, history_button);
    app.refresh = child(app, WC_BUTTONW, L"새로 고침", WS_TABSTOP, refresh_button);
    app.settings = child(app, WC_BUTTONW, L"설정", WS_TABSTOP, settings_button);
    app.list = child(app, WC_LISTVIEWW, L"", LVS_REPORT | LVS_ALIGNTOP | LVS_SHOWSELALWAYS | LVS_SHAREIMAGELISTS |
                                          WS_TABSTOP | WS_BORDER);
    app.detail = child(app, WC_EDITW, L"", ES_READONLY | ES_MULTILINE | ES_AUTOVSCROLL | WS_TABSTOP);
    app.status = child(app, WC_STATICW, L"", SS_ENDELLIPSIS | SS_CENTERIMAGE);
    if (!app.view || !app.edit || !app.stop || !app.remove || !app.restore || !app.refresh || !app.settings ||
        !app.list || !app.detail || !app.status || !app.history_menu || !app.install || !app.hide ||
        !app.uninstall || !app.program_scan || !app.program_force || !app.program_batch || !app.program_detail ||
        !app.program_trace || !app.all_services || !app.service_source || !app.service_links || !app.file_audit || !app.target_filter ||
        !app.startup_audit || !app.startup_search || !app.network_range || !app.network_name || !app.network_detail)
        return false;
    ListView_SetExtendedListViewStyle(app.list, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
    int saved[std::size(columns)]{};
    if (ui::read_setting_data(settings_key, L"ColumnWidths", saved, sizeof(saved)) ||
        ui::read_setting_data(settings_key, L"ColumnWidths", saved, sizeof(saved) - sizeof(int)))
        for (size_t i = 0; i < std::size(saved); ++i)
            if (saved[i] >= 24 && saved[i] <= 10000) app.column_widths[i] = saved[i];
    if (ui::read_setting_data(settings_key, L"ProgramColumnWidths", saved, sizeof(saved)))
        for (size_t i = 0; i < std::size(saved); ++i)
            if (saved[i] >= 24 && saved[i] <= 10000) app.program_widths[i] = saved[i];
    if (ui::read_setting_data(settings_key, L"NetworkColumnWidthsV2", saved, sizeof(saved))) {
        for (size_t i = 0; i < std::size(network_columns); ++i)
            if (saved[i] >= 24 && saved[i] <= 10000) app.network_widths[i] = saved[i];
    } else if (ui::read_setting_data(settings_key, L"NetworkColumnWidths", saved, sizeof(saved))) {
        constexpr int remapped[]{0, 3, 5, 6};
        for (size_t i = 0; i < std::size(remapped); ++i)
            if (saved[i] >= 24 && saved[i] <= 10000) app.network_widths[remapped[i]] = saved[i];
    }
    const bool currentWidths=ui::read_setting_data(settings_key,L"WifiWidthsV4",saved,sizeof(saved));
    if (currentWidths || ui::read_setting_data(settings_key,L"WifiWidthsV3",saved,sizeof(saved)) ||
        ui::read_setting_data(settings_key,L"WifiWidthsV2",saved,sizeof(saved)) ||
        ui::read_setting_data(settings_key,L"WifiWidths",saved,sizeof(saved))) {
        for (size_t i=0;i<std::size(saved);++i) {
            if (saved[i]<24 || saved[i]>10000) continue;
            if (!currentWidths && i==3 && saved[i]==252) continue;
            if (!currentWidths && (i==2 || i==3 || i==5) && saved[i]<app.wifi_widths[i]) continue;
            app.wifi_widths[i]=saved[i];
        }
    }
    const DWORD impact_width = ui::read_setting(settings_key, L"ServiceImpactWidth", 100);
    if (impact_width >= 24 && impact_width <= 10000) app.service_impact_width = static_cast<int>(impact_width);
    for (int i = 0; i < static_cast<int>(std::size(columns)); ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT | LVCF_WIDTH;
        column.pszText = const_cast<LPWSTR>(columns[i]);
        column.cx = app.column_widths[i];
        ListView_InsertColumn(app.list, i, &column);
    }
    app.toolbar.attach(app.window, app.ui, L"FW3 SystemInfo\\Toolbar");
    appearance(app, GetDpiForWindow(app.window));
    ui::set_tool_button_active(app.view, true);
    ui::add_tooltip(app.refresh, L"새로 고침 (F5) · 내부망 스캔 중에는 취소");
    ui::add_tooltip(app.history_menu, L"정지·삭제·백업 히스토리");
    ui::add_tooltip(app.settings, L"설정");
    ui::add_tooltip(app.stop, L"자동 시작 정지");
    ui::add_tooltip(app.hide, L"목록에서 숨기거나 히스토리에서 다시 표시");
    ui::add_tooltip(app.remove, L"등록을 삭제하고 복원용 백업 저장");
    ui::add_tooltip(app.install, L"로컬 MSI 또는 EXE 설치 파일 열기");
    ui::add_tooltip(app.uninstall, L"선택한 프로그램의 제거 도구 실행");
    ui::add_tooltip(app.program_scan, L"선택한 프로그램의 파일과 레지스트리 스캔");
    ui::add_tooltip(app.program_batch, L"목록에 표시된 모든 프로그램의 연결 스캔 · 실행 중에는 취소");
    ui::add_tooltip(app.program_detail, L"MSI 파일, 레지스트리 참조, 바로가기와 설치 추적 기록 검색");
    ui::add_tooltip(app.program_trace, L"설치 파일을 선택하고 실시간으로 기록 · 기록 완료를 누르면 지금까지의 기록 저장");
    ui::add_tooltip(app.program_force, L"연결 스캔 후 전체 또는 선택 삭제");
    ui::add_tooltip(app.all_services, L"수동 시작 및 사용 안 함 서비스까지 표시");
    ui::add_tooltip(app.service_source, L"선택한 서비스의 평가 근거 문서를 브라우저에서 열기");
    ui::add_tooltip(app.service_links, L"선택한 서비스에 필요한 항목과 이 서비스에 의존하는 항목 조회");
    ui::add_tooltip(app.file_audit, L"선택한 파일 또는 현재 목록의 파일 서명 검사");
    ui::add_tooltip(app.target_filter, L"실행 대상의 확인 상태로 현재 목록 필터링");
    ui::add_tooltip(app.startup_audit, L"시작 항목 기준 저장 및 현재 등록과 비교");
    SendMessageW(app.startup_search, EM_SETLIMITTEXT, 1024, 0);
    SendMessageW(app.startup_search, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"시작 항목 검색"));
    ui::add_tooltip(app.startup_search, L"이름, 실행 명령 또는 경로 검색 (Ctrl+F)");
    ui::add_tooltip(app.network_range, L"장비를 찾을 내부망 IPv4 범위 지정");
    ui::add_tooltip(app.network_name, L"선택한 장비의 SystemInfo 표시 이름 저장");
    ui::add_tooltip(app.network_detail, L"선택한 장비에서 지정한 TCP 및 UDP 포트 확인");
    enable_commands(app);
    return true;
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->window = window;
    }
    if (!app) return DefWindowProcW(window, message, wp, lp);
    switch (message) {
    case WM_CREATE: return create_children(*app) ? 0 : -1;
    case WM_GETMINMAXINFO: {
        auto* size = reinterpret_cast<MINMAXINFO*>(lp);
        size->ptMinTrackSize = {app->ui.px(395), app->ui.px(285)};
        return 0;
    }
    case WM_SIZE:
    case ui::toolbar_rows_changed:
        if (app->list) layout(*app);
        return 0;
    case WM_DPICHANGED:
        ui::apply_dpi_rect(window, *reinterpret_cast<RECT*>(lp));
        appearance(*app, HIWORD(wp));
        return 0;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        if (app->list) appearance(*app, GetDpiForWindow(window));
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case startup_search_focus:
            if (startup_page(app->page)) {
                SetFocus(app->startup_search);
                SendMessageW(app->startup_search, EM_SETSEL, 0, -1);
            }
            return 0;
        case startup_search_edit:
            if (HIWORD(wp) == EN_CHANGE) SetTimer(window, startup_search_timer, 120, nullptr);
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) InvalidateRect(window, nullptr, FALSE);
            return 0;
        case view_button: change_view(*app); return 0;
        case history_button: change_history_view(*app); return 0;
        case stopped_view: case deleted_view: case backup_view:
            select_view(*app, LOWORD(wp));
            return 0;
        case edit_button: edit_selected(*app); return 0;
        case stop_button: stop_selected(*app); return 0;
        case delete_button: remove_selected(*app); return 0;
        case restore_button: restore_selected(*app); return 0;
        case hide_button: change_visibility(*app); return 0;
        case network_range_button: case network_name_button: case network_detail_button:
            network_command(*app, LOWORD(wp));
            return 0;
        case refresh_button:
            if (app->page == system_cleanup_view) return 0;
            if (app->page==wifi_view) {
                if (busy(*app)) return 0;
                app->worker=std::jthread([app,window] {
                    auto result=std::make_unique<Response>();
                    try { result->wireless=wifi::scan(); }
                    catch (const Failure& e) { result->error=e.message; }
                    catch (...) { result->error=L"WiFi 검색 실패"; }
                    post_response(*app,window,std::move(result));
                });
                SetWindowTextW(app->status,L"주변 WiFi 검색 중…");
                enable_commands(*app);
                return 0;
            }
            if (app->page == network_view) {
                network_command(*app, refresh_button);
                return 0;
            }
            if (startup_page(app->page) || (in_history(*app) && app->page != hidden_view))
                invalidate_startup_inventories(*app);
            run_job(*app);
            return 0;
        case settings_button: settings(*app); return 0;
        case all_services_button:
            if (!busy(*app) && app->page == service_view) {
                app->show_all_services = SendMessageW(app->all_services, BM_GETCHECK, 0, 0) == BST_CHECKED;
                run_job(*app);
            }
            return 0;
        case file_audit_button:
            if (!busy(*app) && startup_page(app->page) && !app->visible.empty()) {
                const auto* entry = entry_at(*app, single_selection(*app));
                UINT command;
                if (entry && entry->target.health == Health::present)
                    command = popup(*app, app->file_audit,
                        {{file_audit_selected, L"선택 파일 서명 및 SHA-256"}, {file_audit_listing, L"현재 목록의 파일 서명 검사"},
                         {file_reveal, L"대상 파일 위치 열기"}, {startup_registration, L"등록 위치 보기"}},
                        0, {});
                else if (entry) command = popup(*app, app->file_audit,
                    {{file_audit_listing, L"현재 목록의 파일 서명 검사"}, {startup_registration, L"등록 위치 보기"}}, 0, {});
                else command = popup(*app, app->file_audit, {{file_audit_listing, L"현재 목록의 파일 서명 검사"}}, 0, {});
                if (command == file_audit_selected) show_file_audit(window, app->theme, entry->target.path);
                if (command == file_reveal) reveal_startup_target(window, entry->target.path);
                if (command == startup_registration) show_startup_registration(window, app->theme, entry->id);
                if (command == file_audit_listing) {
                    std::vector<Entry> entries;
                    entries.reserve(app->visible.size());
                    for (const auto index : app->visible) entries.push_back(startup_inventory(*app).entries[index]);
                    show_startup_file_audit(window, app->theme, std::move(entries));
                }
            }
            return 0;
        case startup_audit_button:
            if (!busy(*app) && startup_page(app->page)) {
                const auto command = popup(*app, app->startup_audit,
                    {{startup_capture, L"현재 항목을 기준으로 저장…"}, {startup_compare, L"저장된 기준과 비교"}}, 0, {});
                if (command == startup_compare) show_startup_audit(window, app->theme, false);
                if (command == startup_capture &&
                    MessageBoxW(window, L"현재 시작 항목을 새 비교 기준으로 저장하시겠습니까? 이전 기준은 교체됩니다.",
                        L"시작 항목 변경 비교", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES)
                    show_startup_audit(window, app->theme, true);
            }
            return 0;
        case target_filter_button:
            if (!busy(*app) && startup_page(app->page)) {
                const auto active = !app->target_health_filter ? target_all :
                    *app->target_health_filter == Health::missing ? target_missing : target_unknown;
                const auto filter = popup(*app, app->target_filter,
                    {{target_all, L"대상 전체"}, {target_missing, L"누락된 대상"}, {target_unknown, L"판정 보류"}},
                    active, {});
                if (filter) {
                    if (filter == target_all) app->target_health_filter.reset();
                    else app->target_health_filter = filter == target_missing ? Health::missing : Health::unknown;
                    SetWindowTextW(app->target_filter, filter == target_all ? L"대상 전체" :
                        filter == target_missing ? L"대상 누락" : L"판정 보류");
                    fill_list(*app);
                    status_text(*app);
                }
            }
            return 0;
        case service_source_button:
            if (!busy(*app) && app->page == service_view) {
                const auto* entry = entry_at(*app, single_selection(*app));
                if (entry && entry->service_details && !entry->service_details->advice.source.empty()) {
                    const Text source(entry->service_details->advice.source);
                    if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", source.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
                        MessageBoxW(window, L"근거 문서를 열 수 없습니다.", L"서비스 정보", MB_OK | MB_ICONERROR);
                }
            }
            return 0;
        case service_links_button:
            if (!busy(*app) && app->page == service_view) {
                const auto* entry = entry_at(*app, single_selection(*app));
                if (entry) show_service_links(window, app->theme, entry->id);
            }
            return 0;
        case program_batch_button: batch_scan(*app); return 0;
        case install_button: case uninstall_button: case program_scan_button: case program_force_button:
        case program_detail_button: case program_trace_button:
            program_action(*app, LOWORD(wp));
            return 0;
        }
        break;
    case WM_NOTIFY: {
        const auto* hdr = reinterpret_cast<NMHDR*>(lp);
        if (hdr->hwndFrom == app->cleanup && app->page == system_cleanup_view) {
            if (hdr->code == LVN_ITEMACTIVATE) {
                const int item = reinterpret_cast<const NMITEMACTIVATE*>(lp)->iItem;
                if (item >= 0 && static_cast<size_t>(item) < std::size(cleanup_tools)) {
                    const auto& tool = cleanup_tools[item];
                    tool.open(window, app->theme);
                    if (tool.icon == task_cleanup_icon) app->startup_inventories[task_view - run_view].reset();
                }
            }
            return 0;
        }
        if (app->page == system_cleanup_view) break;
        const bool programs = app->page == program_view;
        if (app->page == service_view && hdr->code == HDN_ENDTRACKW && hdr->hwndFrom == ListView_GetHeader(app->list) &&
            reinterpret_cast<const NMHEADERW*>(lp)->iItem == date_column) {
            int widths[std::size(columns)]{};
            widths[date_column] = app->service_impact_width;
            if (ui::report_column_resize(app->ui, app->list, *hdr, widths, std::size(widths))) {
                app->service_impact_width = widths[date_column];
                (void)ui::write_setting(settings_key, L"ServiceImpactWidth", static_cast<DWORD>(app->service_impact_width));
            }
            return 0;
        }
        const bool network_page = app->page == network_view;
        auto& widths = app->page==wifi_view ? app->wifi_widths : network_page ? app->network_widths : programs ? app->program_widths : app->column_widths;
        if (ui::report_column_resize(app->ui, app->list, *hdr, widths,
                network_page ? std::size(network_columns) : std::size(widths))) {
            ui::write_setting_data(settings_key, app->page==wifi_view ? L"WifiWidthsV4" : network_page ? L"NetworkColumnWidthsV2" :
                programs ? L"ProgramColumnWidths" : L"ColumnWidths", widths, sizeof(widths));
            return 0;
        }
        if (hdr->hwndFrom != app->list) break;
        if (hdr->code == NM_CUSTOMDRAW) {
            auto& draw = *reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
            if (app->updating) return CDRF_DODEFAULT;
            if (app->page==wifi_view && draw.dwItemType==LVCDI_ITEM) {
                if (draw.nmcd.dwDrawStage==CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
                if (draw.nmcd.dwDrawStage==(CDDS_ITEMPREPAINT|CDDS_SUBITEM) && draw.iSubItem==2)
                    return paint_channels(*app,draw);
            }
            const auto group_drawing = !section_titles(app->page).empty() ?
                ui::draw_report_groups(app->ui, draw) : CDRF_DODEFAULT;
            if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) return group_drawing | CDRF_NOTIFYITEMDRAW;
            if (draw.dwItemType == LVCDI_ITEM) {
                const int row = static_cast<int>(draw.nmcd.dwItemSpec);
                const auto* entry = entry_at(*app, row);
                const auto* backup = backup_at(*app, row);
                if ((entry && entry->differs) || (backup && backup->review == Review::differs))
                    return ui::emphasize_report_row(app->ui, draw);
            }
            return group_drawing;
        }
        if (sort_for(*app).click(app->list, *hdr)) {
            fill_list(*app);
        } else if (hdr->code == LVN_ITEMCHANGED && !app->updating && !app->selection_pending) {
            const auto& change = *reinterpret_cast<const NMLISTVIEW*>(lp);
            if ((change.uChanged & LVIF_STATE) && ((change.uOldState ^ change.uNewState) & (LVIS_SELECTED | LVIS_FOCUSED)))
                app->selection_pending = PostMessageW(window, selection_message, 0, 0) != FALSE;
        }
        return 0;
    }
    case selection_message:
        app->selection_pending = false;
        if (app->page != system_cleanup_view) show_details(*app);
        return 0;
    case WM_TIMER:
        if (wp == startup_search_timer) {
            KillTimer(window, startup_search_timer);
            wchar_t query[1025]{};
            GetWindowTextW(app->startup_search, query, static_cast<int>(std::size(query)));
            app->startup_query = query;
            if (startup_page(app->page) && !busy(*app)) {
                fill_list(*app);
                status_text(*app);
            }
            return 0;
        }
        break;
    case WM_CTLCOLOREDIT:
        if (reinterpret_cast<HWND>(lp) == app->startup_search)
            return reinterpret_cast<LRESULT>(ui::edit_colors(app->ui, reinterpret_cast<HDC>(wp)));
        break;
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto control = reinterpret_cast<HWND>(lp);
        if (control == app->detail) return reinterpret_cast<LRESULT>(ui::edit_colors(app->ui, dc));
        SetTextColor(dc, app->ui.colors().muted);
        SetBkColor(dc, app->ui.colors().surface);
        return reinterpret_cast<LRESULT>(app->ui.surface_brush());
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        ui::fill(dc, client, app->ui.colors().surface);
        const int row = app->ui.px(ui::metrics::toolbarRow);
        for (unsigned i = 0; i < app->toolbar.rows(); ++i) {
            const LONG top = i * row;
            ui::paint_toolbar(dc, {0, top, client.right, top + row}, app->ui, {});
        }
        app->toolbar.paint(dc);
        if (app->page==wifi_view) paint_wifi(*app,dc);
        if (startup_page(app->page) && IsWindowVisible(app->startup_search)) {
            RECT field{};
            GetWindowRect(app->startup_search, &field);
            MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&field), 2);
            field.left -= app->ui.px(26);
            field.right += app->ui.px(6);
            field.top -= app->ui.px(4);
            field.bottom += app->ui.px(4);
            ui::paint_toolbar_field(dc, field, app->ui, GetFocus() == app->startup_search, true);
        }
        EndPaint(window, &paint);
        return 0;
    }
    case batch_progress_message:
        if (app->batch_running && !app->worker.get_stop_token().stop_requested()) {
            const auto progress = L"일괄 스캔 중 · " + std::to_wstring(wp) + L" / " + std::to_wstring(lp);
            SetWindowTextW(app->status, progress.c_str());
        }
        return 0;
    case uninstall_wait_message:
        SetWindowTextW(app->status, L"일반 제거 도구 종료 대기 중…");
        return 0;
    case network_progress_message:
        if (app->page == network_view && busy(*app) && !app->worker.get_stop_token().stop_requested()) {
            const auto progress = L"포트 확인 중 · " + std::to_wstring(wp) + L" / " + std::to_wstring(lp);
            SetWindowTextW(app->status, progress.c_str());
        }
        return 0;
    case install_wait_message:
        if (app->trace_running && !app->worker.get_stop_token().stop_requested()) {
            const auto status = L"실시간 설치 추적 중 · 파일 이벤트 " + std::to_wstring(wp) +
                L"개 · 레지스트리 이벤트 " + std::to_wstring(lp) + L"개";
            SetWindowTextW(app->status, status.c_str());
        }
        return 0;
    case ready_message: {
        if (!busy(*app)) return 0;
        const bool cancelled = app->worker.get_stop_token().stop_requested();
        app->worker.join();
        auto result = std::move(app->completed);
        if (!result) return 0;
        if (app->closing) {
            DestroyWindow(window);
            return 0;
        }
        if (app->page==wifi_view) {
            if (result->wireless) app->wireless=std::move(*result->wireless);
            fill_list(*app);
            status_text(*app,result->error.empty() ? L"검색 완료" : L"검색 실패");
            if (!result->error.empty()) MessageBoxW(window,result->error.c_str(),L"WiFi Map",MB_ICONERROR);
            return 0;
        }
        if (app->page == network_view) {
            if (result->network_results) app->network_results = std::move(*result->network_results);
            SetWindowTextW(app->refresh, L"새로 고침");
            (void)ui::style_tool_button(app->refresh, app->ui, ui::ToolIcon::refresh, ui::ToolLabel::iconOnly);
            fill_list(*app);
            Text status = cancelled ? L"스캔 취소됨" : result->error.empty() ? L"스캔 완료" : L"스캔 실패";
            if (result->network_ports_saved)
                status += L" · " + std::to_wstring(result->network_ports_saved) + L"개 장비 저장";
            status_text(*app, status);
            if (!result->error.empty())
                MessageBoxW(window, result->error.c_str(), network_title, MB_OK | MB_ICONERROR);
            return 0;
        }
        if (app->trace_running) {
            app->trace_running = false;
            SetWindowTextW(app->program_trace, L"설치 추적");
        }
        if (app->active_search != SearchMode::basic) {
            const bool force = app->active_search == SearchMode::forced;
            app->active_search = SearchMode::basic;
            SetWindowTextW(force ? app->program_force : app->program_detail, force ? L"강제 제거" : L"상세 검색");
            if (cancelled) {
                result->program_scan.reset();
                result->program_force.reset();
                result->message = L"상세 검색을 취소했습니다.";
            }
        }
        if (result->hidden_items) app->hidden_items = std::move(*result->hidden_items);
        if (result->visibility_only) {
            if (result->error.empty()) app->visibility_warnings.clear();
        } else if (app->page == hidden_view) {
            app->visibility_warnings = std::move(result->inventory.warnings);
        } else if (app->page == program_view) {
            if (app->batch_running) {
                app->batch_running = false;
                SetWindowTextW(app->program_batch, L"일괄 스캔");
                size_t failed = 0, warned = 0;
                for (auto& summary : result->batch_results) {
                    if (!summary.error.empty()) ++failed;
                    else if (!summary.warnings.empty()) ++warned;
                    app->measured.insert_or_assign(summary.id, std::move(summary));
                }
                result->message = cancelled ? L"일괄 스캔 취소" : result->error.empty() ? L"일괄 스캔 완료" : L"일괄 스캔 중단";
                result->message += L"   ·   처리 " + std::to_wstring(result->batch_results.size()) + L"개";
                if (failed) result->message += L"   ·   실패 " + std::to_wstring(failed) + L"개";
                if (warned) result->message += L"   ·   참고 " + std::to_wstring(warned) + L"개";
            } else if (result->refresh_programs) {
                app->programs = std::move(result->programs);
                if (result->program_force) app->measured.erase(result->program_force->scan.id);
            } else if (result->program_scan || result->program_force) {
                const auto& scan = result->program_force ? result->program_force->scan : *result->program_scan;
                app->measured[scan.id] = {scan.id, scan.name, scan.bytes, scan.file_count, scan.registry.size(), scan.warnings};
            } else if (!result->scan_requested) {
                app->programs = std::move(result->programs);
                for (auto& warning : result->inventory.warnings) app->programs.warnings.push_back(std::move(warning));
                app->measured.clear();
            }
        } else if (in_history(*app)) {
            app->backups = std::move(result->backups);
            app->history_warnings = std::move(result->inventory.warnings);
        } else if (startup_page(app->page)) {
            app->startup_inventories[app->page - run_view] = std::move(result->inventory);
        }
        fill_list(*app);
        if (result->return_to_list) SetFocus(app->list);
        status_text(*app, result->show_result ? View{} : View(result->message));
        if (!result->error.empty())
            MessageBoxW(window, result->error.c_str(), L"FW3 SystemInfo", MB_OK | MB_ICONERROR);
        else if (result->show_result)
            MessageBoxW(window, result->message.c_str(), L"프로그램 설치/제거", MB_OK | MB_ICONINFORMATION);
        if (result->awaiting_uninstall) {
            auto& before = *result->awaiting_uninstall;
            const auto prompt = before.program.name + L"\n\n제거 도구에서 제거가 끝난 뒤 ‘예’를 누르면 남은 항목을 확인합니다. 확인을 건너뛰려면 ‘아니요’를 누르세요.";
            if (MessageBoxW(window, prompt.c_str(), L"일반 제거 완료 확인", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES) {
                auto program = before.program;
                review_uninstall(*app, std::move(program), std::move(before));
            }
        }
        if (result->program_scan) show_program_links(window, app->theme, *result->program_scan);
        if (result->program_force) {
            auto& plan = *result->program_force;
            if (plan.leftovers && plan.scan.files.empty() && plan.scan.registry.empty()) {
                auto summary = plan.program.name + L"\n\n이전 스캔에서 찾은 항목 중 남아 있는 연결이 없습니다.";
                if (!plan.scan.warnings.empty()) summary += L"\n\n스캔 참고 " + std::to_wstring(plan.scan.warnings.size()) +
                    L"건 · " + plan.scan.warnings.back();
                MessageBoxW(window, summary.c_str(), L"일반 제거 후 확인", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (auto selection = show_program_removal(window, app->theme, plan)) {
                run_job(*app, [plan = std::move(plan), selection = std::move(*selection)] {
                    return force_summary(force_remove_program(plan, selection));
                }, {}, SearchMode::basic, true, true);
            }
        }
        return 0;
    }
    case WM_CLOSE:
        if (busy(*app)) {
            app->closing = true;
            app->worker.request_stop();
            ShowWindow(window, SW_HIDE);
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    try {
        if (!elevated()) return ERROR_ELEVATION_REQUIRED;
    } catch (const Failure& error) { return static_cast<int>(error.code); }
    (void)ui::enable_per_monitor_dpi();
    INITCOMMONCONTROLSEX controls{sizeof controls, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
    if (!InitCommonControlsEx(&controls)) return 1;
    App app;
    app.theme = ui::read_setting(settings_key, L"Theme", 0) ? ui::Theme::dark : ui::Theme::light;
    WNDCLASSEXW wc{sizeof wc};
    wc.hInstance = instance;
    wc.lpfnWndProc = window_proc;
    wc.lpszClassName = L"FW3.SystemInfo";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(icon_resource));
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(icon_resource), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (!RegisterClassExW(&wc)) return 1;
    const UINT dpi = GetDpiForSystem();
    HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"FW3 SystemInfo",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        ui::scale(1020, dpi), ui::scale(650, dpi), nullptr, nullptr, instance, &app);
    if (!window) return 1;
    ui::show_window(window, settings_key, show);
    SetFocus(app.list);
    run_job(app);
    ACCEL keys[]{{FVIRTKEY, VK_F5, refresh_button}, {FVIRTKEY | FCONTROL, 'F', startup_search_focus}};
    const HACCEL accelerator = CreateAcceleratorTableW(keys, static_cast<int>(std::size(keys)));
    MSG message{};
    int result = 0;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if ((accelerator && TranslateAcceleratorW(window, accelerator, &message)) ||
            (message.message == WM_KEYDOWN && message.wParam == VK_TAB &&
             IsDialogMessageW(window, &message))) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (accelerator) DestroyAcceleratorTable(accelerator);
    if (app.worker.joinable()) app.worker.join();
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}

