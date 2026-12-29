#include "Fw3Ui.hpp"
#include <oleacc.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <thread>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")
namespace ui=fw3::ui;
using Microsoft::WRL::ComPtr;
namespace {
constexpr wchar_t title[]=L"보기";
struct Apartment {
    HRESULT status;
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

bool msaa(HWND w,bool on,bool enabled) {
    ComPtr<IAccessible> acc;
    if (FAILED(AccessibleObjectFromWindow(w,static_cast<DWORD>(OBJID_CLIENT),IID_IAccessible,
        reinterpret_cast<void**>(acc.GetAddressOf())))) return false;
    VARIANT self{},role{},state{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{};
    const bool valid=SUCCEEDED(acc->get_accName(self,&name)) && name && !wcscmp(name,title) &&
        SUCCEEDED(acc->get_accRole(self,&role)) && role.vt==VT_I4 && role.lVal==ROLE_SYSTEM_CHECKBUTTON &&
        SUCCEEDED(acc->get_accState(self,&state)) && state.vt==VT_I4 &&
        bool(state.lVal&STATE_SYSTEM_CHECKED)==on && bool(state.lVal&STATE_SYSTEM_UNAVAILABLE)!=enabled;
    SysFreeString(name);
    VariantClear(&state);
    VariantClear(&role);
    return valid;
}

bool automation(HWND w,bool on,bool enabled) {
    Apartment apt{CoInitializeEx(nullptr,COINIT_MULTITHREADED)};
    ComPtr<IUIAutomation> api;
    ComPtr<IUIAutomationElement> element;
    ComPtr<IUIAutomationTogglePattern> toggle;
    if (FAILED(apt.status) || FAILED(CoCreateInstance(__uuidof(CUIAutomation),nullptr,CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&api))) || FAILED(api->ElementFromHandle(w,&element)) || !element) return false;
    BSTR name{};
    CONTROLTYPEID type{};
    BOOL available{};
    ToggleState value{};
    const bool valid=SUCCEEDED(element->get_CurrentName(&name)) && name && !wcscmp(name,title) &&
        SUCCEEDED(element->get_CurrentControlType(&type)) && type==UIA_CheckBoxControlTypeId &&
        SUCCEEDED(element->get_CurrentIsEnabled(&available)) && bool(available)==enabled &&
        SUCCEEDED(element->GetCurrentPatternAs(UIA_TogglePatternId,IID_PPV_ARGS(&toggle))) && toggle &&
        SUCCEEDED(toggle->get_CurrentToggleState(&value)) && value==(on ? ToggleState_On : ToggleState_Off);
    SysFreeString(name);
    return valid;
}

void dispatch() {
    MSG msg{};
    while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
}

HWND observed{};
unsigned changes{};
void CALLBACK on_state(HWINEVENTHOOK,DWORD,HWND w,LONG object,LONG child,DWORD,DWORD) {
    if (w==observed && object==OBJID_CLIENT && child==CHILDID_SELF) ++changes;
}
bool check_events(HWND w) {
    observed=w;
    changes=0;
    const auto hook=SetWinEventHook(EVENT_OBJECT_STATECHANGE,EVENT_OBJECT_STATECHANGE,nullptr,on_state,
        GetCurrentProcessId(),GetCurrentThreadId(),WINEVENT_OUTOFCONTEXT);
    if (!hook) return false;
    for (int i=0;i<101;++i) ui::set_tool_button_active(w,i%2==0);
    const bool immediate=msaa(w,true,true);
    const auto limit=GetTickCount64()+800;
    do { dispatch(); Sleep(1); } while (!changes && GetTickCount64()<limit);
    ui::set_tool_button_active(w,false);
    ui::set_tool_button_active(w,true);
    dispatch();
    Sleep(20);
    dispatch();
    UnhookWinEvent(hook);
    observed=nullptr;
    std::printf("events %u ",changes);
    return immediate && changes==1;
}

bool verify(HWND w,bool on,bool enabled=true) {
    dispatch();
    if (SendMessageW(w,BM_GETCHECK,0,0)!=(on ? BST_CHECKED : BST_UNCHECKED) ||
        bool(SendMessageW(w,BM_GETSTATE,0,0)&BST_CHECKED)!=on) { puts("button state");return false; }
    if (!msaa(w,on,enabled)) {puts("MSAA");return false;}
    std::atomic<bool> done{};
    bool result=false;
    std::thread client([&] {
        result=automation(w,on,enabled);
        done=true;
    });
    while (!done) {
        dispatch();
        MsgWaitForMultipleObjectsEx(0,nullptr,5,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    client.join();
    if (!result) puts("UI Automation");
    return result;
}
}

int wmain(int argc,wchar_t** argv) {
    if (argc!=2 || wcscmp(argv[1],L"--window")) return 1;
    Apartment apt{CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)};
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES};
    ui::Context core;
    if (FAILED(apt.status) || !InitCommonControlsEx(&common) ||
        !core.update_resources(96,ui::Theme::light)) return 2;
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,180,50,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host) return 3;
    unsigned clicks=0;
    struct Owner { HWND w; ~Owner() { DestroyWindow(w); } } owner{host};
    if (!SetWindowSubclass(host,[](HWND window,UINT msg,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref)->LRESULT {
        if (msg==WM_COMMAND && b && HIWORD(a)==BN_CLICKED)
            ++*reinterpret_cast<unsigned*>(ref);
        return DefSubclassProc(window,msg,a,b);
    },1,reinterpret_cast<DWORD_PTR>(&clicks))) return 11;
    ShowWindow(host,SW_SHOWNOACTIVATE);
    for (auto label:{ui::ToolLabel::toggle,ui::ToolLabel::segment,ui::ToolLabel::navigation}) {
        for (auto style:{BS_PUSHBUTTON,BS_CHECKBOX,BS_AUTOCHECKBOX}) {
            const auto w=CreateWindowW(WC_BUTTONW,title,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,
                0,0,160,36,host,nullptr,GetModuleHandleW(nullptr),nullptr);
            std::printf("label %d style %d ",int(label),style);
            if (!w || !ui::style_tool_button(w,core,ui::ToolIcon::none,label)) return 4;
            if (!verify(w,false)) return 5;
            if (style==BS_PUSHBUTTON && !check_events(w)) return 12;
            ui::set_tool_button_active(w,true);
            if (!verify(w,true)) return 6;
            EnableWindow(w,FALSE);
            if (!verify(w,true,false)) return 7;
            EnableWindow(w,TRUE);
            ui::set_tool_button_active(w,false);
            if (!verify(w,false)) return 8;
            SendMessageW(w,BM_SETCHECK,BST_CHECKED,0);
            if (!verify(w,true)) return 9;
            clicks=0;
            SendMessageW(w,BM_CLICK,0,0);
            if (clicks!=1 || !verify(w,style!=BS_AUTOCHECKBOX)) return 10;
            SetFocus(w);
            SendMessageW(w,WM_KEYDOWN,VK_SPACE,1);
            SendMessageW(w,WM_KEYUP,VK_SPACE,1);
            if (clicks!=2 || !verify(w,true)) return 13;
            SendMessageW(w,WM_KEYDOWN,VK_RETURN,1);
            SendMessageW(w,WM_KEYDOWN,VK_RETURN,1L<<30);
            SendMessageW(w,WM_KEYUP,VK_RETURN,1);
            if (clicks!=3 || !verify(w,style!=BS_AUTOCHECKBOX)) return 14;
            if (style==BS_PUSHBUTTON) {
                if (!ui::style_tool_button(w,core,ui::ToolIcon::folder,ui::ToolLabel::iconOnly) ||
                    (GetWindowLongPtrW(w,GWL_STYLE)&BS_TYPEMASK)!=BS_PUSHBUTTON ||
                    !ui::style_tool_button(w,core,ui::ToolIcon::none,label) || !verify(w,true)) return 15;
            }
            DestroyWindow(w);
            puts("ok");
        }
    }
    return 0;
}
