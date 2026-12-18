#include "Fw3Ui.hpp"
#include "Fw3Tabs.hpp"
#include "Fw3Toast.hpp"
#include "control.hpp"
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <wincred.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

namespace ui=fw3::ui;
namespace {
constexpr UINT taskComplete=WM_APP+1;
constexpr UINT_PTR devicePoll=101;
constexpr ULONGLONG resultLifetimeMs=5000;
constexpr std::wstring_view accountSessions=L"account-sessions";
enum Id {startId=100,stopId,restartId,logsId,statusId,themeId,executeId,keyId,hostsId,operationId,connectId,rowsId,
    disableAccountId,stageReleaseId,applyReleaseId,translationProviderId,removeCredentialId,serviceChoiceId,
    translationStartId,translationStopId,initializeId,backupNextId,connectionSettingsId,fieldId=200,pageId=230};
enum Field {address,port,identity,knownHosts,hostKeyAlias,admin,password,first,second,third};
enum class Page { overview, users, sessions, history, backup, settings };
enum class ServiceState { unknown, running, stopped, changing };
constexpr std::wstring_view serviceCommands[]{L"start",L"stop",L"restart"};
constexpr const wchar_t* pageNames[]{L"개요",L"사용자",L"세션",L"기록",L"백업",L"설정"};
constexpr ui::ToolIcon pageIcons[]{ui::ToolIcon::home,ui::ToolIcon::person,ui::ToolIcon::clock,
    ui::ToolIcon::history,ui::ToolIcon::archive,ui::ToolIcon::settings};
constexpr const wchar_t* systemGroups[]{L"장치",L"CPU",L"메모리",L"서버 프로세스",L"저장 장치",L"GPU",L"온도"};
constexpr ui::ToolIcon systemGroupIcons[]{ui::ToolIcon::info,ui::ToolIcon::processor,ui::ToolIcon::memory,
    ui::ToolIcon::terminal,ui::ToolIcon::database,ui::ToolIcon::graphicsCard,ui::ToolIcon::temperature};
constexpr const char* logKeys[]{"reads","writes","clientErrors","serverErrors","interrupted"};
constexpr const wchar_t* logNames[]{L"정상 조회 요청",L"정상 변경 요청",L"요청 오류 (4xx)",L"서버 오류 (5xx)",L"연결이 끊긴 요청"};
struct Operation {
    const wchar_t* label;
    const wchar_t* command;
    std::array<const wchar_t*,3> fields{};
    int secret{-1};
    Page page{Page::settings};
    const wchar_t* hint{};
    bool automatic{};
    ui::ToolIcon icon{ui::ToolIcon::settings};
};
using ui::ToolIcon;
constexpr Operation actions[]{
    {L"서버 상태",L"status",{},-1,Page::overview,nullptr,true,ToolIcon::info},
    {L"시스템 상태",L"system-status",{},-1,Page::overview,nullptr,true,ToolIcon::processor},
    {L"서버 코드",L"release-list",{},-1,Page::overview,
        L"코드 적용·복원 시 서버가 다시 시작됩니다. 운영 데이터는 별도 경로에 있습니다.",true,ToolIcon::files},
    {L"계정 목록",L"accounts",{},-1,Page::users,nullptr,true,ToolIcon::addressBook},
    {L"계정 추가",L"create-account",{L"계정",L"표시 이름",L"임시 비밀번호 (6–128자)"},2,Page::users,nullptr,false,ToolIcon::add},
    {L"활성 상태 변경",L"update-account",{L"계정 ID"},-1,Page::users,nullptr,false,ToolIcon::visible},
    {L"비밀번호 초기화",L"reset-password",{L"계정 ID",L"임시 비밀번호 (6–128자)"},1,Page::users,nullptr,false,ToolIcon::lock},
    {L"모든 세션 해제",L"revoke-user",{L"계정 ID"},-1,Page::users,nullptr,false,ToolIcon::close},
    {L"활성 세션",L"sessions",{},-1,Page::sessions,nullptr,true,ToolIcon::clock},
    {L"세션 해제",L"drop-session",{L"세션 ID"},-1,Page::sessions,nullptr,false,ToolIcon::close},
    {L"인증 감사 기록",L"audit",{},-1,Page::history,nullptr,true,ToolIcon::history},
    {L"서버 로그",L"logs",{},-1,Page::history,nullptr,true,ToolIcon::terminal},
    {L"로그 설정",L"configure-logs",{},-1,Page::history,nullptr,false,ToolIcon::settings},
    {L"서비스 설정",L"services",{},-1,Page::settings,nullptr,true,ToolIcon::settings},
    {L"회사 로고",L"company-logo",{},-1,Page::settings,L"파일을 선택하면 회사 로고가 바로 변경됩니다. PNG, JPEG, WebP · 최대 2 MiB"},
    {L"기기 승인",L"devices",{},-1,Page::settings,nullptr,false,ToolIcon::shield},
    {L"접속 범위·포트",L"network",{L"127.0.0.1 또는 0.0.0.0",L"HTTPS 포트"},-1,Page::settings,L"서버를 중지한 뒤 접속 설정을 변경하세요."},
    {L"Continuity 설정",L"continuity-configure",{L"HTTPS 주소",L"릴레이 토큰 (동일 주소는 생략 가능)",L"TLS 지문 (생략 시 유지)"},1,Page::settings,L"주소를 비워 두면 서버에 내부 저장합니다."},
    {L"STUN 설정",L"stun-configure",{L"STUN URL (쉼표로 구분)"},-1,Page::settings,L"주소를 비워 두면 STUN 연결을 해제합니다."},
    {L"TURN 설정",L"turn-configure",{L"TURN URL (쉼표로 구분)",L"공유 비밀 (생략 시 유지)",L"수명 (초, 생략 시 유지)"},1,Page::settings,L"주소를 비워 두면 TURN 연결을 해제합니다."},
    {L"서버 번역",L"translation-configure",{L"번역 공급자",L"새 API 키"},1,Page::settings,
        L"새 키를 입력하지 않으면 선택한 공급자의 등록된 키를 유지합니다.",false,ToolIcon::settings},
    {L"로컬 백업 목록",L"backups",{},-1,Page::backup,nullptr,true,ToolIcon::archive},
    {L"백업 만들기",L"backup",{},-1,Page::backup,L"서버를 중지한 뒤 백업을 실행하세요.",false,ToolIcon::save},
    {L"백업 검증",L"verify-backup",{L"백업 ID"},-1,Page::backup,nullptr,false,ToolIcon::shield},
    {L"백업 복원",L"restore-backup",{L"백업 ID"},-1,Page::backup,L"복원 데이터는 별도 경로에 저장됩니다.",false,ToolIcon::restore},
    {L"공유 폴더 설정",L"remote-backup-connect",{L"서버에 마운트된 공유 폴더의 절대 경로"},-1,Page::backup,nullptr,false,ToolIcon::settings},
    {L"공유 폴더 백업",L"remote-backup-create",{},-1,Page::backup,L"서버를 중지한 뒤 공유 폴더에 백업합니다.",false,ToolIcon::save},
    {L"공유 폴더 복원",L"remote-backup-restore",{L"스냅샷 ID"},-1,Page::backup,L"목록에서 스냅샷을 선택하면 별도 경로로 복원할 수 있습니다.",false,ToolIcon::restore},
    {L"HTTPS 백업 설정",L"push-backup-connect",{L"수신 서버 HTTPS 주소",L"TLS 지문",L"수신 서버 토큰"},2,Page::backup,nullptr,false,ToolIcon::settings},
    {L"자동 백업 설정",L"push-backup-schedule",{L"백업 주기 (분, 0이면 끄기)"},-1,Page::backup,L"서버가 실행 중일 때 HTTPS로 백업합니다.",false,ToolIcon::clock},
    {L"HTTPS 백업 실행",L"push-backup-run",{},-1,Page::backup,L"백업은 백그라운드에서 실행됩니다. 상태를 보려면 새로 고침하세요.",false,ToolIcon::play},
    {L"HTTPS 백업 복원",L"push-backup-restore",{L"스냅샷 ID"},-1,Page::backup,L"목록에서 스냅샷을 선택하면 별도 경로로 복원할 수 있습니다.",false,ToolIcon::restore}
};
constexpr std::wstring_view serviceSections[]{L"network",L"continuity-configure",L"stun-configure",L"turn-configure"};
std::wstring text(HWND handle){
    const int length=GetWindowTextLengthW(handle);
    std::wstring value(static_cast<size_t>(length)+1,L'\0');
    GetWindowTextW(handle,value.data(),length+1);
    value.resize(static_cast<size_t>(length));
    return value;
}
void update_text(HWND control,const wchar_t* label){
    if(text(control)!=label) SetWindowTextW(control,label);
}
void set_visible(HWND control,bool visible){
    if(((GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE)!=0)!=visible)
        ShowWindow(control,visible?SW_SHOW:SW_HIDE);
}
ServiceState read_service_state(std::wstring_view response){
    const auto first=response.substr(0,response.find_first_of(L";\r\n"));
    if(first.starts_with(L"finish: ") || first.find(L", want ")!=std::wstring_view::npos) return ServiceState::changing;
    if(first.starts_with(L"run: ")) return ServiceState::running;
    if(first.starts_with(L"down: ")) return ServiceState::stopped;
    return ServiceState::unknown;
}
const wchar_t* service_label(ServiceState service){
    switch(service){
    case ServiceState::running: return L"실행 중";
    case ServiceState::stopped: return L"중지";
    case ServiceState::changing: return L"상태 전환 중";
    default: return L"확인 불가";
    }
}
std::string json_urls(std::wstring_view list){
    std::string result="[";
    while(!list.empty()){
        const auto end=list.find(L',');
        const auto item=list.substr(0,end);
        const auto begin=item.find_first_not_of(L" \t");
        if(begin!=std::wstring_view::npos){
            if(result.size()>1) result+=',';
            result+=nexus::json_string(item.substr(begin,item.find_last_not_of(L" \t")-begin+1));
        }
        if(end==std::wstring_view::npos) break;
        list.remove_prefix(end+1);
    }
    return result+']';
}
namespace json=winrt::Windows::Data::Json;
json::JsonArray read_array(std::wstring_view value){
    json::JsonValue parsed{nullptr};
    if(!json::JsonValue::TryParse(winrt::hstring(value),parsed) || parsed.ValueType()!=json::JsonValueType::Array)
        return nullptr;
    return parsed.GetArray();
}
std::wstring json_text(const json::JsonObject& object,const wchar_t* key){
    const auto field=object.GetNamedValue(key,nullptr);
    return field && field.ValueType()==json::JsonValueType::String?std::wstring(field.GetString()):std::wstring{};
}
std::wstring join_addresses(const json::JsonArray& addresses){
    std::wstring joined;
    for(const auto& address:addresses){
        if(address.ValueType()!=json::JsonValueType::String) continue;
        if(!joined.empty()) joined+=L", ";
        joined+=std::wstring(address.GetString());
    }
    return joined;
}
const wchar_t* request_error(std::wstring_view detail){
    constexpr std::pair<std::wstring_view,const wchar_t*> messages[]{
        {L"INVALID_CREDENTIALS",L"Nexus 관리자 아이디와 비밀번호를 확인하세요."},
        {L"COMPANY_LOGO_INVALID",L"유효한 PNG, JPEG 또는 WebP 이미지를 선택하세요. 최대 2 MiB, 1,600만 화소입니다."},
        {L"REMOTE_BACKUP_CONFIG_REQUIRED",L"먼저 원격 백업 연결을 설정하세요."},
        {L"SERVER_NOT_RUNNING",L"HTTPS 백업을 사용하려면 서버를 시작하세요."},
        {L"CERTIFICATE_UNTRUSTED",L"백업 수신 서버의 TLS 지문을 확인하세요."},
        {L"ADMIN_REQUIRED",L"서버 관리 권한이 있는 Nexus 계정으로 접속하세요."},
        {L"PASSWORD_CHANGE_REQUIRED",L"Nexus에서 임시 비밀번호를 변경한 뒤 접속하세요."},
        {L"LOGIN_RATE_LIMITED",L"로그인 시도가 너무 많습니다. 5분 뒤 다시 시도하세요."},
        {L"ADMIN_PROTECTED",L"관리자 계정은 이 작업으로 변경할 수 없습니다."},
        {L"USER_NOT_FOUND",L"계정 목록을 새로 고친 뒤 대상을 다시 선택하세요."},
        {L"USERNAME_EXISTS",L"이미 사용 중인 계정입니다. 다른 계정 이름을 입력하세요."},
        {L"USERNAME_INVALID",L"계정은 영문, 숫자, 점, 밑줄, 하이픈으로 3–64자를 입력하세요."},
        {L"PASSWORD_LENGTH",L"임시 비밀번호를 6–128자로 입력하세요."},
        {L"STOP_SERVER_FIRST",L"서버를 중지한 뒤 다시 시도하세요."},
        {L"SERVER_ROOT_BUSY",L"서버가 데이터를 사용 중입니다. 중지한 뒤 다시 시도하세요."},
        {L"CONTINUITY_CONFIG_INVALID",L"Continuity 주소와 인증 정보를 확인하세요."},
        {L"TRANSLATION_REQUEST_INVALID",L"번역 공급자와 API 키를 확인하세요."},
        {L"ICE_CONFIG_INVALID",L"STUN 또는 TURN 주소와 설정 값을 확인하세요."},
        {L"NETWORK_INVALID",L"접속 범위와 HTTPS 포트(1024–65535)를 확인하세요."},
        {L"SSH_HOST_KEY_ALIAS_INVALID",L"SSH 키 이름은 영문 또는 숫자로 시작하고 점·밑줄·하이픈을 포함해 120자 이내로 입력하세요."},
        {L"REMOTE HOST IDENTIFICATION HAS CHANGED",L"SSH 서버 키가 변경됐습니다. 서버와 known_hosts 파일을 확인하세요."},
        {L"Host key verification failed",L"SSH 키를 확인할 수 없습니다. 키 이름과 신뢰된 known_hosts 항목을 확인하세요."},
        {L"Permission denied (publickey",L"SSH 사용자와 개인 키를 확인하세요."},
        {L"Connection refused",L"Android의 SSH 서비스와 포트를 확인하세요."},
        {L"timed out",L"서버 응답 시간이 초과됐습니다. Android의 네트워크 연결을 확인하세요."},
        {L"Unsupported Nexus Server operation",L"Android 서버 코드가 이 기능을 지원하는 버전인지 확인하세요."}
    };
    for(const auto& [code,message]:messages)
        if(detail.find(code)!=std::wstring_view::npos) return message;
    return L"작업에 실패했습니다. 결과 영역에서 서버 응답을 확인하세요.";
}
bool read_utc(const wchar_t* value,FILETIME& utc){
    SYSTEMTIME time{};
    return swscanf_s(value,L"%4hu-%2hu-%2huT%2hu:%2hu:%2hu.%3hu",
        &time.wYear,&time.wMonth,&time.wDay,&time.wHour,&time.wMinute,&time.wSecond,&time.wMilliseconds)==7 &&
        SystemTimeToFileTime(&time,&utc);
}
std::wstring local_time(const FILETIME& utc){
    SYSTEMTIME time{}, local{};
    if(!FileTimeToSystemTime(&utc,&time) || !SystemTimeToTzSpecificLocalTimeEx(nullptr,&time,&local)) return L"시각 미상";
    wchar_t formatted[32]{};
    swprintf_s(formatted,L"%04u-%02u-%02u %02u:%02u:%02u",
        local.wYear,local.wMonth,local.wDay,local.wHour,local.wMinute,local.wSecond);
    return formatted;
}
std::wstring read_log_prefix(std::wstring& line){
    const auto end=line.find(L' ');
    if(end==std::wstring::npos || end<23 || line[10]!=L'_' || line[19]!=L'.' ||
        line.find_first_not_of(L"0123456789",20)<end) return L"시각 미상";
    auto timestamp=line.substr(0,23);
    timestamp[10]=L'T';
    FILETIME utc{};
    if(!read_utc(timestamp.c_str(),utc)) return L"시각 미상";
    line.erase(0,end+1);
    return local_time(utc);
}
std::wstring event_time(const json::JsonObject& object,const wchar_t* key){
    const auto field=object.GetNamedValue(key,nullptr);
    if(!field) return L"시각 미상";
    FILETIME utc{};
    if(field.ValueType()==json::JsonValueType::String){
        const auto iso=field.GetString();
        if(iso.size()!=24 || iso[23]!=L'Z' || !read_utc(iso.c_str(),utc)) return L"시각 미상";
    }else if(field.ValueType()==json::JsonValueType::Number){
        const auto millis=field.GetNumber();
        if(millis<0 || millis>253402300799999.0) return L"시각 미상";
        ULARGE_INTEGER ticks{};
        ticks.QuadPart=static_cast<ULONGLONG>(millis)*10000+116444736000000000ULL;
        utc={ticks.LowPart,ticks.HighPart};
    }else return L"시각 미상";
    return local_time(utc);
}
std::wstring audit_action(std::wstring_view code){
    constexpr std::pair<std::wstring_view,const wchar_t*> labels[]{
        {L"admin-created",L"관리자 계정 생성"},{L"user-created",L"사용자 계정 생성"},
        {L"login-failed",L"로그인 실패"},{L"login-success",L"로그인 성공"},{L"logout",L"로그아웃"},
        {L"password-changed",L"비밀번호 변경"},{L"password-reset",L"비밀번호 초기화"},
        {L"user-state-changed",L"계정 상태 변경"},{L"account-enable",L"계정 활성화"},{L"account-disable",L"계정 비활성화"},
        {L"session-revoked",L"접속 세션 해제"},{L"chat-name-changed",L"채팅 이름 변경"},
        {L"business-sensitive-access-granted",L"민감 정보 접근 권한 부여"},
        {L"business-sensitive-access-revoked",L"민감 정보 접근 권한 회수"}
    };
    for(const auto& [key,label]:labels) if(key==code) return label;
    return code.empty()?L"작업 미상":L"기타 작업 ("+std::wstring(code)+L")";
}
std::wstring audit_source(std::wstring source,std::wstring_view action){
    if(source.empty()) return L"접속 위치 미상";
    if(source==L"local-operator") return L"서버 제어 앱";
    if(source==L"local" || source==L"127.0.0.1" || source==L"::1" || source==L"::ffff:127.0.0.1") return L"서버 내부";
    if(action.starts_with(L"business-sensitive-access-")) return L"관리자 설정";
    return source;
}
std::wstring storage_size(unsigned long long kib){
    std::wostringstream text;
    if(kib>=1024*1024) text<<std::fixed<<std::setprecision(2)<<static_cast<double>(kib)/(1024*1024)<<L" GiB";
    else text<<std::fixed<<std::setprecision(1)<<static_cast<double>(kib)/1024<<L" MiB";
    return text.str();
}
struct Task {
    std::mutex mutex;
    UINT_PTR sequence{};
    ULONGLONG elapsed{};
    bool connecting{};
    bool reading{};
    ServiceState service{ServiceState::unknown};
    std::wstring action;
    std::wstring accounts;
    std::wstring completionNotice;
    nexus::Result result;
};
struct ReadResult{
    std::wstring text;
    ULONGLONG timestamp{};
    ULONGLONG elapsed{};
};
struct Window {
    HWND handle{}, heading{}, state{}, operationHint{}, execute{}, disableAccount{}, stageRelease{}, applyRelease{}, output{}, connect{}, rows{}, initializeServer{}, backupNext{};
    HWND translationProvider{}, removeCredential{}, serviceChoice{}, connectionSettings{};
    std::array<HWND,2> translationControls{};
    std::wstring translationState;
    std::wstring backupCursor, nextBackupCursor;
    std::array<HWND,10> labels{}, edits{};
    std::array<HWND,2> browse{};
    std::array<HWND,6> tools{};
    std::array<HWND,6> navigation{};
    std::array<HWND,std::size(logKeys)> logOptions{};
    std::array<ui::ToolIcon,3> fieldIcons{ToolIcon::none,ToolIcon::none,ToolIcon::none};
    std::vector<const Operation*> choices;
    std::vector<std::wstring> rowIds;
    std::vector<std::vector<std::wstring>> rowValues;
    std::map<std::wstring,ui::ReportSort,std::less<>> sortPreferences;
    ui::ReportSort* currentSort{};
    std::vector<std::wstring> releaseStates;
    std::vector<std::wstring> deviceStates;
    std::map<std::wstring,double> pendingDevices;
    ui::CompletionToasts toasts;
    bool deviceBaseline{};
    std::map<std::wstring,std::wstring> accountNames;
    std::map<std::wstring,ReadResult,std::less<>> readResults;
    std::filesystem::path prefs;
    std::wstring toolbarPrefs;
    ui::Context context;
    ui::ToolbarLayout toolbar;
    ui::Tabs operationTabs;
    ui::Theme theme{ui::Theme::light};
    std::shared_ptr<Task> task;
    std::shared_ptr<nexus::ReadChannel> readChannel;
    UINT_PTR nextSequence{};
    Page page{Page::overview};
    ServiceState service{ServiceState::unknown};
    int toolbarWidth{-1};
    int toolbarHeight{};
    UINT toolbarDpi{};
    HIMAGELIST systemIcons{};
    HBRUSH toolbarBrush{};
    ToolIcon headingIcon{ToolIcon::none};
    bool systemTable{};
    bool logTable{};
    bool logSettingsReady{};
    bool settingsFormReady{};
    bool queuedRead{};
    bool connected{};
    bool toolbarConnected{};
    bool showingRows{};
    ~Window(){
        if(systemIcons) ImageList_Destroy(systemIcons);
        if(toolbarBrush) DeleteObject(toolbarBrush);
    }
    void set_status(std::wstring_view value,std::optional<ULONGLONG> elapsed=std::nullopt){
        auto caption=L"출력 : "+std::wstring(value.empty()?L"—":value);
        if(elapsed) caption+=L" ("+std::to_wstring(*elapsed)+L" ms)";
        update_text(state,caption.c_str());
    }
    void settings_menu(){
        const auto menu=CreatePopupMenu();
        if(!menu) return;
        constexpr UINT light=1,dark=2;
        AppendMenuW(menu,MF_STRING,light,L"밝은 테마");
        AppendMenuW(menu,MF_STRING,dark,L"어두운 테마");
        CheckMenuRadioItem(menu,light,dark,theme==ui::Theme::dark?dark:light,MF_BYCOMMAND);
        RECT anchor{};
        GetWindowRect(tools[5],&anchor);
        const auto command=ui::track_popup_menu(context,menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTALIGN,
            anchor.right,anchor.bottom,handle);
        DestroyMenu(menu);
        if(!command) return;
        const auto chosen=command==dark?ui::Theme::dark:ui::Theme::light;
        if(chosen==theme) return;
        theme=chosen;
        appearance(GetDpiForWindow(handle));
        RedrawWindow(handle,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_ALLCHILDREN|RDW_UPDATENOW);
        save();
    }
    bool foreground_task() const{ return task && !task->reading; }
    bool can_close(){
        if(!foreground_task() || task->connecting) return true;
        set_status(L"서버 작업이 진행 중입니다. 완료된 뒤 창을 닫을 수 있습니다.");
        return false;
    }
    bool can_control(size_t index) const{
        return connected && !foreground_task() &&
            (index==0?service==ServiceState::stopped:service==ServiceState::running);
    }
    HWND control(const wchar_t* cls,const wchar_t* value,DWORD style,int id=0,DWORD extended=0){
        return CreateWindowExW(extended,cls,value,WS_CHILD|WS_VISIBLE|style,0,0,0,0,handle,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    }
    std::wstring setting(const wchar_t* key,const wchar_t* fallback=L"") const{
        if(prefs.empty()) return fallback;
        wchar_t value[32768]{};
        GetPrivateProfileStringW(L"Server",key,fallback,value,static_cast<DWORD>(std::size(value)),prefs.c_str());
        return value;
    }
    void save(){
        if(prefs.empty()) return;
        std::error_code error;
        std::filesystem::create_directories(prefs.parent_path(),error);
        if(error) return;
        if(!std::filesystem::exists(prefs,error)){
            std::ofstream stream(prefs,std::ios::binary);
            stream.write("\xff\xfe",2);
        }
        constexpr const wchar_t* keys[]{L"Address",L"Port",L"Identity",L"KnownHosts",L"HostKeyAlias",L"Admin"};
        for(size_t i=0;i<std::size(keys);++i)
            WritePrivateProfileStringW(L"Server",keys[i],text(edits[i]).c_str(),prefs.c_str());
        WritePrivateProfileStringW(L"Server",L"Theme",theme==ui::Theme::dark?L"Dark":L"Light",prefs.c_str());
    }
    const Operation& selected_tab() const{
        const auto index=operationTabs.selected();
        return index>=0 && index<static_cast<int>(choices.size())?*choices[index]:actions[0];
    }
    bool showing_services() const{ return std::wstring_view(selected_tab().command)==L"services"; }
    const Operation& selected() const{
        if(showing_services()){
            const auto section=SendMessageW(serviceChoice,CB_GETCURSEL,0,0)-1;
            if(section>=0 && section<static_cast<LRESULT>(std::size(serviceSections))){
                const auto operation=std::ranges::find_if(actions,[section](const auto& item){
                    return item.command==serviceSections[section];
                });
                if(operation!=std::end(actions)) return *operation;
            }
        }
        return selected_tab();
    }
    std::wstring_view view_query() const{
        const auto& operation=selected();
        if(page==Page::users) return std::wstring_view(operation.command)==L"revoke-user"?accountSessions:L"accounts";
        if(configuring_logs()) return L"log-settings";
        if(editing_network()) return L"status";
        if(editing_ice_or_relay()) return L"services";
        if(editing_translation()) return L"translation-status";
        if(managing_devices()) return L"devices";
        const std::wstring_view action=operation.command;
        if(action==L"remote-backup-connect") return L"remote-backup-status";
        if(action==L"remote-backup-restore") return L"remote-backup-list";
        if(action==L"push-backup-restore") return L"push-backup-list";
        if(action==L"push-backup-connect" || action==L"push-backup-schedule" || action==L"push-backup-run") return L"push-backup-status";
        return operation.automatic?std::wstring_view(operation.command):std::wstring_view{};
    }
    bool configuring_logs() const{ return std::wstring_view(selected().command)==L"configure-logs"; }
    bool editing_network() const{ return std::wstring_view(selected().command)==L"network"; }
    bool editing_ice_or_relay() const{
        const std::wstring_view command=selected().command;
        return command==L"continuity-configure"||command==L"stun-configure"||command==L"turn-configure";
    }
    bool editing_service_settings() const{ return editing_network()||editing_ice_or_relay(); }
    bool editing_translation() const{ return std::wstring_view(selected().command)==L"translation-configure"; }
    bool editing_settings() const{ return editing_service_settings()||editing_translation(); }
    bool settings_editable() const{
        return settingsFormReady && !(task && task->reading && task->action==view_query()) && !foreground_task();
    }
    HWND operation_field(size_t index) const{
        if(editing_translation() && index==0) return translationProvider;
        return edits[first+index];
    }
    bool showing_releases() const{ return std::wstring_view(selected().command)==L"release-list"; }
    bool toggling_account() const{ return std::wstring_view(selected().command)==L"update-account"; }
    bool managing_devices() const{ return std::wstring_view(selected().command)==L"devices"; }
    void update_device_buttons(){
        if(!managing_devices()) return;
        const auto item=selected_record();
        const std::wstring_view deviceState=showingRows&&item>=0&&static_cast<size_t>(item)<deviceStates.size()
            ?std::wstring_view(deviceStates[item]):std::wstring_view{};
        const bool editable=connected&&!foreground_task();
        ui::set_tool_button_enabled(execute,editable&&deviceState==L"pending");
        ui::set_tool_button_enabled(disableAccount,editable&&deviceState==L"approved");
    }
    void update_account_buttons(){
        if(!toggling_account()) return;
        const bool hasTarget=text(edits[first]).find_first_not_of(L" \t\r\n")!=std::wstring::npos;
        const bool ready=connected&&!foreground_task()&&hasTarget;
        ui::set_tool_button_enabled(execute,ready);
        ui::set_tool_button_enabled(disableAccount,ready);
    }
    void update_release_buttons(){
        if(!showing_releases()) return;
        const bool ready=connected&&!foreground_task();
        const auto selectedRow=selected_record();
        const bool validRow=showingRows&&selectedRow>=0&&static_cast<size_t>(selectedRow)<releaseStates.size();
        const std::wstring_view releaseState=validRow?std::wstring_view(releaseStates[selectedRow]):std::wstring_view{};
        update_text(applyRelease,releaseState==L"previous"?L"이전 코드 복원":L"새 코드 적용");
        ui::set_tool_button_enabled(stageRelease,ready);
        ui::set_tool_button_enabled(applyRelease,ready&&(releaseState==L"previous"||releaseState==L"staged"));
    }
    bool connection_settings_expanded() const{
        return SendMessageW(connectionSettings,BM_GETCHECK,0,0)==BST_CHECKED;
    }
    void toggle_connection_settings(){
        const bool expanded=connection_settings_expanded();
        ui::unstyle_tool_button(connectionSettings,expanded?ToolIcon::next:ToolIcon::chevronDown);
        (void)ui::style_tool_button(connectionSettings,context,expanded?ToolIcon::chevronDown:ToolIcon::next);
        ui::update_tooltip(connectionSettings,expanded?L"서버 설정 접기":L"서버 설정 펼치기");
        label_fields();
        layout();
        InvalidateRect(handle,nullptr,FALSE);
    }
    void label_fields(bool clear=false){
        const auto& operation=selected();
        for(size_t index=address;index<=password;++index){
            const bool visible=!connected&&(index>=admin||connection_settings_expanded());
            set_visible(labels[index],visible);
            set_visible(edits[index],visible);
        }
        for(auto picker:browse) set_visible(picker,!connected&&connection_settings_expanded());
        set_visible(connectionSettings,!connected);
        set_visible(operationTabs.window(),connected);
        set_visible(execute,connected&&!operation.automatic);
        const bool logs=configuring_logs();
        const bool translation=editing_translation();
        set_visible(translationProvider,connected&&translation);
        set_visible(removeCredential,connected&&translation);
        for(auto control:translationControls) set_visible(control,connected&&translation);
        const bool translationAvailable=connected&&translation&&settings_editable()&&!translationState.empty();
        ui::set_tool_button_enabled(translationControls[0],translationAvailable&&
            (translationState==L"stopped"||translationState==L"removed"));
        ui::set_tool_button_enabled(translationControls[1],translationAvailable&&translationState==L"running");
        ui::set_tool_button_enabled(removeCredential,connected&&translation&&settings_editable());
        if(clear) SendMessageW(removeCredential,BM_SETCHECK,BST_UNCHECKED,0);
        const bool removingKey=SendMessageW(removeCredential,BM_GETCHECK,0,0)==BST_CHECKED;
        const bool toggling=toggling_account();
        const bool devices=managing_devices();
        set_visible(serviceChoice,connected&&showing_services());
        ui::set_tool_button_enabled(serviceChoice,!foreground_task());
        set_visible(stageRelease,connected&&showing_releases());
        set_visible(applyRelease,connected&&showing_releases());
        set_visible(disableAccount,connected&&(toggling||devices));
        if(toggling||devices) update_text(disableAccount,devices?L"승인 취소":L"비활성화");
        if(!operation.automatic) update_text(execute,std::wstring_view(operation.command)==L"company-logo"?L"로고 업로드":logs?L"로그 설정 저장":toggling?L"활성화":devices?L"승인":operation.label);
        update_text(operationHint,operation.hint?operation.hint:L"");
        set_visible(operationHint,connected&&operation.hint);
        for(size_t index=0;index<navigation.size();++index){
            set_visible(navigation[index],connected);
            ui::set_tool_button_active(navigation[index],index==static_cast<size_t>(page));
        }
        set_visible(rows,connected&&showingRows);
        set_visible(initializeServer,!connected&&connection_settings_expanded());
        ui::set_tool_button_enabled(initializeServer,!foreground_task());
        set_visible(backupNext,connected&&view_query()==L"push-backup-list");
        ui::set_tool_button_enabled(backupNext,!nextBackupCursor.empty()&&!task);
        set_visible(output,(!connected||!showingRows)&&!(logs&&logSettingsReady)&&!(editing_network()&&settingsFormReady));
        for(auto option:logOptions){
            set_visible(option,connected&&logs);
            ui::set_tool_button_enabled(option,connected&&logs&&logSettingsReady&&!task);
        }
        for(size_t index=0;index<operation.fields.size();++index){
            const size_t field=first+index;
            const auto caption=operation.fields[index];
            if(caption){
                update_text(labels[field],caption);
                const auto icon=operation.secret==static_cast<int>(index)?ToolIcon::lock:
                    page==Page::users?ToolIcon::person:index==0?operation.icon:ToolIcon::textTool;
                if(fieldIcons[index]!=icon){
                    fieldIcons[index]=icon;
                    ui::style_dialog_label(labels[field],context,icon);
                }
            }
            set_visible(labels[field],connected&&caption);
            set_visible(edits[field],connected&&caption&&(!translation||index==1));
            ui::set_tool_button_enabled(operation_field(index),!editing_settings()||
                (settings_editable()&&!(translation&&index==1&&removingKey)));
            const WPARAM mask=operation.secret==static_cast<int>(index)?L'\x25cf':0;
            if(static_cast<WPARAM>(SendMessageW(edits[field],EM_GETPASSWORDCHAR,0,0))!=mask)
                SendMessageW(edits[field],EM_SETPASSWORDCHAR,mask,0);
            if(clear) update_text(edits[field],L"");
        }
        update_text(heading,connected?pageNames[static_cast<size_t>(page)]:L"Nexus Android 서버");
        const auto icon=connected?pageIcons[static_cast<size_t>(page)]:ToolIcon::network;
        if(headingIcon!=icon){
            headingIcon=icon;
            ui::style_dialog_label(heading,context,icon,ui::Type::title);
        }
        const auto connectLabel=connected?L"접속 해제":L"서버 접속";
        if(text(connect)!=connectLabel){
            SetWindowTextW(connect,connectLabel);
            ui::update_tooltip(connect,connectLabel);
        }
        const bool available=connected&&!foreground_task();
        for(size_t index=0;index<std::size(serviceCommands);++index) ui::set_tool_button_enabled(tools[index],can_control(index));
        ui::set_tool_button_enabled(tools[3],available);
        ui::set_tool_button_enabled(tools[4],available&&!view_query().empty());
        if(toggling) update_account_buttons();
        else if(devices) update_device_buttons();
        else ui::set_tool_button_enabled(execute,available&&!operation.automatic&&(!logs||(logSettingsReady&&!task)) &&
            (!editing_settings()||settings_editable())&&(!editing_network()||service==ServiceState::stopped));
        update_release_buttons();
        ui::set_tool_button_enabled(operationTabs.window(),available);
        ui::set_tool_button_enabled(connect,!foreground_task());
        for(auto item:navigation) ui::set_tool_button_enabled(item,available);
        for(size_t index=address;index<=password;++index) ui::set_tool_button_enabled(edits[index],!foreground_task());
        for(auto picker:browse) ui::set_tool_button_enabled(picker,!foreground_task());
    }
    void choices_for(Page next,int choice=0){
        const bool rebuild=page!=next||choices.empty();
        page=next;
        queuedRead=false;
        logSettingsReady=false;
        settingsFormReady=false;
        showingRows=false;
        rowIds.clear();
        rowValues.clear();
        currentSort=nullptr;
        ListView_DeleteAllItems(rows);
        update_text(output,L"");
        if(rebuild){
            while(!choices.empty()){
                operationTabs.erase(static_cast<int>(choices.size()-1));
                choices.pop_back();
            }
            for(const auto& action:actions)if(action.page==page && std::ranges::find(serviceSections,
                std::wstring_view(action.command))==std::end(serviceSections)){
                operationTabs.insert(static_cast<int>(choices.size()),action.label,action.icon);
                choices.push_back(&action);
            }
        }
        operationTabs.select(choice);
        label_fields(true);
        layout();
    }
    void appearance(UINT dpi){
        const bool ready=context.update_resources(dpi,theme);
        if(!ready) return;
        context.apply_window_theme(handle);
        if(const auto brush=CreateSolidBrush(context.colors().subtle)){
            if(toolbarBrush) DeleteObject(toolbarBrush);
            toolbarBrush=brush;
        }
        constexpr ui::ToolIcon icons[]{ui::ToolIcon::play,ui::ToolIcon::stop,ui::ToolIcon::redo,
            ui::ToolIcon::history,ui::ToolIcon::refresh,ui::ToolIcon::settings};
        for(size_t index=0;index<tools.size();++index){
            context.set_font(tools[index]);
            (void)ui::style_tool_button(tools[index],context,icons[index],
                index>=4?ui::ToolLabel::iconOnly:ui::ToolLabel::besideIcon);
        }
        context.set_font(connect);
        (void)ui::style_tool_button(connect,context,ui::ToolIcon::network);
        context.set_font(connectionSettings);
        (void)ui::style_tool_button(connectionSettings,context,
            connection_settings_expanded()?ToolIcon::chevronDown:ToolIcon::next);
        for(size_t index=0;index<navigation.size();++index){
            context.set_font(navigation[index]);
            (void)ui::style_tool_button(navigation[index],context,pageIcons[index],ui::ToolLabel::navigation);
        }
        for(auto option:logOptions){
            context.set_font(option);
            (void)ui::style_tool_button(option,context,ToolIcon::none,ui::ToolLabel::toggle);
        }
        for(auto combo:{translationProvider,serviceChoice}){
            context.set_font(combo);
            ui::style_dialog_combo(combo,context);
        }
        context.set_font(removeCredential);
        (void)ui::style_tool_button(removeCredential,context,ToolIcon::none,ui::ToolLabel::toggle);
        for(auto control:translationControls) context.set_font(control);
        (void)ui::style_list(context,rows);
        (void)ui::style_content_frame(rows,context);
        (void)ui::style_content_frame(output,context);
        const auto images=ui::make_tool_images(rows,context,systemGroupIcons);
        if(images){
            ListView_SetImageList(rows,systemTable?images:nullptr,LVSIL_SMALL);
            if(systemIcons) ImageList_Destroy(systemIcons);
            systemIcons=images;
        }
        for(auto item:labels) context.set_font(item,ui::Type::caption);
        for(auto item:edits) ui::style_dialog_field(item,context);
        for(auto item:browse) context.set_font(item);
        context.set_font(heading,ui::Type::title);
        context.set_font(state,ui::Type::strong);
        context.set_font(operationHint,ui::Type::caption);
        for(auto item:{execute,disableAccount,stageRelease,applyRelease,output,initializeServer,backupNext}) context.set_font(item);
        operationTabs.appearance();
        context.release_previous_fonts();
    }
    bool initialize(){
        PWSTR folder{};
        if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents,0,nullptr,&folder))){
            prefs=std::filesystem::path(folder)/L"FW3 Data"/L"FW3 Nexus Server"/L"connection.ini";
            toolbarPrefs=(prefs.parent_path()/L"toolbar.bin").wstring();
            CoTaskMemFree(folder);
        }
        theme=setting(L"Theme")==L"Dark"?ui::Theme::dark:ui::Theme::light;
        constexpr const wchar_t* captions[]{L"시작",L"중지",L"재시작",L"서버 로그",L"새로 고침",L"설정"};
        for(size_t index=0;index<tools.size();++index){
            tools[index]=control(WC_BUTTONW,captions[index],WS_TABSTOP,static_cast<int>(startId+index));
            ui::add_tooltip(tools[index],captions[index]);
        }
        heading=control(WC_STATICW,L"Nexus Android 서버",SS_LEFT,219);
        state=control(WC_STATICW,L"출력 : 접속 정보와 관리자 계정을 입력하고 서버 접속을 누르세요.",SS_LEFT|SS_CENTERIMAGE|SS_ENDELLIPSIS,218);
        connect=control(WC_BUTTONW,L"서버 접속",WS_TABSTOP,connectId);
        ui::add_tooltip(connect,L"서버 접속");
        connectionSettings=control(WC_BUTTONW,L"서버 설정",WS_TABSTOP|BS_AUTOCHECKBOX,connectionSettingsId);
        ui::add_tooltip(connectionSettings,L"서버 설정 펼치기");
        for(size_t index=0;index<navigation.size();++index)
            navigation[index]=control(WC_BUTTONW,pageNames[index],WS_TABSTOP,static_cast<int>(pageId+index));
        constexpr const wchar_t* labelsText[]{L"SSH 주소 (사용자@호스트)",L"SSH 포트",L"SSH 개인 키",L"신뢰된 known_hosts",L"SSH 키 이름 (known_hosts에 등록된 이름)",
            L"Nexus 관리자 ID",L"Nexus 관리자 비밀번호",L"",L"",L""};
        const std::array values{setting(L"Address",L"127.0.0.1"),setting(L"Port",L"18022"),setting(L"Identity"),
            setting(L"KnownHosts"),setting(L"HostKeyAlias"),setting(L"Admin",L"admin"),std::wstring{},std::wstring{},std::wstring{},std::wstring{}};
        for(const size_t index:{admin,password,address,port,identity,knownHosts,hostKeyAlias,first,second,third}){
            labels[index]=control(WC_STATICW,labelsText[index],SS_LEFT);
            const auto style=WS_TABSTOP|ES_AUTOHSCROLL|(index==password?ES_PASSWORD:0);
            edits[index]=control(WC_EDITW,values[index].c_str(),style,fieldId+static_cast<int>(index));
            SendMessageW(edits[index],EM_SETLIMITTEXT,index==hostKeyAlias?120:index==first?8192:2048,0);
            if(index==first) translationProvider=control(WC_COMBOBOXW,L"",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,translationProviderId);
        }
        for(const auto* name:{L"OpenAI",L"DeepSeek"})
            SendMessageW(translationProvider,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        serviceChoice=control(WC_COMBOBOXW,L"서비스 설정 항목",WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL,serviceChoiceId);
        for(const auto* name:{L"저장된 서비스 설정",L"접속 범위·포트",L"Continuity",L"STUN",L"TURN"})
            SendMessageW(serviceChoice,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        SendMessageW(serviceChoice,CB_SETCURSEL,0,0);
        removeCredential=control(WC_BUTTONW,L"선택한 공급자의 등록 키 삭제",WS_TABSTOP|BS_AUTOCHECKBOX,removeCredentialId);
        const wchar_t* lifecycleLabels[]{L"번역 시작",L"번역 중지"};
        for(size_t index=0;index<translationControls.size();++index){
            auto& item=translationControls[index];
            item=control(WC_BUTTONW,lifecycleLabels[index],WS_TABSTOP|BS_OWNERDRAW,translationStartId+static_cast<int>(index));
            (void)ui::style_button(item,ui::Button::secondary);
        }
        browse[0]=control(WC_BUTTONW,L"찾기",WS_TABSTOP|BS_OWNERDRAW,keyId);
        browse[1]=control(WC_BUTTONW,L"찾기",WS_TABSTOP|BS_OWNERDRAW,hostsId);
        for(auto button:browse) (void)ui::style_button(button,ui::Button::secondary);
        // Keep keyboard traversal in the same order as the login and SSH form.
        for(const auto [item,after]:{std::pair{connect,edits[password]},
                std::pair{connectionSettings,connect},std::pair{browse[0],edits[identity]},
                std::pair{browse[1],edits[knownHosts]}})
            SetWindowPos(item,after,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        if(!operationTabs.create(handle,GetModuleHandleW(nullptr),operationId,context,ui::TabKind::sections)) return false;
        operationHint=control(WC_STATICW,L"",SS_LEFT);
        execute=control(WC_BUTTONW,L"",WS_TABSTOP|BS_OWNERDRAW,executeId);
        (void)ui::style_button(execute,ui::Button::primary);
        initializeServer=control(WC_BUTTONW,L"최초 관리자 만들기",WS_TABSTOP|BS_OWNERDRAW,initializeId);
        (void)ui::style_button(initializeServer,ui::Button::secondary);
        backupNext=control(WC_BUTTONW,L"다음 페이지",WS_TABSTOP|BS_OWNERDRAW,backupNextId);
        (void)ui::style_button(backupNext,ui::Button::secondary);
        disableAccount=control(WC_BUTTONW,L"비활성화",WS_TABSTOP|BS_OWNERDRAW,disableAccountId);
        (void)ui::style_button(disableAccount,ui::Button::secondary);
        stageRelease=control(WC_BUTTONW,L"업데이트 준비",WS_TABSTOP|BS_OWNERDRAW,stageReleaseId);
        applyRelease=control(WC_BUTTONW,L"새 코드 적용",WS_TABSTOP|BS_OWNERDRAW,applyReleaseId);
        (void)ui::style_button(stageRelease,ui::Button::secondary);
        (void)ui::style_button(applyRelease,ui::Button::primary);
        for(size_t index=0;index<logOptions.size();++index)
            logOptions[index]=control(WC_BUTTONW,logNames[index],WS_TABSTOP|BS_AUTOCHECKBOX,240+static_cast<int>(index));
        output=control(WC_EDITW,L"",WS_TABSTOP|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_VSCROLL,220);
        rows=control(WC_LISTVIEWW,L"서버 조회 결과",WS_TABSTOP|LVS_REPORT|LVS_SINGLESEL|LVS_SHOWSELALWAYS|LVS_SHAREIMAGELISTS,rowsId);
        ListView_SetExtendedListViewStyle(rows,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
        SendMessageW(output,EM_SETLIMITTEXT,4*1024*1024,0);
        appearance(GetDpiForWindow(handle));
        if(!toolbarPrefs.empty()) toolbar.attach_file(handle,context,toolbarPrefs.c_str());
        else toolbar.attach(handle,context,L"Software\\FW3\\NexusServer");
        choices_for(Page::overview);
        return heading && output && operationHint && execute && connect && connectionSettings && rows;
    }
    void layout(){
        if(!heading || !rows) return;
        RECT bounds{};
        GetClientRect(handle,&bounds);
        const int width=context.dip(bounds.right),height=context.dip(bounds.bottom);
        const int row=ui::metrics::toolbarRow;
        const int button=ui::metrics::toolbarButton;
        const int inset=(row-button)/2;
        if(width!=toolbarWidth || toolbarDpi!=context.dpi() || toolbarConnected!=connected){
            toolbarWidth=width;
            toolbarDpi=context.dpi();
            toolbarConnected=connected;
            toolbar.place(context.rect(connected?132:16,inset,width-98,inset+button),{{{tools[0],63},{tools[1],63},{tools[2],74}},{{tools[3],94}}},
                context.px(16),context.px(width-16));
            ui::place(tools[4],context.rect(width-88,inset,width-56,inset+button));
            ui::place(tools[5],context.rect(width-48,inset,width-16,inset+button));
        }
        const int buttonRows=row*static_cast<int>(toolbar.rows());
        const bool outputOnSecondRow=width<790 || toolbar.rows()>1;
        toolbarHeight=buttonRows+(outputOnSecondRow?row:0);
        if(outputOnSecondRow) ui::place(state,context.rect(24,buttonRows,width-24,toolbarHeight-1));
        else ui::place(state,context.rect(connected?490:374,0,width-98,row-1));
        const int top=toolbarHeight, left=24, right=width-24;
        const int content=connected?180:left;
        ui::place(heading,context.rect(content,top+12,right,top+43));
        const auto field=[&](size_t index,int x,int end,int y,bool picker=false){
            ui::place(labels[index],context.rect(x,y,end,y+18));
            ui::place(edits[index],context.rect(x,y+19,end-(picker?62:0),y+48));
            if(picker) ui::place(browse[index-identity],context.rect(end-56,y+19,end,y+48));
        };
        int resultTop=top+310;
        if(!connected){
            const int center=(width-16)/2;
            const int loginRight=right-120;
            const int loginCenter=(left+loginRight-16)/2;
            field(admin,left,loginCenter,top+54);
            field(password,loginCenter+16,loginRight,top+54);
            ui::place(connect,context.rect(right-108,top+73,right,top+102));
            ui::place(connectionSettings,context.rect(left,top+114,left+132,top+146));
            resultTop=top+158;
            if(connection_settings_expanded()){
                field(address,left,right-132,top+158);
                field(port,right-116,right,top+158);
                field(identity,left,right,top+212,true);
                field(knownHosts,left,center,top+266,true);
                field(hostKeyAlias,center+16,right,top+266);
                ui::place(initializeServer,context.rect(right-156,top+325,right,top+353));
                resultTop=top+364;
            }
        }else{
            ui::place(connect,context.rect(16,inset,124,inset+button));
            for(size_t index=0;index<navigation.size();++index){
                const int y=top+18+static_cast<int>(index)*36;
                ui::place(navigation[index],context.rect(left,y,152,y+32));
            }
            const int tabTop=top+51;
            const auto tabs=operationTabs.window();
            const bool hasAction=std::ranges::any_of(choices,[](const auto* op){return !op->automatic;});
            const bool releases=showing_releases();
            const int actionWidth=releases?214:148;
            const int tabRight=right-(hasAction||releases?actionWidth+12:0);
            RECT tabBounds{};
            GetClientRect(tabs,&tabBounds);
            if(tabBounds.right!=context.px(tabRight)-context.px(content))
                ui::place(tabs,context.rect(content,tabTop,tabRight,tabTop+ui::tab_strip_height));
            const int tabBottom=tabTop+context.dip(operationTabs.height());
            ui::place(tabs,context.rect(content,tabTop,tabRight,tabBottom));
            const bool dual=toggling_account()||managing_devices();
            const int executeRight=dual?right-78:right;
            ui::place(execute,context.rect(right-actionWidth,tabTop+2,executeRight,tabTop+28));
            if(dual) ui::place(disableAccount,context.rect(right-70,tabTop+2,right,tabTop+28));
            if(releases){
                ui::place(stageRelease,context.rect(right-actionWidth,tabTop+2,right-112,tabTop+28));
                ui::place(applyRelease,context.rect(right-104,tabTop+2,right,tabTop+28));
            }
            const auto& op=selected();
            int y=tabBottom+8;
            if(showing_services()){
                ui::place(serviceChoice,context.rect(content,y,std::min(content+235,right),y+154));
                y+=36;
            }
            if(op.hint){
                const bool paging=view_query()==L"push-backup-list";
                ui::place(operationHint,context.rect(content,y,paging?right-112:right,y+20));
                if(paging) ui::place(backupNext,context.rect(right-105,y,right,y+25));
                y+=paging?30:24;
            }
            if(configuring_logs()){
                const int middle=(content+right)/2;
                for(size_t index=0;index<logOptions.size();++index){
                    const int optionTop=y+static_cast<int>(index/2)*34;
                    const int optionLeft=index%2?middle+8:content;
                    const int end=index%2?right:middle-8;
                    ui::place(logOptions[index],context.rect(optionLeft,optionTop,end,optionTop+29));
                }
                y+=static_cast<int>((logOptions.size()+1)/2)*34;
            }
            const int number=static_cast<int>(std::count_if(op.fields.begin(),op.fields.end(),[](auto name){return name!=nullptr;}));
            if(number){
                const int step=(right-content+12)/number;
                for(int index=0;index<number;++index){
                    const int x=content+index*step;
                    const int end=index==number-1?right:x+step-12;
                    if(editing_translation() && index==0){
                        ui::place(labels[first+index],context.rect(x,y,end,y+18));
                        ui::place(operation_field(index),context.rect(x,y+19,end,y+142));
                    }else field(first+index,x,end,y);
                }
            }
            resultTop=y+(number?59:0);
            if(editing_translation()){
                ui::match_dialog_combo_height(translationProvider,edits[second]);
                ui::place(removeCredential,context.rect(content,resultTop,right,resultTop+29));
                resultTop+=39;
                for(size_t index=0;index<translationControls.size();++index){
                    const int x=content+static_cast<int>(index)*112;
                    ui::place(translationControls[index],context.rect(x,resultTop,x+104,resultTop+28));
                }
                resultTop+=38;
            }
        }
        const auto resultArea=context.rect(content,resultTop,right,std::max(resultTop+55,height-20));
        ui::place(output,resultArea);
        ui::place(rows,resultArea);
        if(showingRows){
            const int columns=Header_GetItemCount(ListView_GetHeader(rows));
            const int space=resultArea.right-resultArea.left-context.px(24);
            const bool audit=page==Page::history && columns==4;
            const bool serviceSummary=(view_query()==L"services" || view_query()==L"translation-status") && columns==2;
            const int timeWidth=context.px(150);
            const int serviceLabel=context.px(164);
            const int logWidths[]{timeWidth,context.px(86),context.px(76),space-timeWidth-context.px(162)};
            for(int index=0;index<columns;++index){
                const int columnWidth=logTable?logWidths[index]:
                    serviceSummary?(index==0?serviceLabel:space-serviceLabel):
                    audit?(index==0?timeWidth:(space-timeWidth)/3):space/columns;
                ListView_SetColumnWidth(rows,index,columnWidth);
            }
        }
    }
    std::wstring choose_file(const wchar_t* filter){
        wchar_t filename[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize=sizeof(dialog);
        dialog.hwndOwner=handle;
        dialog.lpstrFilter=filter;
        dialog.lpstrFile=filename;
        dialog.nMaxFile=static_cast<DWORD>(std::size(filename));
        dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
        return GetOpenFileNameW(&dialog)?std::wstring(filename):std::wstring{};
    }
    void choose(Field field){
        const auto filename=choose_file(L"모든 파일\0*.*\0");
        if(!filename.empty()) SetWindowTextW(edits[field],filename.c_str());
    }
    std::string input(const Operation& operation=actions[0],std::optional<bool> enable=std::nullopt) const{
        const auto a=text(edits[first]),b=text(edits[second]),c=text(edits[third]);
        std::string value="{}";
        const std::wstring_view action=operation.command;
        if(action==L"devices" && enable){
            const auto item=selected_record();
            if(item<0 || static_cast<size_t>(item)>=rowIds.size()) return {};
            value="{\"deviceId\":"+nexus::json_string(rowIds[item])+"}";
        }else if(action==L"configure-logs"){
            value="{";
            for(size_t index=0;index<logOptions.size();++index){
                if(index) value+=',';
                value+='"';
                value+=logKeys[index];
                value+=SendMessageW(logOptions[index],BM_GETCHECK,0,0)==BST_CHECKED?"\":true":"\":false";
            }
            value+='}';
        }
        else if(action==L"translation-configure"){
            const auto provider=SendMessageW(translationProvider,CB_GETCURSEL,0,0);
            if(provider<0) return {};
            const std::wstring_view name=provider==0?L"openai":L"deepseek";
            const auto key=nexus::json_string(name);
            value="{\"provider\":"+key;
            if(SendMessageW(removeCredential,BM_GETCHECK,0,0)==BST_CHECKED)
                value+=",\"removeCredential\":"+key;
            else if(!b.empty())
                value+=",\"credentials\":{"+key+":{\"apiKey\":"+nexus::json_string(b)+"}}";
            value+='}';
        }
        else if(action==L"create-account") value="{\"username\":"+nexus::json_string(a)+",\"displayName\":"+nexus::json_string(b)+",\"password\":"+nexus::json_string(c)+"}";
        else if(action==L"reset-password") value="{\"id\":"+nexus::json_string(a)+",\"password\":"+nexus::json_string(b)+"}";
        else if(action==L"remote-backup-connect") value="{\"directory\":"+nexus::json_string(a)+"}";
        else if(action==L"push-backup-connect") value="{\"url\":"+nexus::json_string(a)+",\"fingerprint\":"+nexus::json_string(b)+",\"token\":"+nexus::json_string(c)+"}";
        else if(action==L"push-backup-schedule"){
            if(a.empty() || a.size()>5 || a.find_first_not_of(L"0123456789")!=std::wstring::npos) return {};
            const auto minutes=std::stoul(a);
            if(minutes>10080) return {};
            value=std::string("{\"enabled\":")+(minutes?"true":"false")+",\"intervalMs\":"+std::to_string(std::max(1ul,minutes)*60000)+"}";
        }
        else if(action==L"update-account"){
            if(!enable || a.find_first_not_of(L" \t\r\n")==std::wstring::npos) return {};
            value="{\"id\":"+nexus::json_string(a)+",\"enabled\":"+(*enable?"true":"false")+"}";
        }else if(action==L"network"){
            if(b.empty() || b.size()>5 || b.front()==L'0' || b.find_first_not_of(L"0123456789")!=std::wstring::npos) return {};
            value="{\"host\":"+nexus::json_string(a)+",\"port\":"+nexus::to_utf8(b)+"}";
        }else if(action==L"continuity-configure")
            value="{\"url\":"+nexus::json_string(a)+",\"token\":"+nexus::json_string(b)+
                (c.empty()?"":",\"fingerprint\":"+nexus::json_string(c))+"}";
        else if(action==L"stun-configure") value="{\"urls\":"+json_urls(a)+"}";
        else if(action==L"turn-configure"){
            if(!c.empty() && (c.front()==L'0' || c.size()>5 || c.find_first_not_of(L"0123456789")!=std::wstring::npos)) return {};
            value="{\"urls\":"+json_urls(a)+",\"secret\":"+nexus::json_string(b)+
                (c.empty()?"":",\"ttlSeconds\":"+nexus::to_utf8(c))+"}";
        }else if(action==L"approve-device" || action==L"revoke-device") value="{\"deviceId\":"+nexus::json_string(a)+"}";
        else if(action==L"revoke-user" || action==L"drop-session" || action==L"verify-backup" || action==L"restore-backup" ||
                action==L"remote-backup-restore" || action==L"push-backup-restore") value="{\"id\":"+nexus::json_string(a)+"}";
        return authorize(value);
    }
    std::string authorize(std::string_view value) const{
        const auto user=text(edits[admin]);
        auto secret=text(edits[password]);
        if(secret.empty() && !user.empty()){
            const auto target=L"FW3 Nexus Server:"+text(edits[address])+L":"+text(edits[port])+L":"+user;
            CREDENTIALW* credential{};
            if(CredReadW(target.c_str(),CRED_TYPE_GENERIC,0,&credential)){
                if(credential->CredentialBlobSize%sizeof(wchar_t)==0)
                    secret.assign(reinterpret_cast<const wchar_t*>(credential->CredentialBlob),credential->CredentialBlobSize/sizeof(wchar_t));
                SecureZeroMemory(credential->CredentialBlob,credential->CredentialBlobSize);
                CredFree(credential);
            }
        }
        if(value.empty() || user.empty() || secret.empty()) return {};
        auto request="{\"username\":"+nexus::json_string(user)+",\"password\":"+nexus::json_string(secret)+",\"value\":"+std::string(value)+"}";
        SecureZeroMemory(secret.data(),secret.size()*sizeof(wchar_t));
        return request;
    }
    void manage_translation(size_t index){
        if(!editing_translation() || index>=translationControls.size() || !IsWindowEnabled(translationControls[index])) return;
        constexpr const char* requests[]{"{\"action\":\"install\"}","{\"action\":\"stop\"}"};
        run(L"translation-manage",authorize(requests[index]));
    }
    void run(std::wstring action,std::string payload={},bool connecting=false,bool reading=false,std::wstring releaseArgument={},
             std::wstring completionNotice={}){
        if(foreground_task() || (reading&&task) || (!connected && !connecting)) return;
        const bool authenticated=nexus::privileged(action)||action==accountSessions;
        if(authenticated && payload.empty()){
            set_status(L"관리자 정보와 작업 값을 확인하세요.");
            return;
        }
        if(connecting) save();
        if(!readChannel || action==L"activate-release") readChannel=std::make_shared<nexus::ReadChannel>();
        if(!reading) readResults.clear();
        task=std::make_shared<Task>();
        task->sequence=++nextSequence;
        task->action=action;
        task->connecting=connecting;
        task->reading=reading;
        task->completionNotice=std::move(completionNotice);
        const nexus::Connection connection{text(edits[address]),text(edits[port]),text(edits[identity]),
            text(edits[knownHosts]),text(edits[hostKeyAlias])};
        label_fields();
        if(action!=L"device-notifications")
            set_status(action==L"stage-release"?L"릴리스 파일을 전송하고 검증하는 중…":
                action==L"activate-release"?L"서버 코드를 전환하고 HTTPS를 확인하는 중…":L"서버 응답을 기다리는 중…");
        std::thread([current=task,channel=readChannel,window=handle,connection,payload=std::move(payload),argument=std::move(releaseArgument)]() mutable{
            const auto started=GetTickCount64();
            nexus::Result result;
            auto service=ServiceState::unknown;
            const auto& action=current->action;
            try {
                if(action==L"company-logo") result=nexus::upload_logo(connection,argument,payload);
                else if(action==L"stage-release") result=nexus::stage_release(connection,argument);
                else if(action==L"activate-release"){
                    result=nexus::activate_release(connection,argument);
                    service=read_service_state(channel->run(connection,L"status").text);
                }else result=channel->run(connection,action==accountSessions?L"accounts":
                    action==L"device-notifications"?L"devices":std::wstring_view(action),payload);
                if(!result.exitCode && action==accountSessions){
                    auto sessions=channel->run(connection,L"sessions",payload);
                    if(!sessions.exitCode) result.text=L"{\"accounts\":"+result.text+L",\"sessions\":"+sessions.text+L"}";
                    else result=std::move(sessions);
                }
                if(!result.exitCode && current->connecting && action!=L"initialize"){
                    current->accounts=std::move(result.text);
                    result=channel->run(connection,L"status");
                    service=read_service_state(result.text);
                }else if(std::ranges::find(serviceCommands,std::wstring_view(action))!=std::end(serviceCommands)){
                    auto status=channel->run(connection,L"status");
                    service=read_service_state(status.text);
                    if(!result.exitCode) result=std::move(status);
                }else if(action==L"status"){
                    service=read_service_state(result.text);
                }
            }catch(...){result={2,L"서버 제어 요청을 처리하지 못했습니다."};}
            if(!payload.empty()) SecureZeroMemory(payload.data(),payload.size());
            {
                std::lock_guard lock(current->mutex);
                current->result=std::move(result);
                current->service=service;
                current->elapsed=GetTickCount64()-started;
            }
            PostMessageW(window,taskComplete,current->sequence,0);
        }).detach();
    }
    void prepare_release(){
        if(!connected || foreground_task() || !showing_releases()) return;
        const auto file=choose_file(L"Nexus Android 릴리스 (*.tar.gz)\0*.tar.gz\0");
        if(!file.empty()) run(L"stage-release",{},false,false,file);
    }
    void switch_release(){
        if(!IsWindowEnabled(applyRelease) || !showing_releases()) return;
        const auto row=selected_record();
        if(row>=0 && static_cast<size_t>(row)<rowIds.size())
            run(L"activate-release",{},false,false,rowIds[row]);
    }
    bool prompt_field(size_t field,const wchar_t* message){
        SetFocus(edits[field]);
        set_status(message);
        return false;
    }
    bool validate_operation(const Operation& operation){
        const std::wstring_view action=operation.command;
        if(action==L"create-account"){
            const auto account=text(edits[first]);
            const auto begin=account.find_first_not_of(L" \t\r\n");
            if(begin==std::wstring::npos) return prompt_field(first,L"새로 만들 계정을 입력하세요.");
            const auto name=std::wstring_view(account).substr(begin,account.find_last_not_of(L" \t\r\n")-begin+1);
            if(name.size()<3 || name.size()>64 ||
                name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")!=std::wstring_view::npos ||
                name.front()==L'.' || name.front()==L'-' || name.front()==L'_')
                return prompt_field(first,L"계정은 영문 또는 숫자로 시작하고 3–64자로 입력하세요.");
        }else if(action==L"update-account" || action==L"reset-password" || action==L"revoke-user" ||
                 action==L"drop-session" || action==L"approve-device" || action==L"revoke-device" ||
                 action==L"verify-backup" || action==L"restore-backup"){
            if(text(edits[first]).find_first_not_of(L" \t\r\n")==std::wstring::npos)
                return prompt_field(first,L"대상을 목록에서 선택하거나 ID를 입력하세요.");
        }else if(action==L"network"){
            const auto host=text(edits[first]);
            if(host!=L"127.0.0.1" && host!=L"0.0.0.0")
                return prompt_field(first,L"접속 범위는 127.0.0.1 또는 0.0.0.0을 입력하세요.");
            const auto port=text(edits[second]);
            if(port.size()<4 || port.size()>5 || port.front()==L'0' ||
                port.find_first_not_of(L"0123456789")!=std::wstring::npos ||
                wcstoul(port.c_str(),nullptr,10)<1024 || wcstoul(port.c_str(),nullptr,10)>65535)
                return prompt_field(second,L"HTTPS 포트는 1024–65535 사이로 입력하세요.");
        }
        if(action==L"create-account" || action==L"reset-password"){
            const auto field=first+operation.secret;
            const int length=GetWindowTextLengthW(edits[field]);
            if(length<6 || length>128) return prompt_field(field,L"임시 비밀번호를 6–128자로 입력하세요.");
        }
        return true;
    }
    void execute_selected(std::optional<bool> enable=std::nullopt){
        const auto& operation=selected();
        if(managing_devices()){
            if(!enable || !IsWindowEnabled(*enable?execute:disableAccount)) return;
            run(*enable?L"approve-device":L"revoke-device",input(operation,enable));
            return;
        }
        if(operation.automatic || toggling_account()!=enable.has_value() ||
            foreground_task() || (configuring_logs() && (!logSettingsReady || task)) ||
            (editing_settings() && !settings_editable()) ||
            (editing_network() && service!=ServiceState::stopped) || !validate_operation(operation)) return;
        if(std::wstring_view(operation.command)==L"company-logo"){
            const auto file=choose_file(L"회사 로고 (PNG, JPEG, WebP)\0*.png;*.jpg;*.jpeg;*.webp\0");
            if(!file.empty()) run(L"company-logo",input(),false,false,file);
            return;
        }
        run(operation.command,nexus::privileged(operation.command)?input(operation,enable):std::string{});
    }
    void read_selected(bool force=false,std::wstring completionNotice={}){
        const auto query=view_query();
        if(foreground_task() || !connected || query.empty()) return;
        queuedRead=false;
        const auto cached=readResults.find(query);
        const bool showingPrevious=!force && cached!=readResults.end();
        if(showingPrevious){
            if(page!=Page::users || !showingRows ||
                (Header_GetItemCount(ListView_GetHeader(rows))==5)!=(query==accountSessions))
                show_result(query,{0,cached->second.text},L"최근 조회 결과",cached->second.elapsed);
            if(GetTickCount64()-cached->second.timestamp<resultLifetimeMs) return;
        }
        if(task){
            if(force && cached!=readResults.end()) readResults.erase(cached);
            queuedRead=task->action!=query;
            set_status(showingPrevious?L"이전 결과 표시 중 · 최신 정보 조회 중…":L"서버 응답을 기다리는 중…");
            return;
        }
        if(cached!=readResults.end()) readResults.erase(cached);
        auto payload=query==L"push-backup-list" ? authorize("{\"after\":"+nexus::json_string(backupCursor)+"}") :
            (nexus::privileged(query)||query==accountSessions)?input():std::string{};
        run(std::wstring(query),std::move(payload),false,true,{},std::move(completionNotice));
        if(showingPrevious && task) set_status(L"이전 결과 표시 중 · 최신 정보 조회 중…");
    }
    void open_page(Page next,int choice=0){
        if(foreground_task() || !connected) return;
        if(page==next && operationTabs.selected()==choice) return;
        choices_for(next,choice);
        backupCursor.clear();
        nextBackupCursor.clear();
        read_selected();
    }
    void select_operation(){
        backupCursor.clear();
        nextBackupCursor.clear();
        queuedRead=false;
        logSettingsReady=false;
        settingsFormReady=false;
        if(page!=Page::users){
            showingRows=false;
            update_text(output,L"");
            if(!selected().automatic) set_status(L"");
        }
        else if(showingRows && (Header_GetItemCount(ListView_GetHeader(rows))==5)!=(view_query()==accountSessions))
            showingRows=false;
        label_fields(true);
        if(page!=Page::users) fill_selected_id();
        layout();
        read_selected();
    }
    void refresh_page(){
        read_selected(true);
    }
    void control_service(size_t index){
        if(!can_control(index)) return;
        choices_for(Page::overview);
        run(std::wstring(serviceCommands[index]));
    }
    void disconnect(){
        connected=false;
        task.reset();
        readChannel.reset();
        service=ServiceState::unknown;
        accountNames.clear();
        readResults.clear();
        pendingDevices.clear();
        deviceBaseline=false;
        KillTimer(handle,devicePoll);
        toasts.clear();
        SetWindowTextW(edits[password],L"");
        choices_for(Page::overview);
    }
    void toggle_connection(){
        if(foreground_task()) return;
        if(!connected){
            run(L"accounts",input(),true);
            return;
        }
        disconnect();
        set_status(L"서버 접속이 해제됐습니다.");
    }
    void initialize_server(){
        if(connected || foreground_task()) return;
        if(MessageBoxW(handle,L"현재 SSH 대상에 최초 관리자 계정을 만들고 서버를 시작할까요?",L"Nexus Android 서버",MB_YESNO|MB_ICONQUESTION)!=IDYES) return;
        run(L"initialize",authorize("{}"),true);
    }
    void next_backup_page(){
        if(task || nextBackupCursor.empty() || view_query()!=L"push-backup-list") return;
        backupCursor=std::exchange(nextBackupCursor,{});
        read_selected(true);
    }
    int record_index(int row) const{
        LVITEMW item{};
        item.mask=LVIF_PARAM;
        item.iItem=row;
        return row>=0 && ListView_GetItem(rows,&item)?static_cast<int>(item.lParam):-1;
    }
    int selected_record() const{ return record_index(ListView_GetNextItem(rows,-1,LVNI_SELECTED)); }
    int visual_row(int record) const{
        LVFINDINFOW find{};
        find.flags=LVFI_PARAM;
        find.lParam=record;
        return ListView_FindItem(rows,-1,&find);
    }
    void apply_sort(){
        if(!currentSort || currentSort->column<0 || currentSort->column>=Header_GetItemCount(ListView_GetHeader(rows))) return;
        const auto compare=[](LPARAM left,LPARAM right,LPARAM context)->int{
            const auto& window=*reinterpret_cast<const Window*>(context);
            const auto column=static_cast<size_t>(window.currentSort->column);
            const auto& a=window.rowValues[left][column];
            const auto& b=window.rowValues[right][column];
            const bool aMissing=a.empty()||a==L"—";
            const bool bMissing=b.empty()||b==L"—";
            if(aMissing!=bMissing) return aMissing?1:-1;
            int result=0;
            if(window.logTable && column==1 && !aMissing){
                const auto av=wcstod(a.c_str(),nullptr), bv=wcstod(b.c_str(),nullptr);
                result=(av>bv)-(av<bv);
            }else if(!aMissing){
                result=CompareStringEx(LOCALE_NAME_USER_DEFAULT,NORM_IGNORECASE|SORT_DIGITSASNUMBERS,
                    a.c_str(),-1,b.c_str(),-1,nullptr,nullptr,0)-CSTR_EQUAL;
            }
            if(!result) return (left>right)-(left<right);
            return window.currentSort->ascending?result:-result;
        };
        ListView_SortItems(rows,+compare,reinterpret_cast<LPARAM>(this));
        currentSort->show(rows);
    }
    void sort_column(const NMHDR& notice){
        if(currentSort && currentSort->click(rows,notice)) apply_sort();
    }
    void fill_selected_id(){
        if(page==Page::users) return;
        const std::wstring_view command=selected().command;
        if(command!=L"drop-session" && command!=L"approve-device" && command!=L"revoke-device" &&
           command!=L"verify-backup" && command!=L"restore-backup" &&
           command!=L"remote-backup-restore" && command!=L"push-backup-restore") return;
        const int item=selected_record();
        if(item>=0 && static_cast<size_t>(item)<rowIds.size() && !rowIds[item].empty())
            SetWindowTextW(edits[first],rowIds[item].c_str());
    }
    void open_billing(int row){
        const auto item=record_index(row);
        if(!editing_translation() || !showingRows || item<0 || static_cast<size_t>(item)>=rowIds.size()) return;
        const auto& id=rowIds[item];
        const auto url=id==L"openai-billing"?L"https://platform.openai.com/settings/organization/billing/overview":
            id==L"deepseek-billing"?L"https://platform.deepseek.com/usage":nullptr;
        if(url && reinterpret_cast<INT_PTR>(ShellExecuteW(handle,L"open",url,nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(handle,L"기본 브라우저를 열 수 없습니다.",L"API 결제",MB_OK|MB_ICONWARNING);
    }
    void pick_account(int item){
        item=record_index(item);
        const std::wstring_view command=selected().command;
        if(page!=Page::users || foreground_task() || !showingRows ||
           (command!=L"update-account" && command!=L"reset-password" && command!=L"revoke-user") ||
           item<0 || static_cast<size_t>(item)>=rowIds.size()) return;
        update_text(edits[first],rowIds[item].c_str());
        SetFocus(edits[selected().fields[1]?second:first]);
    }
    void table(std::initializer_list<const wchar_t*> headers,bool withSystemIcons=false,bool withLogTimes=false){
        rowIds.clear();
        rowValues.clear();
        releaseStates.clear();
        deviceStates.clear();
        ListView_DeleteAllItems(rows);
        if(withSystemIcons!=systemTable){
            systemTable=withSystemIcons;
            ListView_SetImageList(rows,systemTable?systemIcons:nullptr,LVSIL_SMALL);
        }
        logTable=withLogTimes;
        std::wstring sortKey;
        for(const auto* header:headers) sortKey+=std::wstring(header)+L"\n";
        const auto [sort, fresh]=sortPreferences.try_emplace(std::move(sortKey));
        currentSort=&sort->second;
        if(fresh) currentSort->column=-1;
        ui::set_report_alert_column(rows,logTable?1:-1);
        while(ListView_DeleteColumn(rows,0)){}
        int column=0;
        for(const auto* title:headers){
            LVCOLUMNW value{};
            value.mask=LVCF_TEXT;
            value.pszText=const_cast<wchar_t*>(title);
            ListView_InsertColumn(rows,column++, &value);
        }
        showingRows=true;
    }
    void add_row(std::wstring id,std::initializer_list<std::wstring> cells,int image=-1){
        rowIds.push_back(std::move(id));
        rowValues.emplace_back(cells);
        LVITEMW item{};
        item.mask=LVIF_TEXT|LVIF_PARAM;
        item.lParam=static_cast<LPARAM>(rowIds.size()-1);
        if(image>=0){
            item.mask|=LVIF_IMAGE;
            item.iImage=image;
        }
        item.iItem=static_cast<int>(rowIds.size()-1);
        item.pszText=const_cast<wchar_t*>(cells.begin()->c_str());
        const int index=ListView_InsertItem(rows,&item);
        int column=1;
        for(auto cell=cells.begin()+1;cell!=cells.end();++cell){
            ListView_SetItemText(rows,index,column++,const_cast<wchar_t*>(cell->c_str()));
        }
    }
    void remember_account(const json::JsonObject& entry){
        auto id=json_text(entry,L"id");
        auto name=json_text(entry,L"displayName");
        if(name.empty()) name=json_text(entry,L"username");
        if(!id.empty() && !name.empty()) accountNames.insert_or_assign(std::move(id),std::move(name));
    }
    void remember_accounts(const json::JsonArray& accounts){
        if(!accounts) return;
        accountNames.clear();
        for(const auto& item:accounts)
            if(item.ValueType()==json::JsonValueType::Object) remember_account(item.GetObject());
    }
    std::wstring audit_account(const json::JsonObject& entry) const{
        const auto id=json_text(entry,L"userId");
        if(id.empty()) return L"계정 미확인";
        const auto account=accountNames.find(id);
        return account!=accountNames.end()?account->second:L"이름 미상";
    }
    bool display_audit(std::wstring& value){
        const auto records=read_array(value);
        if(!records){
            value=L"인증 감사 기록의 응답 형식을 읽을 수 없습니다.";
            return false;
        }
        table({L"발생 시각 (현지)",L"계정",L"작업",L"접속 위치"});
        for(auto index=records.Size();index>0;--index){
            const auto record=records.GetAt(index-1);
            if(record.ValueType()!=json::JsonValueType::Object) continue;
            const auto entry=record.GetObject();
            const auto code=json_text(entry,L"action");
            add_row({}, {event_time(entry,L"time"),audit_account(entry),audit_action(code),
                         audit_source(json_text(entry,L"source"),code)});
        }
        if(rowIds.empty()) value=L"표시할 인증 감사 기록이 없습니다.";
        return !rowIds.empty();
    }
    bool display_system(std::wstring& value){
        std::map<std::wstring,std::wstring> readings;
        std::wistringstream response(value);
        for(std::wstring line;std::getline(response,line);){
            if(!line.empty() && line.back()==L'\r') line.pop_back();
            const auto split=line.find(L'=');
            if(split!=std::wstring::npos) readings.insert_or_assign(line.substr(0,split),line.substr(split+1));
        }
        if(readings[L"nexus-system"]!=L"1"){
            value=L"Android 시스템 상태 응답을 읽을 수 없습니다.";
            return false;
        }
        const auto metric=[&](const wchar_t* key,std::wstring fallback=L"조회 불가"){
            const auto found=readings.find(key);
            return found==readings.end() || found->second.empty()?std::move(fallback):found->second;
        };
        const auto number=[&](const wchar_t* key){
            const auto raw=metric(key,L"");
            return raw.empty() || raw.find_first_not_of(L"0123456789")!=std::wstring::npos?0ULL:wcstoull(raw.c_str(),nullptr,10);
        };
        const auto size=[&](const wchar_t* key){
            return readings.contains(key)?storage_size(number(key)):std::wstring(L"조회 불가");
        };
        const auto percent=[&](const wchar_t* key,std::wstring fallback=L"조회 불가"){
            const auto raw=metric(key,L"");
            return raw.empty()?std::move(fallback):raw+L"%";
        };
        const auto row=[&](const wchar_t* group,const wchar_t* name,std::wstring result){
            const auto index=std::find_if(std::begin(systemGroups),std::end(systemGroups),
                [&](const auto* category){return std::wstring_view(group)==category;});
            add_row({}, {group,name,std::move(result)},
                index==std::end(systemGroups)?-1:static_cast<int>(index-std::begin(systemGroups)));
        };
        table({L"분류",L"항목",L"현재 값"},true);
        row(L"장치",L"모델",metric(L"device"));
        row(L"장치",L"Android · 커널",metric(L"android")+L" · "+metric(L"kernel"));
        const auto uptime=number(L"uptime_seconds");
        if(readings.contains(L"uptime_seconds"))
            row(L"장치",L"가동 시간",std::to_wstring(uptime/86400)+L"일 "+std::to_wstring(uptime/3600%24)+L"시간 "+std::to_wstring(uptime/60%60)+L"분");
        row(L"CPU",L"칩셋 · 논리 코어",metric(L"silicon")+L" · "+metric(L"cpu_count")+L" 코어");
        row(L"CPU",L"기기 전체 사용률",percent(L"device_cpu",L"Android 권한으로 조회 제한"));
        row(L"CPU",L"서버 사용률 (코어 1개 기준)",percent(L"process_cpu"));
        row(L"CPU",L"평균 부하 (1분 / 5분 / 15분)",metric(L"load_average"));
        const auto memory=number(L"memory_total_kib"), available=number(L"memory_available_kib");
        row(L"메모리",L"전체 RAM",size(L"memory_total_kib"));
        if(memory && readings.contains(L"memory_available_kib") && available<=memory)
            row(L"메모리",L"사용 중인 RAM",storage_size(memory-available)+L" ("+std::to_wstring((memory-available)*100/memory)+L"%)");
        row(L"메모리",L"사용 가능한 RAM",size(L"memory_available_kib"));
        const auto swap=number(L"swap_total_kib"),swapFree=number(L"swap_free_kib");
        if(readings.contains(L"swap_total_kib") && readings.contains(L"swap_free_kib") && swapFree<=swap)
            row(L"메모리",L"스왑 사용량 / 전체",storage_size(swap-swapFree)+L" / "+storage_size(swap));
        row(L"서버 프로세스",L"프로세스 ID",metric(L"pid",L"실행 중인 프로세스 확인 불가"));
        if(readings.contains(L"pid")){
            row(L"서버 프로세스",L"현재 / 최대 RAM",size(L"process_rss_kib")+L" / "+size(L"process_peak_kib"));
            row(L"서버 프로세스",L"스레드 수",metric(L"process_threads"));
        }
        row(L"저장 장치",L"서버 데이터 볼륨",metric(L"disk_device"));
        const auto diskUsed=number(L"disk_used_kib"),diskAvailable=number(L"disk_available_kib");
        row(L"저장 장치",L"전체 용량",size(L"disk_total_kib"));
        if(diskUsed+diskAvailable>0)
            row(L"저장 장치",L"사용 중",storage_size(diskUsed)+L" ("+std::to_wstring(diskUsed*100/(diskUsed+diskAvailable))+L"%)");
        row(L"저장 장치",L"사용 가능",size(L"disk_available_kib"));
        const auto inodeTotal=number(L"inode_total");
        if(inodeTotal)
            row(L"저장 장치",L"파일 항목 사용률",std::to_wstring(number(L"inode_used")*100/inodeTotal)+L"%");
        row(L"GPU",L"모델 또는 Vulkan 드라이버",metric(L"gpu_model",metric(L"gpu_driver")));
        row(L"GPU",L"GPU 사용률",percent(L"gpu_busy",L"Android 권한으로 조회 제한"));
        bool temperatures=false;
        for(const auto& [key,reading]:readings){
            if(!key.starts_with(L"temperature_")) continue;
            row(L"온도",key.c_str()+12,reading+L" °C");
            temperatures=true;
        }
        if(!temperatures) row(L"온도",L"장치 온도",L"Android 권한으로 조회 제한");
        return true;
    }
    bool display_logs(std::wstring& value){
        constexpr std::wstring_view marker=L"[NEXUS-REQUEST] ";
        table({L"발생 시각 (현지)",L"처리 시간",L"응답 코드",L"요청 또는 메시지"},false,true);
        std::wistringstream lines(value);
        for(std::wstring line;std::getline(lines,line);){
            if(!line.empty() && line.back()==L'\r') line.pop_back();
            if(line.empty()) continue;
            const auto runitTime=read_log_prefix(line);
            json::JsonObject entry{nullptr};
            if(line.starts_with(marker) &&
                json::JsonObject::TryParse(winrt::hstring(std::wstring_view(line).substr(marker.size())),entry)){
                std::wostringstream elapsed;
                elapsed<<std::fixed<<std::setprecision(1)<<entry.GetNamedNumber(L"durationMs",0)<<L" ms";
                const auto status=entry.GetNamedValue(L"status",nullptr);
                const auto code=status&&status.ValueType()==json::JsonValueType::Number?
                    std::to_wstring(static_cast<int>(status.GetNumber())):L"연결 끊김";
                const auto requestTime=event_time(entry,L"time");
                add_row({}, {requestTime==L"시각 미상"?runitTime:requestTime,elapsed.str(),code,
                    json_text(entry,L"method")+L" "+json_text(entry,L"route")});
            }else add_row({}, {runitTime,L"—",L"—",line});
        }
        if(rowIds.empty()) value=L"표시할 서버 로그가 없습니다.";
        else ListView_EnsureVisible(rows,static_cast<int>(rowIds.size()-1),FALSE);
        return !rowIds.empty();
    }
    bool display_accounts(std::wstring& value,bool withSessions){
        json::JsonArray accounts{nullptr};
        std::map<std::wstring,size_t> counts;
        if(withSessions){
            json::JsonObject snapshot{nullptr};
            if(!json::JsonObject::TryParse(winrt::hstring(value),snapshot)){
                value=L"계정별 활성 세션을 조회할 수 없습니다.";
                return false;
            }
            accounts=snapshot.GetNamedArray(L"accounts");
            for(const auto& session:snapshot.GetNamedArray(L"sessions")){
                const auto id=json_text(session.GetObject(),L"userId");
                if(!id.empty()) ++counts[id];
            }
        }else accounts=read_array(value);
        if(!accounts) return false;
        remember_accounts(accounts);
        if(withSessions) table({L"표시 이름",L"계정",L"권한",L"상태",L"활성 세션"});
        else table({L"표시 이름",L"계정",L"권한",L"상태"});
        for(const auto& item:accounts){
            const auto entry=item.GetObject();
            const auto id=json_text(entry,L"id");
            const auto name=json_text(entry,L"displayName"), username=json_text(entry,L"username");
            const auto* role=json_text(entry,L"role")==L"admin"?L"관리자":L"사용자";
            const auto* status=entry.GetNamedBoolean(L"enabled",false)?L"활성":L"비활성";
            if(withSessions){
                const auto found=counts.find(id);
                add_row(id,{name,username,role,status,found==counts.end()?L"세션 없음":std::to_wstring(found->second)+L"개 연결 중"});
            }else add_row(id,{name,username,role,status});
        }
        if(rowIds.empty()) value=L"조회된 계정이 없습니다.";
        return !rowIds.empty();
    }
    bool display_releases(std::wstring& value){
        const auto records=read_array(value);
        if(!records){
            value=L"서버 코드 릴리스 목록을 조회할 수 없습니다.";
            return false;
        }
        table({L"릴리스 ID",L"버전",L"상태",L"빌드 시각 (현지)"});
        for(const auto& item:records){
            const auto entry=item.GetObject();
            const auto id=json_text(entry,L"id");
            auto version=json_text(entry,L"version");
            for(const auto& [suffix,label]:{std::pair{L"-alpha.",L" Alpha "},std::pair{L"-beta.",L" Beta "},std::pair{L"-rc.",L" RC "}}){
                if(const auto at=version.find(suffix);at!=std::wstring::npos){
                    version.replace(at,wcslen(suffix),label);
                    break;
                }
            }
            const auto releaseState=json_text(entry,L"state");
            const auto* caption=releaseState==L"current"?L"현재 실행 중":
                releaseState==L"previous"?L"이전 릴리스":L"준비 완료";
            const auto time=json_text(entry,L"builtAt").empty()?L"—":event_time(entry,L"builtAt");
            releaseStates.push_back(releaseState);
            add_row(id,{id,version.empty()?L"—":version,caption,time});
        }
        if(rowIds.empty()) value=L"조회된 서버 코드 릴리스가 없습니다.";
        return !rowIds.empty();
    }
    bool display_services(std::wstring& value){
        json::JsonObject settings{nullptr};
        if(!json::JsonObject::TryParse(winrt::hstring(value),settings)){
            value=L"저장된 서비스 설정을 읽을 수 없습니다.";
            return false;
        }
        const auto relayValue=settings.GetNamedValue(L"continuity");
        const auto turnValue=settings.GetNamedValue(L"turn");
        const auto stun=join_addresses(settings.GetNamedArray(L"stunUrls"));
        const auto relay=relayValue.ValueType()==json::JsonValueType::Null?json::JsonObject{nullptr}:relayValue.GetObject();
        const auto turn=turnValue.ValueType()==json::JsonValueType::Null?json::JsonObject{nullptr}:turnValue.GetObject();
        const auto relayUrl=relay?json_text(relay,L"url"):std::wstring{};
        const auto fingerprint=relay?json_text(relay,L"fingerprint"):std::wstring{};
        const auto turnUrls=turn?join_addresses(turn.GetNamedArray(L"urls")):std::wstring{};
        const auto lifetime=turn?std::to_wstring(static_cast<int>(turn.GetNamedNumber(L"ttlSeconds"))):std::wstring{};
        if(editing_ice_or_relay()){
            const std::wstring_view operation=selected().command;
            if(operation==L"continuity-configure"){
                update_text(edits[first],relayUrl.c_str());
                update_text(edits[third],fingerprint.c_str());
            }else if(operation==L"stun-configure"){
                update_text(edits[first],stun.c_str());
            }else{
                update_text(edits[first],turnUrls.c_str());
                update_text(edits[third],lifetime.c_str());
            }
            settingsFormReady=true;
        }
        table({L"항목",L"저장된 설정"});
        add_row({}, {L"Continuity 주소",relayUrl.empty()?L"서버 내부에 저장":relayUrl});
        if(relay){
            add_row({}, {L"릴레이 토큰",relay.GetNamedBoolean(L"tokenConfigured",false)?L"등록됨":L"미등록"});
            add_row({}, {L"TLS 지문",fingerprint.empty()?L"미등록":fingerprint});
        }
        add_row({}, {L"STUN 주소",stun.empty()?L"미설정":stun});
        add_row({}, {L"TURN 주소",turnUrls.empty()?L"미설정":turnUrls});
        if(turn){
            add_row({}, {L"TURN 공유 비밀",turn.GetNamedBoolean(L"secretConfigured",false)?L"등록됨":L"미등록"});
            add_row({}, {L"TURN 인증 수명",lifetime+L"초"});
        }
        return true;
    }
    bool display_translation(std::wstring& value){
        json::JsonObject snapshot{nullptr};
        if(!json::JsonObject::TryParse(winrt::hstring(value),snapshot)){
            value=L"서버 번역 상태를 읽을 수 없습니다.";
            return false;
        }
        const auto settings=snapshot.GetNamedObject(L"settings");
        const auto credentials=snapshot.GetNamedObject(L"credentialStates");
        const auto provider=json_text(settings,L"provider");
        translationState=json_text(snapshot,L"serviceState");
        const int providerItem=provider==L"openai"?0:provider==L"deepseek"?1:-1;
        if(editing_translation()){
            SendMessageW(translationProvider,CB_SETCURSEL,providerItem,0);
            settingsFormReady=providerItem>=0;
        }
        table({L"항목",L"현재 설정"});
        add_row({}, {L"번역 서비스",translationState==L"running"?L"실행 중":translationState==L"stopped"?L"중지됨":
            translationState==L"removed"?L"사용 안 함":L"확인 불가"});
        add_row({}, {L"번역 공급자",providerItem==0?L"OpenAI":providerItem==1?L"DeepSeek":L"확인 불가"});
        add_row({}, {L"OpenAI 키",credentials.GetNamedBoolean(L"openai",false)?L"등록됨":L"미등록"});
        add_row({}, {L"DeepSeek 키",credentials.GetNamedBoolean(L"deepseek",false)?L"등록됨":L"미등록"});
        const auto metrics=snapshot.GetNamedObject(L"metrics",json::JsonObject{});
        if(metrics.HasKey(L"usage")){
            const auto usage=metrics.GetNamedObject(L"usage");
            const auto since=json_text(usage,L"since");
            add_row({}, {L"서버 집계 (UTC)",json_text(usage,L"month")+
                (since.empty()?L" · 사용 기록 없음":L" · 최초 집계 "+since)});
            const auto count=[](const json::JsonObject& entry,const wchar_t* key){
                return std::to_wstring(static_cast<unsigned long long>(entry.GetNamedNumber(key,0)));
            };
            for(const auto key:{L"openai",L"deepseek"}){
                const auto entry=usage.GetNamedObject(key);
                auto detail=count(entry,L"requests")+L"건 · "+count(entry,L"tokens")+L" 토큰";
                if(entry.GetNamedNumber(L"missing",0)>0) detail+=L" (토큰 미제공 "+count(entry,L"missing")+L"건)";
                add_row({}, {std::wstring_view(key)==L"openai"?L"OpenAI 텍스트":L"DeepSeek 텍스트",detail});
            }
            add_row({}, {L"OpenAI 음성 통역",L"연결 "+count(usage.GetNamedObject(L"openai"),L"connections")+L"회"});
        }else add_row({}, {L"서버 집계",L"조회 불가"});
        if(metrics.GetNamedBoolean(L"incomplete",false)) add_row({}, {L"집계 주의",L"일부 사용 기록 누락 가능"});
        const auto balance=json_text(metrics,L"deepseekBalance");
        add_row({}, {L"DeepSeek 잔액",!credentials.GetNamedBoolean(L"deepseek",false)?L"키 미등록":
            balance.empty()?L"조회 불가 · 새로 고침으로 재시도":balance});
        add_row(L"openai-billing",{L"OpenAI 잔액·만료일",L"공식 결제 페이지 열기 ↗ (더블클릭 또는 Enter)"});
        add_row(L"deepseek-billing",{L"DeepSeek 사용·만료",L"공식 계정 페이지 열기 ↗ (더블클릭 또는 Enter)"});
        return true;
    }
    void observe_devices(const json::JsonArray& records){
        std::map<std::wstring,double> current;
        for(const auto& record:records){
            const auto entry=record.GetObject();
            if(json_text(entry,L"state")!=L"pending") continue;
            const auto id=json_text(entry,L"id");
            const double sequence=entry.GetNamedNumber(L"requestSequence",0);
            current[id]=sequence;
            const auto old=pendingDevices.find(id);
            if(deviceBaseline && (old==pendingDevices.end() || old->second!=sequence)){
                ui::CompletionNotice notice{};
                notice.title=L"기기 승인 요청";
                const auto user=accountNames.find(json_text(entry,L"user"));
                if(user!=accountNames.end()) notice.detail=json_text(entry,L"name")+L" · "+user->second;
                else notice.detail=json_text(entry,L"name");
                notice.actionLabel=L"기기 승인 열기";
                notice.action=[this]{open_page(Page::settings,1);};
                notice.group=id;
                toasts.push(handle,theme,std::move(notice));
            }
        }
        pendingDevices=std::move(current);
        deviceBaseline=true;
    }
    void poll_devices(){
        if(connected&&!task){
            auto payload=input();
            if(!payload.empty()) run(L"device-notifications",std::move(payload),false,true);
        }
    }
    void observe_device_response(const std::wstring& value){
        try{ if(const auto devices=read_array(value)) observe_devices(devices); }
        catch(const winrt::hresult_error&){}
    }
    bool display(std::wstring_view action,std::wstring& value){
        using namespace winrt::Windows::Data::Json;
        if(action==L"accounts" || action==accountSessions) return display_accounts(value,action==accountSessions);
        if(action==L"release-list") return display_releases(value);
        if(action==L"services") return display_services(value);
        if(action==L"translation-status") return display_translation(value);
        if(action==L"audit") return display_audit(value);
        if(action==L"system-status") return display_system(value);
        if(action==L"logs") return display_logs(value);
        if(action==L"log-settings" || action==L"configure-logs"){
            JsonObject settings{nullptr};
            logSettingsReady=JsonObject::TryParse(winrt::hstring(value),settings);
            if(logSettingsReady){
                for(size_t index=0;index<logOptions.size();++index){
                    const bool enabled=settings.GetNamedBoolean(winrt::hstring(nexus::from_utf8(logKeys[index])),false);
                    const auto check=enabled?BST_CHECKED:BST_UNCHECKED;
                    if(SendMessageW(logOptions[index],BM_GETCHECK,0,0)!=check)
                        SendMessageW(logOptions[index],BM_SETCHECK,check,0);
                }
                value.clear();
            }
            return false;
        }
        if(action==L"create-account" || action==L"update-account" || action==L"reset-password"){
            JsonObject account{nullptr};
            if(JsonObject::TryParse(winrt::hstring(value),account)) remember_account(account);
        }
        if(action==L"backups"){
            table({L"백업 ID",L"Android 경로"});
            std::wistringstream records(value);
            for(std::wstring path;std::getline(records,path);){
                if(!path.empty() && path.back()==L'\r') path.pop_back();
                if(path.empty()) continue;
                const auto id=path.substr(path.find_last_of(L'/')+1);
                add_row(id,{id,path});
            }
            if(rowIds.empty()) value=L"등록된 로컬 백업이 없습니다.";
            return !rowIds.empty();
        }
        if(action==L"remote-backup-list" || action==L"push-backup-list"){
            const bool push=action==L"push-backup-list";
            JsonArray list{nullptr};
            if(push){
                JsonObject pageData{nullptr};
                if(!JsonObject::TryParse(winrt::hstring(value),pageData)) return false;
                list=pageData.GetNamedArray(L"snapshots");
                nextBackupCursor=json_text(pageData,L"nextCursor");
            }else list=read_array(value);
            if(!list) return false;
            table({L"스냅샷 ID",L"생성 시각",L"파일 수",L"상태"});
            for(const auto& item:list){
                const auto record=item.GetObject();
                const auto id=json_text(record,L"id");
                const bool valid=record.GetNamedBoolean(L"valid",true);
                add_row(valid?id:std::wstring{}, {id,event_time(record,L"created"),
                    std::to_wstring(static_cast<int>(record.GetNamedNumber(L"files",0))),valid?L"복원 가능":L"검증 실패"});
            }
            if(rowIds.empty()) value=L"등록된 스냅샷이 없습니다.";
            return !rowIds.empty();
        }
        if(action==L"remote-backup-status" || action==L"push-backup-status"){
            JsonObject info{nullptr};
            if(!JsonObject::TryParse(winrt::hstring(value),info)) return false;
            table({L"항목",L"현재 설정"});
            if(action==L"remote-backup-status"){
                const auto folder=json_text(info,L"repository");
                update_text(edits[first],folder.c_str());
                add_row({}, {L"공유 폴더",folder.empty()?L"미연결":folder});
            }else{
                const auto url=json_text(info,L"url");
                const bool enabled=info.GetNamedBoolean(L"enabled",false);
                const int minutes=static_cast<int>(info.GetNamedNumber(L"intervalMs",0)/60000);
                const std::wstring_view current=selected().command;
                if(current==L"push-backup-connect"){
                    update_text(edits[first],url.c_str());
                    update_text(edits[second],json_text(info,L"fingerprint").c_str());
                }else if(current==L"push-backup-schedule") update_text(edits[first],std::to_wstring(enabled?minutes:0).c_str());
                add_row({}, {L"수신 서버",url.empty()?L"미연결":url});
                add_row({}, {L"자동 백업",enabled?std::to_wstring(minutes)+L"분 간격":L"꺼짐"});
                add_row({}, {L"실행 상태",info.GetNamedBoolean(L"running",false)?L"백업 진행 중":L"대기"});
                add_row({}, {L"최근 성공",event_time(info,L"lastSuccess")});
                add_row({}, {L"다음 실행",event_time(info,L"next")});
                const auto failure=json_text(info,L"lastError");
                if(!failure.empty()) add_row({}, {L"최근 오류",failure});
            }
            return true;
        }
        if(action==L"status"){
            const auto begin=value.find(L'{');
            if(begin==std::wstring::npos) return false;
            JsonObject status{nullptr};
            if(!JsonObject::TryParse(winrt::hstring(std::wstring_view(value).substr(begin)),status)) return false;
            const auto network=status.GetNamedObject(L"network");
            const auto bind=network.GetNamedString(L"host",L"");
            const auto port=std::to_wstring(static_cast<int>(network.GetNamedNumber(L"port",0)));
            if(editing_network()){
                update_text(edits[first],bind.c_str());
                update_text(edits[second],port.c_str());
                settingsFormReady=true;
            }
            value=std::wstring(L"서버 서비스  ")+service_label(service)+L"\nHTTPS  "+
                (status.GetNamedBoolean(L"httpsReady",false)?L"응답 정상":L"응답 대기 중") +
                L"\n수신 주소  "+bind.c_str()+L":"+port+
                L"\nContinuity  "+(status.GetNamedString(L"continuity",L"local")==L"external"?L"외부 릴레이":L"로컬 저장")+
                L"\nTURN  "+(status.GetNamedBoolean(L"turn",false)?L"설정됨":L"미설정")+
                L"\n남은 디스크 공간  "+std::to_wstring(static_cast<unsigned long long>(status.GetNamedNumber(L"freeBytes",0)/1048576))+L" MB";
            if(status.GetNamedValue(L"fingerprint").ValueType()==JsonValueType::String)
                value+=L"\nTLS 지문  "+std::wstring(status.GetNamedString(L"fingerprint"));
            return false;
        }
        if(action!=L"sessions" && action!=L"devices") return false;
        const auto records=read_array(value);
        if(!records) return false;
        if(action==L"sessions") table({L"계정",L"접속 주소",L"시작"});
        else table({L"기기 이름",L"계정",L"상태",L"등록 시각",L"기기 지문"});
        for(uint32_t i=0;i<records.Size();++i){
            const auto entry=records.GetObjectAt(i);
            const auto str=[&](const wchar_t* key){return std::wstring(entry.GetNamedString(key,L""));};
            if(action==L"sessions")
                add_row(str(L"id"),{str(L"username"),str(L"source"),event_time(entry,L"created")});
            else{
                const auto deviceState=str(L"state");
                deviceStates.push_back(deviceState);
                const auto actor=accountNames.find(str(L"user"));
                add_row(str(L"id"),{str(L"name"),actor!=accountNames.end()?actor->second:str(L"user"),
                    deviceState==L"approved"?L"승인됨":deviceState==L"pending"?L"승인 요청":
                    deviceState==L"revoked"?L"승인 취소":L"확인 불가",event_time(entry,L"created"),str(L"fingerprint")});
            }
        }
        if(rowIds.empty()) value=L"조회된 항목이 없습니다.";
        return !rowIds.empty();
    }
    void complete_task(UINT_PTR sequence){
        if(!task || task->sequence!=sequence) return;
        nexus::Result result;
        std::wstring accounts;
        ServiceState observed;
        ULONGLONG elapsed{};
        {
            std::lock_guard lock(task->mutex);
            result=std::move(task->result);
            accounts=std::move(task->accounts);
            observed=task->service;
            elapsed=task->elapsed;
        }
        const bool connecting=task->connecting;
        const bool reading=task->reading;
        const auto action=std::move(task->action);
        const auto notice=std::move(task->completionNotice);
        task.reset();
        if(action==L"initialize"){
            set_status(result.exitCode?request_error(result.text):L"최초 관리자 계정을 만들고 서버를 시작했습니다.",elapsed);
            if(result.exitCode) update_text(output,result.text.c_str());
            label_fields();
            if(!result.exitCode) toggle_connection();
            return;
        }
        if(action==L"device-notifications"){
            if(!result.exitCode){
                observe_device_response(result.text);
                const auto cached=readResults.find(L"devices");
                const bool changed=cached==readResults.end() || cached->second.text!=result.text;
                readResults.insert_or_assign(L"devices",ReadResult{result.text,GetTickCount64(),elapsed});
                if(changed && view_query()==L"devices") show_result(L"devices",std::move(result),nullptr);
            }
            if(queuedRead) read_selected();
            return;
        }
        const bool status=connecting || action==L"status" ||
            std::ranges::find(serviceCommands,std::wstring_view(action))!=std::end(serviceCommands);
        const auto displayedAction=status?std::wstring_view(L"status"):std::wstring_view(action);
        if(status) service=observed;
        if(action==L"activate-release") service=observed;
        if(connecting && !result.exitCode){
            connected=true;
            choices_for(Page::overview);
            SetFocus(connect);
            try { remember_accounts(read_array(accounts)); }
            catch(const winrt::hresult_error&) {}
            SetTimer(handle,devicePoll,30000,nullptr);
            PostMessageW(handle,WM_TIMER,devicePoll,0);
        }else if(result.exitCode && (result.text.find(L"INVALID_CREDENTIALS")!=std::wstring::npos ||
                    result.text.find(L"ADMIN_REQUIRED")!=std::wstring::npos ||
                    result.text.find(L"PASSWORD_CHANGE_REQUIRED")!=std::wstring::npos)){
            disconnect();
        }
        if(!result.exitCode && action==L"devices") observe_device_response(result.text);
        if(!result.exitCode && (reading || status))
            readResults.insert_or_assign(std::wstring(displayedAction),ReadResult{result.text,GetTickCount64(),elapsed});
        if(connected && reading && action!=view_query()){
            label_fields();
            if(queuedRead) read_selected();
            return;
        }
        if(!result.exitCode && !reading && action==selected().command){
            const auto& operation=selected();
            if(operation.secret>=0) update_text(edits[first+operation.secret],L"");
            if(editing_translation()) SendMessageW(removeCredential,BM_SETCHECK,BST_UNCHECKED,0);
        }
        if(!result.exitCode && !reading && connected && action==selected().command && editing_settings()){
            const auto* message=editing_network()?L"접속 설정을 저장했습니다. 서버를 시작하면 적용됩니다.":
                editing_translation()?L"서버 번역 설정을 저장했습니다.":L"설정을 저장했습니다. 서버를 재시작하면 적용됩니다.";
            read_selected(true,message);
            set_status(message);
            return;
        }
        if(!result.exitCode && action==L"translation-manage"){
            read_selected(true,L"서버 번역 서비스 상태를 변경했습니다.");
            set_status(L"서버 번역 서비스 상태를 변경했습니다.",elapsed);
            return;
        }
        if(!result.exitCode && (action==L"approve-device" || action==L"revoke-device")){
            const auto* message=action==L"approve-device"?L"기기를 승인했습니다.":L"기기 승인을 취소했습니다.";
            read_selected(true,message);
            set_status(message,elapsed);
            return;
        }
        if(!result.exitCode && action==L"company-logo"){
            update_text(output,L"회사 로고를 등록했습니다. 다음 문서 출력부터 새 로고가 적용됩니다.");
            set_status(L"회사 로고 등록 완료");
            return;
        }
        if(!result.exitCode && (action==L"stage-release" || action==L"activate-release")){
            const auto* message=action==L"stage-release"?L"릴리스 전송과 검증을 완료했습니다.":
                L"선택한 코드로 전환했고 HTTPS 응답을 확인했습니다.";
            read_selected(true,message);
            set_status(message);
            return;
        }
        if(connected && page==Page::users && !reading && !status){
            label_fields();
            if(result.exitCode){
                const auto* message=request_error(result.text);
                showingRows=false;
                label_fields();
                show_result(displayedAction,std::move(result),message,elapsed);
            }else{
                read_selected(true,L"계정 작업을 완료했습니다.");
                set_status(L"작업 완료 · 계정 목록 갱신 중…");
            }
            return;
        }
        std::wstring summary=connecting?L"서버에 접속했습니다.":reading?L"조회 완료":L"서버 작업 완료";
        if(result.exitCode) summary=request_error(result.text);
        if(!notice.empty()) summary=result.exitCode?notice+L" 결과 목록은 갱신하지 못했습니다.":notice;
        show_result(displayedAction,std::move(result),summary.c_str(),elapsed);
    }
    void show_result(std::wstring_view action,nexus::Result result,const wchar_t* summary,
                     std::optional<ULONGLONG> elapsed=std::nullopt){
        const bool settingsRead=editing_settings()&&action==view_query();
        std::wstring selectedId;
        if(showingRows){
            const int selectedRow=selected_record();
            if(selectedRow>=0 && static_cast<size_t>(selectedRow)<rowIds.size()) selectedId=rowIds[selectedRow];
        }
        if(settingsRead) settingsFormReady=false;
        showingRows=false;
        try{
            if(!result.exitCode) showingRows=display(action,result.text);
        }catch(const winrt::hresult_error&){
            showingRows=false;
            if(action==L"audit") result.text=L"인증 감사 기록의 응답 형식을 읽을 수 없습니다.";
            if(action==L"log-settings" || action==L"configure-logs") logSettingsReady=false;
            if(settingsRead) result.text=L"저장된 설정을 읽을 수 없습니다. 새로 고침을 눌러 다시 시도하세요.";
        }
        if(result.exitCode && action==L"log-settings") logSettingsReady=false;
        if(showingRows) apply_sort();
        if(showingRows && !selectedId.empty()){
            const auto selectedRow=std::ranges::find(rowIds,selectedId);
            if(selectedRow!=rowIds.end()){
                const int index=visual_row(static_cast<int>(selectedRow-rowIds.begin()));
                ListView_SetItemState(rows,index,LVIS_SELECTED,LVIS_SELECTED);
                ListView_EnsureVisible(rows,index,FALSE);
            }
        }
        label_fields();
        layout();
        if(!summary) return;
        if(result.exitCode && action==L"configure-logs"){
            set_status(request_error(result.text),elapsed);
            return;
        }
        if(settingsRead && !result.exitCode && !settingsFormReady)
            set_status(L"저장된 설정을 확인하지 못했습니다. 새로 고침으로 다시 시도하세요.",elapsed);
        else set_status(summary,elapsed);
        if(showingRows){
            update_text(output,L"");
            return;
        }
        std::wstring outputText;
        for(size_t index=0;index<result.text.size();++index){
            if(result.text[index]==L'\n' && (index==0 || result.text[index-1]!=L'\r')) outputText.push_back(L'\r');
            outputText.push_back(result.text[index]);
        }
        update_text(output,outputText.empty() && !result.exitCode?L"반환된 항목이 없습니다.":outputText.c_str());
    }
};
LRESULT CALLBACK window_proc(HWND handle,UINT message,WPARAM wParam,LPARAM lParam){
    if(message==WM_NCCREATE){
        const auto create=reinterpret_cast<CREATESTRUCTW*>(lParam);
        auto* window=static_cast<Window*>(create->lpCreateParams);
        window->handle=handle;
        SetWindowLongPtrW(handle,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(window));
    }
    auto* window=reinterpret_cast<Window*>(GetWindowLongPtrW(handle,GWLP_USERDATA));
    if(!window) return DefWindowProcW(handle,message,wParam,lParam);
    switch(message){
    case WM_CREATE: return window->initialize()?0:-1;
    case WM_SIZE: window->layout(); return 0;
    case ui::toolbar_rows_changed: window->layout(); return 0;
    case taskComplete: window->complete_task(wParam); return 0;
    case WM_TIMER:
        if(wParam==devicePoll){window->poll_devices();return 0;}
        break;
    case WM_CLOSE: if(!window->can_close()) return 0; break;
    case WM_NOTIFY: {
        const auto* event=reinterpret_cast<const NMHDR*>(lParam);
        if(event->idFrom==rowsId && event->code==LVN_COLUMNCLICK) window->sort_column(*event);
        if(event->idFrom==rowsId && event->code==LVN_ITEMCHANGED){
            window->fill_selected_id();
            window->update_release_buttons();
            window->update_device_buttons();
        }
        if(event->idFrom==rowsId && event->code==LVN_ITEMACTIVATE)
            window->open_billing(reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem);
        if(event->idFrom==rowsId && event->code==NM_DBLCLK)
            window->pick_account(reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem);
        if(event->idFrom==operationId && event->code==TCN_SELCHANGE) window->select_operation();
        break;
    }
    case WM_GETMINMAXINFO: {
        auto* sizes=reinterpret_cast<MINMAXINFO*>(lParam);
        const auto size=ui::window_size(handle,GetDpiForWindow(handle),705,555);
        sizes->ptMinTrackSize={size.cx,size.cy};
        return 0;
    }
    case WM_DPICHANGED:
        window->appearance(LOWORD(wParam));
        ui::apply_dpi_rect(handle,*reinterpret_cast<const RECT*>(lParam));
        window->layout();
        return 0;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE: window->appearance(GetDpiForWindow(handle)); window->layout(); return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX: {
        const auto dc=reinterpret_cast<HDC>(wParam);
        SetTextColor(dc,window->context.colors().text);
        if(reinterpret_cast<HWND>(lParam)==window->state && window->toolbarBrush){
            SetBkColor(dc,window->context.colors().subtle);
            return reinterpret_cast<LRESULT>(window->toolbarBrush);
        }
        SetBkColor(dc,window->context.colors().surface);
        return reinterpret_cast<LRESULT>(window->context.surface_brush());
    }
    case WM_DRAWITEM: return ui::draw_button(window->context,*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(handle,&paint);
        RECT body{};
        GetClientRect(handle,&body);
        ui::fill(dc,paint.rcPaint,window->context.colors().surface);
        body.bottom=window->context.px(window->toolbarHeight);
        ui::paint_toolbar(dc,body,window->context,{});
        window->toolbar.paint(dc);
        EndPaint(handle,&paint);
        return 0;
    }
    case WM_COMMAND:
        if(LOWORD(wParam)>=pageId && LOWORD(wParam)<pageId+std::size(pageNames)){
            window->open_page(static_cast<Page>(LOWORD(wParam)-pageId));
            return 0;
        }
        switch(LOWORD(wParam)){
        case connectId: window->toggle_connection(); return 0;
        case connectionSettingsId:
            if(HIWORD(wParam)==BN_CLICKED) window->toggle_connection_settings();
            return 0;
        case initializeId: window->initialize_server(); return 0;
        case backupNextId: window->next_backup_page();return 0;
        case startId: case stopId: case restartId:
            window->control_service(LOWORD(wParam)-startId);
            return 0;
        case logsId: window->open_page(Page::history,1); return 0;
        case statusId: window->refresh_page(); return 0;
        case themeId: window->settings_menu(); return 0;
        case keyId: window->choose(identity); return 0;
        case hostsId: window->choose(knownHosts); return 0;
        case executeId:
            if(window->toggling_account() || window->managing_devices()) window->execute_selected(true);
            else window->execute_selected();
            return 0;
        case disableAccountId: window->execute_selected(false); return 0;
        case serviceChoiceId:
            if(HIWORD(wParam)==CBN_SELCHANGE) window->select_operation();
            return 0;
        case stageReleaseId: window->prepare_release(); return 0;
        case applyReleaseId: window->switch_release(); return 0;
        case removeCredentialId:
            if(HIWORD(wParam)==BN_CLICKED) window->label_fields();
            return 0;
        case translationStartId: case translationStopId:
            window->manage_translation(LOWORD(wParam)-translationStartId);
            return 0;
        case fieldId+static_cast<int>(first):
            if(HIWORD(wParam)==EN_CHANGE) window->update_account_buttons();
            return 0;
        }
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(handle,message,wParam,lParam);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    (void)ui::enable_per_monitor_dpi();
    const INITCOMMONCONTROLSEX common{sizeof(INITCOMMONCONTROLSEX),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES};
    InitCommonControlsEx(&common);
    Window window;
    WNDCLASSEXW type{};
    type.cbSize=sizeof(type);
    type.lpfnWndProc=window_proc;
    type.hInstance=instance;
    type.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    type.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
    type.hIconSm=type.hIcon;
    type.lpszClassName=L"FW3NexusServer";
    if(!RegisterClassExW(&type)) return 1;
    const auto handle=CreateWindowExW(0,type.lpszClassName,L"FW3 Nexus Server",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        CW_USEDEFAULT,CW_USEDEFAULT,920,690,nullptr,nullptr,instance,&window);
    if(!handle) return 1;
    ui::show_window(handle, L"FW3 Nexus Server", show);
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0){
        if(IsDialogMessageW(handle,&message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
