#include "remote_child_session.hpp"
#include "remote_channel.hpp"
#include "transfer.hpp"

#include <ole2.h>
#include <oleauto.h>
#include <taskschd.h>
#include <wrl/client.h>
#include <wtsapi32.h>

#include <memory>

namespace fw3::transfer::remote {
namespace {

using Microsoft::WRL::ComPtr;

// The Remote Desktop control exposes its child-session switch through this COM interface.
struct __declspec(uuid("302D8188-0052-4807-806A-362B628F9AC5")) RdpExtendedSettings : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE put_Property(BSTR name, VARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Property(BSTR name, VARIANT* value) = 0;
};

struct OleApartment {
    OleApartment() {
        if (FAILED(OleInitialize(nullptr))) throw Error{L"Windows 원격 데스크톱 초기화에 실패했습니다."};
    }
    ~OleApartment() { OleUninitialize(); }
};

struct AtlModule {
    HMODULE handle = LoadLibraryExW(L"atl.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    ~AtlModule() { if (handle) FreeLibrary(handle); }
};

struct HostWindow {
    HWND handle = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        L"Static", L"FW3 Transfer", WS_POPUP, 0, 0, 1280, 720, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ~HostWindow() { if (handle) DestroyWindow(handle); }
};

struct WakeEvent {
    HANDLE handle = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~WakeEvent() { if (handle) CloseHandle(handle); }
};

struct AutomationValue {
    VARIANT value{};
    AutomationValue() = default;
    AutomationValue(const AutomationValue&) = delete;
    AutomationValue& operator=(const AutomationValue&) = delete;
    explicit AutomationValue(PCWSTR text) {
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(text);
        if (!value.bstrVal) throw std::bad_alloc{};
    }
    ~AutomationValue() { VariantClear(&value); }
};

struct HandleClose {
    void operator()(void* handle) const noexcept { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, HandleClose>;

void check(HRESULT result, std::wstring_view operation) {
    if (SUCCEEDED(result)) return;
    wchar_t code[16]{};
    swprintf_s(code, L"0x%08lX", static_cast<unsigned long>(result));
    throw Error{L"Windows 자식 세션을 초기화하지 못했습니다. " + std::wstring(operation) + L" " + code};
}

HRESULT invoke(IDispatch& object, PCWSTR name, WORD action, VARIANT* argument = nullptr, VARIANT* result = nullptr) {
    auto member = const_cast<LPWSTR>(name);
    DISPID id{};
    const auto found = object.GetIDsOfNames(IID_NULL, &member, 1, LOCALE_USER_DEFAULT, &id);
    if (FAILED(found)) return found;
    DISPID put = DISPID_PROPERTYPUT;
    DISPPARAMS parameters{argument, argument ? &put : nullptr, argument ? 1u : 0u, argument ? 1u : 0u};
    return object.Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, action, &parameters, result, nullptr, nullptr);
}

bool child_active(DWORD parent, DWORD& child) noexcept {
    child = 0;
    if (!WTSGetChildSessionId(&child) || !child || child == parent || child == 0xffffffff ||
        child == WTSGetActiveConsoleSessionId()) return false;
    LPWSTR data{};
    DWORD bytes{};
    const auto queried = WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, child, WTSConnectState, &data, &bytes);
    const bool active = queried && data && bytes >= sizeof(WTS_CONNECTSTATE_CLASS) &&
        *reinterpret_cast<const WTS_CONNECTSTATE_CLASS*>(data) == WTSActive;
    if (data) WTSFreeMemory(data);
    return active;
}

struct ChildConnection {
    IDispatch& client;
    ~ChildConnection() { (void)invoke(client, L"Disconnect", DISPATCH_METHOD); }
};

class ChildHostTask {
public:
    ChildHostTask() = default;
    ChildHostTask(const ChildHostTask&) = delete;
    ChildHostTask& operator=(const ChildHostTask&) = delete;

    ~ChildHostTask() {
        if (running_) running_->Stop();
        if (registered_) folder_->DeleteTask(name_.value.bstrVal, 0);
    }

