#include "Fw3Ui.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <oleacc.h>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")

namespace ui=fw3::ui;
static unsigned changes{};
static bool destroyOnChange{};
static LRESULT CALLBACK observe(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_COMMAND && HIWORD(wp)==EN_CHANGE) {
        ++changes;
        if(destroyOnChange) DestroyWindow(reinterpret_cast<HWND>(lp));
    }
    return DefSubclassProc(w,msg,wp,lp);
}

static bool accessible(HWND w,const wchar_t* label,const wchar_t* value) {
    IAccessible* acc{};
    if(FAILED(AccessibleObjectFromWindow(w,static_cast<DWORD>(OBJID_CLIENT),
        IID_IAccessible,reinterpret_cast<void**>(&acc)))) return false;
    VARIANT self{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{},text{};
    const bool ok=SUCCEEDED(acc->get_accName(self,&name)) && name && !std::wcscmp(name,label) &&
        SUCCEEDED(acc->get_accValue(self,&text)) && text && !std::wcscmp(text,value);
    SysFreeString(name);
    SysFreeString(text);
    acc->Release();
    return ok;
}

static bool matches(HWND w,const wchar_t* expected) {
    wchar_t text[64]{};
    GetWindowTextW(w,text,64);
    return !std::wcscmp(text,expected);
}

static bool restyle(UINT dpi) {
    ui::Context core;
    if (!core.update_resources(dpi,ui::Theme::light)) return false;
    auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,600,120,nullptr,nullptr,nullptr,nullptr);
    if (!host) return false;
    struct Cleanup {HWND w; ~Cleanup(){DestroyWindow(w);}} cleanup{host};
    auto edit=CreateWindowW(WC_EDITW,L"25",WS_TABSTOP|WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
        10,10,500,60,host,nullptr,nullptr,nullptr);
    unsigned frames=0;
    if (!edit || !SetWindowSubclass(edit,[](HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref)->LRESULT{
        if (m==WM_WINDOWPOSCHANGING && (reinterpret_cast<const WINDOWPOS*>(b)->flags&SWP_FRAMECHANGED))
            ++*reinterpret_cast<unsigned*>(ref);
        return DefSubclassProc(w,m,a,b);
    },2,reinterpret_cast<DWORD_PTR>(&frames))) return false;
    wchar_t label[40]=L"높이",unit[8]=L"px";
    const auto style=[&]{ ui::style_toolbar_number(edit,core,label,unit,0,100); };
    style();
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(edit);
    SendMessageW(edit,EM_SETSEL,0,-1);
    SendMessageW(edit,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"36"));
    SendMessageW(edit,EM_SETSEL,1,2);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN);
    frames=0;
    std::array<double,81> times{};
    for (auto& t:times) {
        const auto start=std::chrono::steady_clock::now();
        style();
        UpdateWindow(edit);
        t=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
    }
    std::sort(times.begin(),times.end());
    const auto redundant=frames;
    auto selection=[&]{return static_cast<unsigned>(SendMessageW(edit,EM_GETSEL,0,0));};
    const auto prior=selection();
    SendMessageW(edit,WM_IME_STARTCOMPOSITION,0,0);
    const auto ime=selection();
    const auto nextDpi=dpi==96?144u:96u;
    if (!core.update_resources(nextDpi,ui::Theme::dark)) return false;
    style();
    const auto styled=selection();
    SendMessageW(edit,WM_KEYDOWN,VK_UP,1);
    const auto arrow=selection();
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,120),0);
    SendMessageW(edit,WM_IME_ENDCOMPOSITION,0,0);
    std::printf("selection before=%x start=%x styled=%x arrow=%x end=%x value=%d focus=%d\n",
        prior,ime,styled,arrow,selection(),matches(edit,L"36"),GetFocus()==edit);
    const bool composed=matches(edit,L"36") && GetFocus()==edit &&
        styled==ime && prior==MAKELONG(1,2) && SendMessageW(edit,EM_CANUNDO,0,0);
    const bool undo=SendMessageW(edit,EM_UNDO,0,0) && matches(edit,L"25");
    SetWindowTextW(edit,L"25");
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,60),0);
    style();
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,60),0);
    const bool wheel=matches(edit,L"26");
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,60),0);
    SendMessageW(edit,EM_SETREADONLY,TRUE,0);
    SendMessageW(edit,EM_SETREADONLY,FALSE,0);
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,60),0);
    const bool reset=matches(edit,L"26");
    SendMessageW(edit,WM_CANCELMODE,0,0);
    SendMessageW(edit,WM_MOUSEWHEEL,MAKEWPARAM(0,60),0);
    const bool cancel=matches(edit,L"26");
    SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELONG(7,9));
    style();
    const bool margins=!SendMessageW(edit,EM_GETMARGINS,0,0);
    SetWindowTextW(edit,L"25");
    SendMessageW(edit,WM_KEYDOWN,VK_UP,0x40000004);
    const bool repeats=matches(edit,L"29");
    SetWindowTextW(edit,L"29");
    wcscpy_s(label,L"너비와 높이");
    wcscpy_s(unit,L"mm");
    const bool stable=accessible(edit,L"높이",L"29");
    style();
    const bool renamed=accessible(edit,L"너비와 높이",L"29");
    std::printf("restyle dpi=%u frames=%u median=%.2f ime=%d undo=%d wheel=%d repeats=%d stable=%d renamed=%d\n",
        dpi,redundant,times[40],composed,undo,wheel,repeats,stable,renamed);
    std::printf("reset=%d cancel=%d margins=%d\n",reset,cancel,margins);
    return reset && cancel && margins && !redundant && composed && undo && wheel && repeats && stable && renamed;
}

