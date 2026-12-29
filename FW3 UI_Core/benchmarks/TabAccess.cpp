#include "Fw3Tabs.hpp"
#include <oleacc.h>
#include <cstdio>
#include <cwchar>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")
namespace ui=fw3::ui;

static int descriptions{};
static void CALLBACK changed(HWINEVENTHOOK,DWORD,HWND,LONG object,LONG child,DWORD,DWORD) {
    if (object==OBJID_CLIENT && child==2) ++descriptions;
}

static int run(ui::TabKind kind,bool foreground) {
    ui::Context core;
    if (!core.update_resources(96,ui::Theme::light)) return 1;
    const auto module=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        10,10,600,100,nullptr,nullptr,module,nullptr);
    ui::Tabs tabs;
    struct Cleanup { HWND w; ~Cleanup(){ if(w) DestroyWindow(w); } } cleanup{host};
    if (!host || !tabs.create(host,module,10,core,kind)) return 2;
    const auto w=tabs.window();
    ui::place(w,{0,0,600,80});
    if (!tabs.insert(0,L"Alpha") || !tabs.insert(1,L"Bravo")) return 3;
    tabs.update(0,L"Alpha",ui::TabStatus::saved);
    tabs.update(1,L"Bravo",ui::TabStatus::modified);
    tabs.select(0);
    ShowWindow(host,SW_SHOW);
    SetActiveWindow(host);
    std::printf("foreground=%d active=%d\n",GetForegroundWindow()==host,GetActiveWindow()==host);
    if (foreground && GetForegroundWindow()!=host) return 7;
    SetFocus(w);
    TabCtrl_SetCurFocus(w,0);
    IAccessible* acc{};
    if (FAILED(AccessibleObjectFromWindow(w,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,
        reinterpret_cast<void**>(&acc)))) return 4;
    const auto inspect=[&](int index,const wchar_t* caption,const wchar_t* status) {
        VARIANT child{},state{},role{};
        child.vt=VT_I4;
        child.lVal=index+1;
        BSTR name{},description{};
        acc->get_accName(child,&name);
        acc->get_accDescription(child,&description);
        acc->get_accRole(child,&role);
        acc->get_accState(child,&state);
        const bool document=kind==ui::TabKind::documents;
        const bool info=document && status ? description && !wcscmp(description,status)
            : !description || (!wcsstr(description,L"저장됨") && !wcsstr(description,L"저장하지 않은 변경 사항"));
        const bool ok=name && !wcscmp(name,caption) && role.vt==VT_I4 && role.lVal==ROLE_SYSTEM_PAGETAB &&
            state.vt==VT_I4 && bool(state.lVal&STATE_SYSTEM_SELECTED)==(tabs.selected()==index) &&
            GetFocus()==w && (!foreground || GetForegroundWindow()==host) && (GetForegroundWindow()!=host ||
            bool(state.lVal&STATE_SYSTEM_FOCUSED)==(TabCtrl_GetCurFocus(w)==index));
        std::printf("item=%d sel=%d focus=%d state=%lx role=%ld name=%u desc=%u native=%d info=%d\n",
            index,tabs.selected(),TabCtrl_GetCurFocus(w),state.lVal,role.lVal,SysStringLen(name),SysStringLen(description),ok,info);
        VariantClear(&state);
        VariantClear(&role);
        SysFreeString(name);
        SysFreeString(description);
        return ok && info;
    };
    bool valid=TabCtrl_GetCurFocus(w)==0 && tabs.selected()==0 && inspect(0,L"Alpha",L"저장됨");
    valid &= inspect(1,L"Bravo",L"저장하지 않은 변경 사항");
    SendMessageW(w,WM_KEYDOWN,VK_RIGHT,1);
    valid &= TabCtrl_GetCurFocus(w)==1 && tabs.selected()==0;
    valid &= inspect(0,L"Alpha",L"저장됨");
    valid &= inspect(1,L"Bravo",L"저장하지 않은 변경 사항");
    SendMessageW(w,WM_KEYDOWN,VK_SPACE,1);
    SendMessageW(w,WM_KEYUP,VK_SPACE,1);
    valid &= TabCtrl_GetCurFocus(w)==1 && tabs.selected()==1;
    valid &= inspect(1,L"Bravo",L"저장하지 않은 변경 사항");
    descriptions=0;
    const auto hook=SetWinEventHook(EVENT_OBJECT_DESCRIPTIONCHANGE,EVENT_OBJECT_DESCRIPTIONCHANGE,
        nullptr,changed,GetCurrentProcessId(),GetCurrentThreadId(),WINEVENT_OUTOFCONTEXT);
    tabs.update(1,L"Bravo",ui::TabStatus::saved);
    tabs.update(1,L"Bravo",ui::TabStatus::saved);
    valid &= inspect(1,L"Bravo",L"저장됨");
    tabs.insert(0,L"New");
    valid &= inspect(0,L"New",nullptr);
    valid &= inspect(2,L"Bravo",L"저장됨");
    tabs.erase(1);
    valid &= inspect(1,L"Bravo",L"저장됨");
    tabs.update(1,L"Bravo");
    valid &= inspect(1,L"Bravo",nullptr);
    const auto end=GetTickCount64()+100;
    while (GetTickCount64()<end) {
        MSG msg{};
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        MsgWaitForMultipleObjectsEx(0,nullptr,5,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    std::printf("descriptionEvents=%d\n",descriptions);
    valid &= hook && UnhookWinEvent(hook) && descriptions==(kind==ui::TabKind::documents?2:0);
    acc->Release();
    return valid?0:5;
}

int wmain(int argc,wchar_t** argv) {
    const bool foreground=argc==2 && !wcscmp(argv[1],L"--foreground");
    if (argc!=2 || (!foreground && wcscmp(argv[1],L"--window"))) return 8;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_TAB_CLASSES};
    if (!InitCommonControlsEx(&controls) || FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 6;
    const int doc=run(ui::TabKind::documents,foreground);
    const int section=run(ui::TabKind::sections,foreground);
    CoUninitialize();
    return doc ? doc : section;
}