    void start(DWORD child, std::string_view viewer, bool gamepad) {
        GUID unique{};
        wchar_t identifier[39]{};
        check(CoCreateGuid(&unique), L"Task Scheduler GUID");
        if (!StringFromGUID2(unique, identifier, static_cast<int>(std::size(identifier))))
            throw Error{L"게임 호스트의 실행 ID를 만들 수 없습니다."};
        const std::wstring taskName = L"FW3 Transfer game host " + std::wstring(identifier);
        const std::wstring signalName = std::wstring(child_host_ready_prefix) + identifier;
        name_.value.vt = VT_BSTR;
        name_.value.bstrVal = SysAllocString(taskName.c_str());
        signal_.reset(CreateEventW(nullptr, TRUE, FALSE, signalName.c_str()));
        if (!name_.value.bstrVal || !signal_ || GetLastError() == ERROR_ALREADY_EXISTS)
            throw Error{L"게임 호스트의 시작 신호를 만들 수 없습니다."};

        ComPtr<ITaskService> scheduler;
        check(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&scheduler)), L"Task Scheduler");
        const VARIANT empty{};
        check(scheduler->Connect(empty, empty, empty, empty), L"Task Scheduler Connect");
        const AutomationValue root(L"\\");
        check(scheduler->GetFolder(root.value.bstrVal, folder_.GetAddressOf()), L"Task Scheduler Folder");
        ComPtr<ITaskDefinition> definition;
        check(scheduler->NewTask(0, definition.GetAddressOf()), L"New Task");
        ComPtr<IPrincipal> principal;
        check(definition->get_Principal(principal.GetAddressOf()), L"Task Principal");
        check(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN), L"Interactive Token");
        check(principal->put_RunLevel(TASK_RUNLEVEL_LUA), L"Standard User");
        ComPtr<ITaskSettings> taskSettings;
        check(definition->get_Settings(taskSettings.GetAddressOf()), L"Task Settings");
        check(taskSettings->put_DisallowStartIfOnBatteries(VARIANT_FALSE), L"Battery Start");
        check(taskSettings->put_StopIfGoingOnBatteries(VARIANT_FALSE), L"Battery Stop");
        const AutomationValue noTimeLimit(L"PT0S");
        check(taskSettings->put_ExecutionTimeLimit(noTimeLimit.value.bstrVal), L"Task Lifetime");
        ComPtr<IActionCollection> actions;
        check(definition->get_Actions(actions.GetAddressOf()), L"Task Actions");
        ComPtr<IAction> action;
        check(actions->Create(TASK_ACTION_EXEC, action.GetAddressOf()), L"Task Execute");
        ComPtr<IExecAction> execute;
        check(action.As(&execute), L"Task Command");
        auto arguments = L"--game-child-host " + std::to_wstring(child) + L" " + std::to_wstring(GetCurrentProcessId()) +
                         L" " + signalName + L" " + wide(viewer);
        if (gamepad) arguments += L" --gamepad";
        std::wstring image(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, image.data(), static_cast<DWORD>(image.size()));
        if (!length || length >= image.size()) throw Error{L"FW3 Transfer의 실행 파일을 찾을 수 없습니다."};
        image.resize(length);
        const AutomationValue executable(image.c_str()), command(arguments.c_str());
        check(execute->put_Path(executable.value.bstrVal), L"Task Path");
        check(execute->put_Arguments(command.value.bstrVal), L"Task Arguments");
        ComPtr<IRegisteredTask> task;
        check(folder_->RegisterTaskDefinition(name_.value.bstrVal, definition.Get(), TASK_CREATE, empty, empty,
              TASK_LOGON_INTERACTIVE_TOKEN, empty, task.GetAddressOf()), L"Register Game Host");
        registered_ = true;
        check(task->RunEx(empty, TASK_RUN_USE_SESSION_ID, static_cast<LONG>(child), nullptr, running_.GetAddressOf()),
              L"Run Game Host in Child Session");
    }

    [[nodiscard]] bool ready() const noexcept { return signal_ && WaitForSingleObject(signal_.get(), 0) == WAIT_OBJECT_0; }
    [[nodiscard]] bool running() const noexcept {
        TASK_STATE state{};
        return running_ && SUCCEEDED(running_->get_State(&state)) && (state == TASK_STATE_RUNNING || state == TASK_STATE_QUEUED);
    }

private:
    AutomationValue name_;
    Handle signal_;
    ComPtr<ITaskFolder> folder_;
    ComPtr<IRunningTask> running_;
    bool registered_{};
};

} // namespace

void hold_child_session(std::stop_token stop, const std::function<void(DWORD)>& ready, std::string_view viewer, bool gamepad) {
    if (stop.stop_requested()) return;
    if ((gamepad || !viewer.empty()) && !valid_device_id(viewer)) throw Error{L"유효한 뷰어 접속 키가 필요합니다."};
    DWORD parent{};
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &parent) || !parent)
        throw Error{L"게임 전용 Windows 계정에 로그인한 뒤 자식 세션을 시작하세요."};
    BOOL enabled{};
    if (!WTSIsChildSessionsEnabled(&enabled) || !enabled)
        throw Error{L"이 PC에서 Windows 자식 세션을 먼저 활성화하세요."};
    DWORD child{};
    const Handle reservation(CreateMutexW(nullptr, FALSE, L"Local\\FW3.Transfer.GameChild"));
    if (!reservation || GetLastError() == ERROR_ALREADY_EXISTS || child_active(parent, child))
        throw Error{L"이미 연결된 Windows 자식 세션이 있습니다."};

    const OleApartment apartment;
    const AtlModule atl;
    using AtlAxWinInit = BOOL (WINAPI*)();
    using AtlAxCreateControlEx = HRESULT (WINAPI*)(LPCOLESTR, HWND, IStream*, IUnknown**, IUnknown**, REFIID, IUnknown*);