static int run(UINT dpi) {
    ui::Context core;
    if(!core.update_resources(dpi,dpi==96?ui::Theme::light:ui::Theme::dark)) return 1;
    const auto instance=GetModuleHandleW(nullptr);
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,core.px(400),core.px(160),nullptr,nullptr,instance,nullptr);
    if(!host || !SetWindowSubclass(host,observe,1,0)) return 2;
    struct Cleanup {HWND w; ~Cleanup(){DestroyWindow(w);}} cleanup{host};
    const auto make=[&](int y) {
        return CreateWindowExW(0,WC_EDITW,L"25",WS_TABSTOP|WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
            core.px(10),core.px(y),core.px(300),core.px(30),host,nullptr,instance,nullptr);
    };
    HWND a=make(8),b=make(50),c=make(92);
    if(!a || !b || !c) return 3;
    ui::style_toolbar_number(a,core,L"글자 크기",L"px",1,100);
    ui::style_dialog_number(b,core,L"%",-100,100,L"비율");
    ui::style_toolbar_number(c,core,L"각도",L"°",-100,100,true);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    for(HWND edit:{a,b}) {
        ULONG64 start{},end{};
        QueryThreadCycleTime(GetCurrentThread(),&start);
        RECT area{};
        for(int i=0;i<1000;++i) {
            area={0,0,core.px(300+i%40),core.px(30)};
            SendMessageW(edit,WM_NCCALCSIZE,FALSE,reinterpret_cast<LPARAM>(&area));
        }
        QueryThreadCycleTime(GetCurrentThread(),&end);
        const auto measure=(end-start)/1000;
        QueryThreadCycleTime(GetCurrentThread(),&start);
        for(int i=0;i<500;++i)
            SetWindowPos(edit,nullptr,0,0,core.px(300+i%40),core.px(30),SWP_NOZORDER|SWP_NOMOVE|SWP_NOACTIVATE);
        UpdateWindow(edit);
        GdiFlush();
        QueryThreadCycleTime(GetCurrentThread(),&end);
        RECT r{};
        GetClientRect(edit,&r);
        POINT origin{};
        ClientToScreen(edit,&origin);
        ScreenToClient(host,&origin);
        std::printf("dpi=%u toolbar=%d x=%ld width=%ld height=%ld measure=%llu cycles=%llu\n",
            dpi,edit==a,origin.x,r.right,r.bottom,measure,(end-start)/500);
    }
    for(UINT scale:{192u,120u,dpi}) {
        if(!core.update_resources(scale,ui::Theme::light,scale==120?16:13)) return 16;
        core.set_font(a);
        const auto check=[&](const wchar_t* label,const wchar_t* unit) {
            RECT r{0,0,600,90};
            SendMessageW(a,WM_NCCALCSIZE,FALSE,reinterpret_cast<LPARAM>(&r));
            HDC dc=GetDC(a);
            const auto previous=SelectObject(dc,core.font());
            SIZE before{},after{};
            TEXTMETRICW tm{};
            GetTextMetricsW(dc,&tm);
            GetTextExtentPoint32W(dc,label,lstrlenW(label),&before);
            GetTextExtentPoint32W(dc,unit,lstrlenW(unit),&after);
            SelectObject(dc,previous);
            ReleaseDC(a,dc);
            const int pad=core.px(6)+core.px(ui::space::xs);
            return r.left==pad+before.cx && r.right==600-pad-after.cx && r.bottom-r.top==tm.tmHeight;
        };
        if(!check(L"글자 크기",L"px")) return 17;
        ui::style_toolbar_number(a,core,L"너비",L"mm",1,100);
        if(!check(L"너비",L"mm")) return 18;
        ui::style_toolbar_number(a,core,L"글자 크기",L"px",1,100);
    }
    core.set_font(b);
    core.set_font(c);
    const auto key=[&](HWND w,UINT code) {
        MSG msg{w,WM_KEYDOWN,code,1};
        if(!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
        SendMessageW(w,WM_KEYUP,code,1);
    };
    const auto wheel=[](HWND w,int delta,UINT flags=0) {
        SendMessageW(w,WM_MOUSEWHEEL,MAKEWPARAM(flags,delta),0);
    };
    SetFocus(b);
    changes=0;
    wheel(b,60);
    if(changes) return 4;
    wheel(b,60);
    std::printf("wheel firstChanged=%d secondChanged=%d changes=%u\n",!matches(a,L"25"),!matches(b,L"25"),changes);
    const bool targeted=matches(b,L"26") && matches(a,L"25") && changes==1;
    SetFocus(a);
    SetWindowTextW(a,L"25");
    changes=0;
    key(a,VK_UP);
    const bool arrow=matches(a,L"26") && changes==1 && GetFocus()==a;
    std::printf("targeted=%d arrow=%d changes=%u\n",targeted,arrow,changes);
    if(!targeted || !arrow) return 5;
    if(!accessible(a,L"글자 크기",L"26")) return 6;
    if(!SendMessageW(a,EM_UNDO,0,0) || !matches(a,L"25")) return 7;
    SendMessageW(a,EM_SETLIMITTEXT,3,0);
    SetWindowLongPtrW(a,GWL_STYLE,GetWindowLongPtrW(a,GWL_STYLE)|ES_NUMBER);
    SetWindowTextW(a,L"99");
    key(a,VK_UP);
    if(!matches(a,L"100")) return 22;
    SetWindowTextW(a,L"100");
    changes=0;
    key(a,VK_UP);
    wheel(a,120);
    if(changes || !matches(a,L"100")) return 8;
    SendMessageW(a,EM_SETREADONLY,TRUE,0);
    key(a,VK_DOWN);
    wheel(a,-120);
    if(changes || !matches(a,L"100")) return 9;
    SendMessageW(a,EM_SETREADONLY,FALSE,0);
    EnableWindow(a,FALSE);
    wheel(a,-120);
    if(changes || !matches(a,L"100")) return 23;
    SetFocus(c);
    SetWindowTextW(c,L"-0,1");
    key(c,VK_UP);
    if(!matches(c,L"0.0")) return 10;
    wheel(c,-120,MK_SHIFT);
    if(!matches(c,L"-1.0")) return 11;
    SetWindowTextW(c,L"-10.0");
    key(c,VK_DOWN);
    if(!matches(c,L"-10.0")) return 12;
    SetFocus(b);
    SetWindowTextW(b,L"0");
    key(b,VK_DOWN);
    if(!accessible(b,L"비율",L"-1")) return 13;
    for(const auto invalid:{L"-",L"8x",L"9999999999999999999999999999999999999"}) {
        SetWindowTextW(b,invalid);
        key(b,VK_UP);
        if(!matches(b,invalid)) return 19;
    }
    SetWindowTextW(b,L"99");
    SendMessageW(b,EM_SETLIMITTEXT,2,0);
    key(b,VK_UP);
    if(!matches(b,L"99")) return 20;
    SendMessageW(b,EM_SETLIMITTEXT,32,0);
    SendMessageW(b,WM_IME_STARTCOMPOSITION,0,0);
    key(b,VK_DOWN);
    SendMessageW(b,WM_IME_ENDCOMPOSITION,0,0);
    if(!matches(b,L"99")) return 21;
    ui::style_dialog_number(b,core,nullptr,INT_MIN,INT_MAX,L"범위");
    SetWindowTextW(b,L"-2147483648");
    wheel(b,-240);
    if(!matches(b,L"-2147483648")) return 24;
    SetWindowTextW(b,L"2147483647");
    wheel(b,240);
    if(!matches(b,L"2147483647")) return 25;
    key(b,VK_DOWN);
    if(!matches(b,L"2147483646")) return 26;
    destroyOnChange=true;
    key(b,VK_UP);
    destroyOnChange=false;
    if(IsWindow(b)) return 14;
    return 0;
}

int wmain() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES};
    if(!InitCommonControlsEx(&controls) || FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 15;
    const bool light=restyle(96),dark=restyle(144);
    const int a=run(96),b=run(144);
    CoUninitialize();
    return a?a:b?b:light && dark ? 0 : 27;
}
