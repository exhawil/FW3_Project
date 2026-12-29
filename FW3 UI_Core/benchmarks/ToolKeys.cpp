#include "Fw3Tabs.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <oleacc.h>
#include <wrl/client.h>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")

namespace ui = fw3::ui;
using Label = ui::ToolLabel;

static bool accessible(HWND w) {
    Microsoft::WRL::ComPtr<IAccessible> acc;
    if (FAILED(AccessibleObjectFromWindow(w,static_cast<DWORD>(OBJID_CLIENT),
        IID_IAccessible,reinterpret_cast<void**>(acc.GetAddressOf())))) return false;
    VARIANT self{},state{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{};
    const bool foreground=GetForegroundWindow()==GetParent(w);
    const bool ok=SUCCEEDED(acc->get_accName(self,&name)) && name && !wcscmp(name,L"저장") &&
        SUCCEEDED(acc->get_accState(self,&state)) && state.vt==VT_I4 &&
        (state.lVal&STATE_SYSTEM_FOCUSABLE) && GetFocus()==w &&
        (!foreground || GetForegroundWindow()!=GetParent(w) || (state.lVal&STATE_SYSTEM_FOCUSED));
    std::printf("state=%lx native_focus=%d foreground=%d ",state.lVal,GetFocus()==w,GetForegroundWindow()==GetParent(w));
    SysFreeString(name);
    VariantClear(&state);
    return ok;
}

static bool test(const ui::Context& core) {
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,540,260,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner() { DestroyWindow(w); } } owner{host};
    unsigned clicks=0;
    if (!SetWindowSubclass(host,[](HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref)->LRESULT {
        if (m==WM_COMMAND && b && HIWORD(a)==BN_CLICKED) ++*reinterpret_cast<unsigned*>(ref);
        return DefSubclassProc(w,m,a,b);
    },1,reinterpret_cast<DWORD_PTR>(&clicks))) return false;
    auto button=[&](int x,int y,Label label,bool field=false,DWORD kind=BS_PUSHBUTTON) {
        const auto w=CreateWindowW(WC_BUTTONW,L"저장",WS_CHILD|WS_VISIBLE|WS_TABSTOP|kind,
            x,y,70,30,host,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!w || !ui::style_tool_button(w,core,ui::ToolIcon::save,label,field)) return HWND{};
        return w;
    };
    const auto left=button(0,0,Label::iconOnly);
    const auto right=button(320,0,Label::menu);
    const auto below=button(80,40,Label::iconOnly);
    const auto middle=button(240,0,Label::iconOnly,true);
    const auto disabled=button(80,0,Label::iconOnly);
    const auto hidden=button(160,0,Label::toggle);
    const auto upper=button(0,100,Label::navigation);
    const auto lower=button(0,170,Label::navigation);
    const auto radio=button(0,210,Label::segment,false,BS_AUTORADIOBUTTON);
    if (!left||!right||!below||!middle||!disabled||!hidden||!upper||!lower||!radio) return false;
    EnableWindow(disabled,FALSE);
    ShowWindow(hidden,SW_HIDE);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(left);
    if (GetFocus()!=left) return false;
    auto key=[&](HWND from,UINT vk,HWND expected) {
        SetFocus(from);
        MSG msg{from,WM_KEYDOWN,vk,1};
        const LRESULT code=SendMessageW(from,WM_GETDLGCODE,vk,reinterpret_cast<LPARAM>(&msg));
        if (!expected) return !(code&DLGC_WANTMESSAGE);
        if (!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
        return (code&DLGC_WANTMESSAGE) && GetFocus()==expected && !clicks;
    };
    bool horizontal=key(left,VK_RIGHT,middle);
    const bool acc=accessible(middle);
    const auto dc=GetDC(middle);
    SendMessageW(middle,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
    const bool outline=GetPixel(dc,core.px(2),15)==core.colors().focus;
    ReleaseDC(middle,dc);
    horizontal &= key(middle,VK_RIGHT,right) && key(right,VK_LEFT,middle);
    horizontal &= key(left,VK_END,right) && key(right,VK_HOME,left);
    horizontal &= key(left,VK_LEFT,right) && key(right,VK_RIGHT,left);
    horizontal &= key(left,VK_HOME,left) && key(right,VK_END,right);
    const bool vertical=key(upper,VK_DOWN,lower) && key(lower,VK_UP,upper);
    const bool pass=key(left,VK_TAB,nullptr) && key(left,VK_DOWN,nullptr);
    SetWindowPos(right,nullptr,75,0,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    const bool reordered=key(left,VK_RIGHT,right);
    const auto resize=[&](int width,int height) {
        SetWindowPos(host,nullptr,0,0,width,height,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    };
    resize(158,160);
    SetFocus(middle);
    SendMessageW(middle,WM_KEYDOWN,VK_RETURN,1);
    const bool outside=clicks==0;
    clicks=0;
    const bool narrow=key(right,VK_RIGHT,left) && key(left,VK_END,right) &&
                      key(upper,VK_DOWN,nullptr);
    resize(540,260);
    const bool restored=key(right,VK_RIGHT,middle);
    SetFocus(right);
    EnableWindow(right,FALSE);
    const bool disabledFocus=GetFocus()==middle;
    EnableWindow(right,TRUE);
    SetFocus(right);
    SendMessageW(right,WM_CANCELMODE,0,0);
    const bool cancel=GetFocus()==right;
    SetFocus(left);
    EnableWindow(right,FALSE);
    const bool retained=GetFocus()==left;
    EnableWindow(right,TRUE);
    SetFocus(right);
    const UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOMOVE|SWP_NOSIZE;
    SetWindowPos(right,nullptr,0,0,0,0,flags|SWP_HIDEWINDOW);
    const bool concealed=GetFocus()==middle;
    SetWindowPos(right,nullptr,0,0,0,0,flags|SWP_SHOWWINDOW);
    SetFocus(right);
    ShowWindow(right,SW_HIDE);
    const bool hiddenFocus=GetFocus()==middle;
    SendMessageW(right,WM_KEYDOWN,VK_RETURN,1);
    ShowWindow(right,SW_SHOWNOACTIVATE);
    SetFocus(left);
    SendMessageW(right,WM_KEYDOWN,VK_RETURN,1);
    const bool stale=clicks==0;
    clicks=0;
    SendMessageW(right,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));
    SendMessageW(right,WM_KEYUP,VK_SPACE,1);
    const bool mouse=GetCapture()==right && (SendMessageW(right,BM_GETSTATE,0,0)&BST_PUSHED);
    SendMessageW(right,WM_LBUTTONUP,0,MAKELPARAM(10,10));
    const bool clicked=clicks==1 && GetCapture()!=right;
    clicks=0;
    SetFocus(left);
    SendMessageW(right,WM_KEYDOWN,VK_SPACE,1);
    SendMessageW(right,WM_KEYUP,VK_SPACE,1);
    const bool space=clicks==0;
    SetFocus(middle);
    SendMessageW(middle,WM_KEYDOWN,VK_SPACE,1);
    resize(158,160);
    SendMessageW(middle,WM_KEYUP,VK_SPACE,1);
    const bool released=clicks==0 && !(SendMessageW(middle,BM_GETSTATE,0,0)&BST_PUSHED);
    resize(540,260);
    SendMessageW(middle,WM_KEYDOWN,VK_SPACE,1);
    SendMessageW(middle,WM_KEYUP,VK_SPACE,1);
    const bool resumed=clicks==1 && !(SendMessageW(middle,BM_GETSTATE,0,0)&BST_PUSHED);
    std::printf("mouse=%d released=%d resumed=%d ",mouse,released,resumed);
    std::printf("cancel=%d retained=%d concealed=%d space=%d outside=%d ",cancel,retained,concealed,space,outside);
    std::printf("narrow=%d restored=%d disabled=%d hidden=%d staleIgnored=%d clicks=%u\n",
                narrow,restored,disabledFocus,hiddenFocus,stale,clicks);
    clicks=0;
    BYTE saved[256]{},state[256]{};
    if (!GetKeyboardState(saved)) return false;
    bool modifiers=true;
    for (const auto vk:{VK_CONTROL,VK_MENU,VK_SHIFT}) {
        state[vk]=0x80;
        modifiers &= SetKeyboardState(state) && key(left,VK_RIGHT,nullptr);
        state[vk]=0;
    }
    if (!SetKeyboardState(saved) || !modifiers) return false;
    using Clock=std::chrono::steady_clock;
    std::array<double,600> samples{};
    SetFocus(left);
    bool sequence=true;
    for (size_t i=0;i<samples.size();++i) {
        const auto start=Clock::now();
        MSG msg{GetFocus(),WM_KEYDOWN,VK_RIGHT,1};
        if (!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
        const auto finish=Clock::now();
        sequence &= GetFocus()==(i%3==0 ? right : i%3==1 ? middle : left);
        samples[i]=std::chrono::duration<double,std::micro>(finish-start).count();
    }
    std::sort(samples.begin(),samples.end());
    std::printf("keys=600 p50=%.1f p95=%.1f p99=%.1f sequence=%d clicks=%u\n",
        samples[299],samples[569],samples[593],sequence,clicks);
    if (!sequence || clicks) return false;
    SetFocus(right);
    SendMessageW(right,WM_KEYDOWN,VK_RETURN,1);
    std::printf("horizontal=%d vertical=%d reordered=%d pass=%d msaa=%d outline=%d clicks=%u\n",
        horizontal,vertical,reordered,pass,acc,outline,clicks);
    const bool activated=clicks==1;
    // A native auto-radio can activate when focused. Check it separately.
    return clicked && mouse && resumed && released && cancel && retained && concealed && space && outside && narrow && restored && disabledFocus && hiddenFocus && stale &&
           horizontal && vertical && pass && reordered && acc && outline && activated &&
           key(radio,VK_RIGHT,nullptr);
}

static bool wrapped(const ui::Context& core,bool nested=false) {
    ui::ToolbarLayout toolbar;
    const auto module=GetModuleHandleW(nullptr);
    const auto root=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,640,340,nullptr,nullptr,module,nullptr);
    if (!root) return false;
    struct Owner { HWND w; ~Owner(){DestroyWindow(w);} } owner{root};
    const auto host=nested ? CreateWindowW(WC_STATICW,L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,
        0,0,640,340,root,nullptr,module,nullptr) : root;
    if (!host) return false;
    if (nested) ShowWindow(root,SW_SHOWNOACTIVATE);
    unsigned clicks=0;
    if (!SetWindowSubclass(host,[](HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data)->LRESULT {
        if (m==WM_COMMAND && b && HIWORD(a)==BN_CLICKED) ++*reinterpret_cast<unsigned*>(data);
        return DefSubclassProc(w,m,a,b);
    },1,reinterpret_cast<DWORD_PTR>(&clicks))) return false;
    toolbar.attach(host,core,nullptr);
    ui::ToolbarLayout::Button items[8][8]{};
    std::span<const ui::ToolbarLayout::Button> groups[8]{};
    for (int i=7;i>=0;--i) {
        groups[i]=items[i];
        for (auto& item:items[i]) {
            item.width=26;
            item.window=CreateWindowW(WC_BUTTONW,L"Tool",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,
                                      host,nullptr,module,nullptr);
            if (!item.window || !ui::style_tool_button(item.window,core,ui::ToolIcon::save,Label::iconOnly)) return false;
        }
    }
    const auto button=[&](int group,int index){return items[group][index].window;};
    toolbar.place_dynamic({0,0,540,32},groups,0,540);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    if (toolbar.rows()!=4) return false;
    const auto source=button(0,3);
    SetFocus(source);
    MSG right{source,WM_KEYDOWN,VK_RIGHT,1};
    using Clock=std::chrono::steady_clock;
    std::array<double,501> samples{};
    for (auto& elapsed:samples) {
        const auto start=Clock::now();
        const auto result=SendMessageW(source,WM_GETDLGCODE,VK_RIGHT,reinterpret_cast<LPARAM>(&right));
        elapsed=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        if (!(result&DLGC_WANTMESSAGE)) return false;
    }
    std::sort(samples.begin(),samples.end());
    const auto key=[&](HWND from,UINT vk,HWND expected) {
        SetFocus(from);
        MSG msg{from,WM_KEYDOWN,vk,1};
        const auto result=SendMessageW(from,WM_GETDLGCODE,vk,reinterpret_cast<LPARAM>(&msg));
        if (!expected) return !(result&DLGC_WANTMESSAGE);
        if (!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
        return (result&DLGC_WANTMESSAGE) && GetFocus()==expected;
    };
    if (nested) {
        auto resize=[&](int width,int height) {
            SetWindowPos(root,nullptr,0,0,width,height,SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
        };
        RECT bounds{};
        GetWindowRect(source,&bounds);
        MapWindowPoints(nullptr,root,reinterpret_cast<POINT*>(&bounds),2);
        resize(bounds.right,32);
        const bool end=key(button(0,0),VK_END,source);
        const bool row=key(source,VK_DOWN,nullptr);
        auto offscreen=button(1,7);
        const bool recover=key(offscreen,VK_END,source);
        SetFocus(offscreen);
        SendMessageW(offscreen,WM_KEYDOWN,VK_RETURN,1);
        const bool enter=!clicks;
        clicks=0;
        resize(640,340);
        SetFocus(offscreen);
        SendMessageW(offscreen,WM_KEYDOWN,VK_SPACE,1);
        resize(bounds.right,32);
        SendMessageW(offscreen,WM_KEYUP,VK_SPACE,1);
        const bool space=!clicks && !(SendMessageW(offscreen,BM_GETSTATE,0,0)&BST_PUSHED);
        clicks=0;
        resize(640,340);
        const bool restored=key(source,VK_DOWN,button(2,3)) && key(source,VK_END,offscreen);
        std::printf("nested recover=%d end=%d row=%d enter=%d space=%d restored=%d\n",recover,end,row,enter,space,restored);
        return recover && end && row && enter && space && restored;
    }
    std::array<double,320> moves{};
    SetFocus(button(0,0));
    for (size_t i=0;i<moves.size();++i) {
        const auto start=Clock::now();
        MSG msg{GetFocus(),WM_KEYDOWN,VK_RIGHT,1};
        if (!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
        moves[i]=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        const auto index=(i+1)%16;
        if (GetFocus()!=button(static_cast<int>(index/8),static_cast<int>(index%8))) return false;
    }
    std::sort(moves.begin(),moves.end());
    std::printf("move64_us p50=%.2f p95=%.2f ",moves[159],moves[303]);
    bool ok=key(source,VK_DOWN,button(2,3)) && key(button(2,3),VK_UP,source);
    ok &= key(button(0,7),VK_RIGHT,button(1,0)) && key(button(7,7),VK_RIGHT,button(6,0));
    ok &= key(button(0,0),VK_LEFT,button(1,7)) && key(button(7,0),VK_HOME,button(6,0));
    EnableWindow(button(2,3),FALSE);
    ShowWindow(button(2,4),SW_HIDE);
    ok &= key(source,VK_DOWN,button(2,2));
    ok &= key(source,VK_UP,nullptr) && key(button(6,3),VK_DOWN,nullptr);
    SetWindowPos(host,nullptr,0,0,640,36,SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
    const bool clipped=key(source,VK_DOWN,nullptr);
    SetWindowPos(host,nullptr,0,0,640,340,SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOZORDER);
    std::printf("clippedRow=%d ",clipped);
    ok &= clipped;
    std::swap(groups[0],groups[7]);
    toolbar.place_dynamic({0,272,540,304},groups,0,540,true,2);
    ok &= key(source,VK_UP,button(5,3)) && key(button(7,1),VK_DOWN,button(2,1));
    toolbar.place_dynamic({0,0,540,32},groups,0,540,false,8);
    ok &= toolbar.rows()==1 && key(source,VK_DOWN,nullptr);
    std::printf("wrapped=%d clicks=%u query64_us p50=%.2f p95=%.2f\n",ok,clicks,samples[250],samples[475]);
    return ok && !clicks;
}

static bool tab_keys(const ui::Context& core,ui::TabKind kind) {
    ui::Tabs tabs;
    auto module=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,540,90,nullptr,nullptr,module,nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner() { DestroyWindow(w); } } owner{host};
    if (!tabs.create(host,module,111,core,kind) || !tabs.insert(0,L"처음") ||
        !tabs.insert(1,L"두 번째") || !tabs.insert(2,L"마지막")) return false;
    HWND w=tabs.window();
    ui::place(w,{0,0,540,70});
    tabs.select(0);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(w);
    SendMessageW(w,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
    auto key=[&](WPARAM vk) {
        MSG msg{w,WM_KEYDOWN,vk,1};
        if (!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
        SendMessageW(w,WM_KEYUP,vk,1);
    };
    key(VK_RIGHT);
    const int focus=TabCtrl_GetCurFocus(w);
    Microsoft::WRL::ComPtr<IAccessible> acc;
    if (FAILED(AccessibleObjectFromWindow(w,static_cast<DWORD>(OBJID_CLIENT),
        IID_IAccessible,reinterpret_cast<void**>(acc.GetAddressOf())))) return false;
    VARIANT child{},state{};
    child.vt=VT_I4;
    child.lVal=2;
    BSTR name{};
    const bool named=SUCCEEDED(acc->get_accName(child,&name)) && name && !wcscmp(name,L"두 번째");
    const auto isSelected=[&](LONG index,bool expected) {
        child.lVal=index+1;
        const auto ok=SUCCEEDED(acc->get_accState(child,&state)) && state.vt==VT_I4 &&
                      bool(state.lVal&STATE_SYSTEM_SELECTED)==expected;
        VariantClear(&state);
        return ok;
    };
    const bool pending=tabs.selected()==0 && isSelected(0,true) && isSelected(1,false);
    key(VK_SPACE);
    const bool selected=isSelected(0,false) && isSelected(1,true);
    std::printf("tabs=%d focus=%d selected=%d msaa_name=%d msaa_pending=%d msaa_selected=%d\n",
        int(kind),focus,tabs.selected(),named,pending,selected);
    SysFreeString(name);
    return focus==1 && tabs.selected()==1 && named && pending && selected;
}

int wmain(int argc,wchar_t** argv) {
    if (argc!=2 || wcscmp(argv[1],L"--window")) return 1;
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES|ICC_TAB_CLASSES};
    if (!InitCommonControlsEx(&common) || FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 2;
    bool ok=true;
    for (auto theme:{ui::Theme::light,ui::Theme::dark}) {
        ui::Context core;
        if (!core.update_resources(96,theme)) return 2;
        ok &= wrapped(core);
        ok &= wrapped(core,true);
        ok &= test(core);
        ok &= tab_keys(core,ui::TabKind::documents);
        ok &= tab_keys(core,ui::TabKind::sections);
    }
    CoUninitialize();
    return ok ? 0 : 3;
}
