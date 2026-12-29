#include "Fw3Ui.hpp"
#include <cstdio>
#include <uxtheme.h>
#include <cwchar>
#include <cstdint>
#include <array>
#include <chrono>
#include <algorithm>

namespace ui=fw3::ui;
struct Stats {
    unsigned off{},on{},hidden{},paint{},erase{};
    static LRESULT CALLBACK observe(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref) {
        auto& s=*reinterpret_cast<Stats*>(ref);
        if (m==WM_SETREDRAW) ++(a?s.on:s.off);
        if ((m==WM_SETFOCUS || m==WM_KILLFOCUS || m==BM_SETSTATE || m==BM_SETCHECK) &&
            !IsWindowVisible(w)) ++s.hidden;
        if (m==WM_PAINT) ++s.paint;
        if (m==WM_ERASEBKGND) ++s.erase;
        return DefSubclassProc(w,m,a,b);
    }
};

static std::uint64_t pixels(HWND w) {
    auto dc=GetDC(w);
    if (!dc) return 0;
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=110;
    info.bmiHeader.biHeight=-36;
    info.bmiHeader.biBitCount=32;
    info.bmiHeader.biPlanes=1;
    void* bits{};
    const auto copy=CreateCompatibleDC(dc);
    const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    std::uint64_t hash=0;
    if (bitmap && copy && SelectObject(copy,bitmap) && BitBlt(copy,0,0,110,36,dc,0,0,SRCCOPY)) {
        GdiFlush();
        hash=1;
        for (int i=0;i<110*36;++i)
            hash=hash*1099511628211ull+(static_cast<const DWORD*>(bits)[i]&0xffffff);
    }
    if (copy) DeleteDC(copy);
    if (bitmap) DeleteObject(bitmap);
    ReleaseDC(w,dc);
    return hash;
}

static bool check(const ui::Context& ui,ui::ToolLabel label,DWORD style,bool classic=false) {
    Stats native{},other{};
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,370,70,nullptr,nullptr,nullptr,nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner(){ DestroyWindow(w); } } owner{host};
    auto button=[&](int x) {
        return CreateWindowW(WC_BUTTONW,L"동작",WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,x,0,110,36,
                             host,nullptr,nullptr,nullptr);
    };
    const auto a=button(0), b=button(120), c=button(240);
    if (!a || !b || !c || !SetWindowSubclass(a,Stats::observe,1,reinterpret_cast<DWORD_PTR>(&native))) return false;
    for (auto w:{a,b,c}) if (!ui::style_tool_button(w,ui,ui::ToolIcon::save,label)) return false;
    if (!SetWindowSubclass(c,Stats::observe,1,reinterpret_cast<DWORD_PTR>(&other))) return false;
    if (classic) SetWindowTheme(a,L"",L"");
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(b);
    SendMessageW(host,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    std::printf("theme=%d classic=%d ",GetWindowTheme(a)!=nullptr,classic);
    native={}; other={};
    unsigned early=0;
    bool updated=true;
    const auto change=[&](unsigned bit,auto action) {
        const auto before=pixels(a);
        action();
        const auto now=pixels(a);
        UpdateWindow(a);
        if (!before || now!=before) early|=bit;
        if (bit==1 || bit==2 || bit==4 || bit==8) updated &= pixels(a)!=before;
    };
    change(1,[&]{SetFocus(a);});
    change(2,[&]{SetFocus(b);});
    change(4,[&]{SendMessageW(a,BM_SETSTATE,TRUE,0);});
    change(8,[&]{SendMessageW(a,BM_SETSTATE,FALSE,0);});
    change(16,[&]{SendMessageW(a,BM_SETCHECK,BST_CHECKED,0);});
    change(32,[&]{SendMessageW(a,BM_SETCHECK,BST_UNCHECKED,0);});
    change(64,[&]{SendMessageW(a,BM_CLICK,0,0);});
    change(128,[&]{SetWindowTextW(a,L"저장");});
    change(256,[&]{EnableWindow(a,FALSE);});
    change(512,[&]{EnableWindow(a,TRUE);});
    const auto hidden=native.hidden;
    const auto redraw=native.off;
    using Clock=std::chrono::steady_clock;
    auto time=[&](auto action) {
        std::array<double,60> times{};
        for (auto& sample:times) {
            auto start=Clock::now();
            action();
            UpdateWindow(a);
            UpdateWindow(b);
            sample=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        }
        std::sort(times.begin(),times.end());
        return times[29];
    };
    const auto focus=time([&]{SetFocus(a);SetFocus(b);});
    const auto click=time([&]{SendMessageW(a,BM_CLICK,0,0);});
    UpdateWindow(c);
    std::printf("label=%u early=%u hidden=%u redraw=%u sibling=%u focus=%.1f click=%.1f\n",
        unsigned(label),early,hidden,redraw,other.paint,focus,click);
    const bool visible=ui.high_contrast() || (!hidden && !native.hidden);
    if (!updated || !visible) std::printf("updated=%d visible=%d\n",updated,visible);
    return visible && updated && !early && !other.paint && !other.erase && native.off==native.on;
}