#pragma warning(suppress : 4191)
    const auto init = atl.handle ? reinterpret_cast<AtlAxWinInit>(GetProcAddress(atl.handle, "AtlAxWinInit")) : nullptr;
#pragma warning(suppress : 4191)
    const auto create = atl.handle ? reinterpret_cast<AtlAxCreateControlEx>(GetProcAddress(atl.handle, "AtlAxCreateControlEx")) : nullptr;
    if (!init || !create || !init()) throw Error{L"Windows 원격 데스크톱 컨트롤을 불러올 수 없습니다."};

    const HostWindow host;
    const WakeEvent wake;
    if (!host.handle || !wake.handle || !SetLayeredWindowAttributes(host.handle, 0, 0, LWA_ALPHA))
        throw Error{L"Windows 자식 세션의 컨트롤 창을 만들 수 없습니다."};
    ComPtr<IUnknown> container, control;
    // MsRdpClient9NotSafeForScripting is hosted here by a native application, never by browser content.
    check(create(L"{8B918B82-7985-4C24-89DF-C33AD2BBFBCD}", host.handle, nullptr,
                 container.GetAddressOf(), control.GetAddressOf(), IID_NULL, nullptr), L"ActiveX");
    ComPtr<IDispatch> client;
    ComPtr<RdpExtendedSettings> extended;
    check(control.As(&client), L"Remote Desktop");
    check(control.As(&extended), L"Child Sessions");
    const AutomationValue endpoint(L"localhost"), childProperty(L"ConnectToChildSession");
    auto endpointValue = endpoint.value;
    check(invoke(*client.Get(), L"Server", DISPATCH_PROPERTYPUT, &endpointValue), L"Server");
    VARIANT yes{};
    yes.vt = VT_BOOL;
    yes.boolVal = VARIANT_TRUE;
    check(extended->put_Property(childProperty.value.bstrVal, &yes), L"ConnectToChildSession");
    for (const auto& [name, value] : {std::pair{L"DesktopWidth", 1280L}, std::pair{L"DesktopHeight", 720L},
                                      std::pair{L"ColorDepth", 32L}}) {
        VARIANT settings{};
        settings.vt = VT_I4;
        settings.lVal = value;
        check(invoke(*client.Get(), name, DISPATCH_PROPERTYPUT, &settings), name);
    }
    AutomationValue advanced;
    check(invoke(*client.Get(), L"AdvancedSettings7", DISPATCH_PROPERTYGET, nullptr, &advanced.value), L"AdvancedSettings7");
    if (advanced.value.vt != VT_DISPATCH || !advanced.value.pdispVal)
        throw Error{L"Windows 원격 데스크톱의 인증 설정을 읽을 수 없습니다."};
    check(invoke(*advanced.value.pdispVal, L"EnableCredSspSupport", DISPATCH_PROPERTYPUT, &yes), L"CredSSP");
    std::stop_callback signal(stop, [&] { SetEvent(wake.handle); });
    if (stop.stop_requested()) return;
    ShowWindow(host.handle, SW_SHOWNOACTIVATE);
    check(invoke(*client.Get(), L"Connect", DISPATCH_METHOD), L"Connect");
    const ChildConnection connection{*client.Get()};
    ChildHostTask hostTask;
    const ULONGLONG deadline = GetTickCount64() + 90'000;
    ULONGLONG hostDeadline{}, nextHostCheck{};
    DWORD acknowledged{};
    bool announced{};
    while (!stop.stop_requested()) {
        const auto result = MsgWaitForMultipleObjectsEx(1, &wake.handle, 250, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_OBJECT_0) break;
        if (result == WAIT_FAILED) throw Error{L"Windows 자식 세션의 연결 상태를 확인할 수 없습니다."};
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) return;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (child_active(parent, child)) {
            if (!acknowledged) {
                acknowledged = child;
                if (!viewer.empty()) {
                    hostTask.start(child, viewer, gamepad);
                    hostDeadline = GetTickCount64() + 20'000;
                }
            } else if (child != acknowledged) {
                throw Error{L"연결 중 Windows 자식 세션이 변경되었습니다."};
            }
            if (!announced && (viewer.empty() || hostTask.ready())) {
                announced = true;
                ready(child);
            }
            if (!announced && hostDeadline && GetTickCount64() >= hostDeadline)
                throw Error{L"Windows 자식 세션에서 FW3 게임 호스트가 준비되지 않았습니다."};
            if (announced && !viewer.empty() && GetTickCount64() >= nextHostCheck) {
                if (!hostTask.running()) throw Error{L"Windows 자식 세션의 FW3 게임 호스트가 종료되었습니다."};
                nextHostCheck = GetTickCount64() + 1000;
            }
        } else if (acknowledged) {
            throw Error{L"Windows 자식 세션의 연결이 종료되었습니다."};
        } else if (GetTickCount64() >= deadline) {
            throw Error{L"Windows 자식 세션에 연결하지 못했습니다. 게임 계정으로 다시 로그인한 뒤 시도하세요."};
        }
    }
}

} // namespace fw3::transfer::remote