static bool dialog_buttons(ui::Theme theme,bool classic,bool nested) {
    ui::DialogAppearance appearance(theme);
    Stats observed{};
    auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
                              40,40,390,70,nullptr,nullptr,nullptr,nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner(){ DestroyWindow(w); } } owner{host};
    auto parent=nested ? CreateWindowW(WC_STATICW,L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,
                                        0,0,390,70,host,nullptr,nullptr,nullptr) : host;
    if (!parent) return false;
    auto create=[&](DWORD type,int x) {
        return CreateWindowW(WC_BUTTONW,L"&Option",WS_CHILD|WS_VISIBLE|WS_TABSTOP|type,x,0,110,36,
                             parent,nullptr,nullptr,nullptr);
    };
    const auto check=create(BS_AUTO3STATE,0),push=create(BS_DEFPUSHBUTTON,120),peer=create(BS_AUTOCHECKBOX,240);
    if (!check || !push || !peer) return false;
    for (auto w:{check,push,peer})
        if (!SetWindowSubclass(w,Stats::observe,1,reinterpret_cast<DWORD_PTR>(&observed))) return false;
    appearance.apply(host,96);
    if (classic) for (auto w:{check,push,peer}) SetWindowTheme(w,L"",L"");
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(push);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    observed={};
    unsigned early=0;
    bool valid=true;
    auto change=[&](HWND w,UINT message,WPARAM value) {
        const auto before=pixels(w);
        SendMessageW(w,message,value,0);
        early+=pixels(w)!=before;
        UpdateWindow(w);
        const auto after=pixels(w);
        valid &= before && after && before!=after;
        RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
        valid &= after==pixels(w);
    };
    change(check,BM_SETCHECK,BST_CHECKED);
    change(check,BM_SETCHECK,BST_INDETERMINATE);
    valid &= SendMessageW(check,BM_GETCHECK,0,0)==BST_INDETERMINATE;
    change(check,BM_SETCHECK,BST_UNCHECKED);
    change(push,BM_SETSTATE,TRUE);
    change(push,BM_SETSTATE,FALSE);
    change(peer,BM_SETCHECK,BST_CHECKED);
    const auto hidden=observed.hidden;
    const auto changed=observed.off;
    observed={};
    unsigned dirty=0;
    using Clock=std::chrono::steady_clock;
    const auto time=[&](auto action) {
        std::array<double,61> samples{};
        for (auto& sample:samples) {
            const auto start=Clock::now();
            action();
            for (auto w:{check,push,peer}) UpdateWindow(w);
            sample=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        }
        std::sort(samples.begin(),samples.end());
        return samples[30];
    };
    const auto repeat=time([&] {
        SendMessageW(check,BM_SETCHECK,BST_UNCHECKED,0);
        SendMessageW(push,BM_SETSTATE,FALSE,0);
        SendMessageW(peer,BM_SETCHECK,BST_CHECKED,0);
        for (auto w:{check,push,peer}) dirty+=GetUpdateRect(w,nullptr,FALSE)!=FALSE;
    });
    const auto redundant=observed.off;
    const auto repeatedCaption=time([&] {
        valid &= SetWindowTextW(push,L"&Option")!=FALSE;
    });
    const auto captionRedraw=observed.off-redundant;
    std::array<wchar_t,301> longLabel{};
    longLabel.fill(L'x');
    longLabel[300]=0;
    valid &= SetWindowTextW(push,longLabel.data()) && GetWindowTextLengthW(push)==300;
    longLabel[255]=0;
    valid &= SetWindowTextW(push,longLabel.data()) && GetWindowTextLengthW(push)==255;
    UpdateWindow(push);
    observed={};
    const auto toggle=time([&] {
        SendMessageW(peer,BM_SETCHECK,!SendMessageW(peer,BM_GETCHECK,0,0),0);
    });
    valid &= SendMessageW(peer,BM_GETCHECK,0,0)==BST_UNCHECKED;
    SendMessageW(peer,BM_CLICK,0,0);
    valid &= SendMessageW(peer,BM_GETCHECK,0,0)==BST_CHECKED;
    RECT pending{10,8,22,18},damage{};
    InvalidateRect(check,&pending,FALSE);
    SendMessageW(check,BM_SETCHECK,BST_UNCHECKED,0);
    const bool retained=GetUpdateRect(check,&damage,FALSE) && EqualRect(&damage,&pending);
    std::printf("dialog nested=%d classic=%d valid=%d early=%u hidden=%u redraw=%u redundant=%u dirty=%u retained=%d repeat=%.2f toggle=%.2f texts=%u caption=%.2f\n",
                nested,classic,valid,early,hidden,changed,redundant,dirty,retained,repeat,toggle,captionRedraw,repeatedCaption);
    return valid && !early && !hidden && !changed && !redundant && !captionRedraw && !dirty && retained;
}

int wmain(int argc,wchar_t** argv) {
    if (argc!=2) return 1;
    const bool dialogs=!wcscmp(argv[1],L"--dialog-window");
    if (!dialogs && wcscmp(argv[1],L"--window")) return 1;
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES};
    ui::Context core;
    if (!InitCommonControlsEx(&common) || !core.update_resources(96,ui::Theme::light)) return 2;
    bool ok=true;
    if (dialogs) {
        for (auto theme:{ui::Theme::light,ui::Theme::dark})
            for (bool classic:{false,true}) ok &= dialog_buttons(theme,classic,false);
        ok &= dialog_buttons(ui::Theme::light,false,true);
        ok &= dialog_buttons(ui::Theme::dark,true,true);
        return ok?0:3;
    }
    ok &= check(core,ui::ToolLabel::iconOnly,BS_PUSHBUTTON);
    ok &= check(core,ui::ToolLabel::segment,BS_PUSHBUTTON);
    ok &= check(core,ui::ToolLabel::toggle,BS_AUTOCHECKBOX);
    ok &= check(core,ui::ToolLabel::segment,BS_AUTORADIOBUTTON);
    ok &= check(core,ui::ToolLabel::iconOnly,BS_PUSHBUTTON,true);
    ok &= check(core,ui::ToolLabel::toggle,BS_AUTOCHECKBOX,true);
    return ok?0:3;
}
