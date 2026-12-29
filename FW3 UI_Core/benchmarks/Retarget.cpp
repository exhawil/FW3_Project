#include "Fw3Tabs.hpp"
#include <chrono>
#include <cstdio>
#include <cwchar>

namespace ui=fw3::ui;
using Clock=std::chrono::steady_clock;

int wmain(int argc,wchar_t** argv) {
    if ((argc!=2 && argc!=3) || wcscmp(argv[1],L"--window") || (argc==3 && wcscmp(argv[2],L"--paint-each"))) return 1;
    if (!ui::enable_per_monitor_dpi()) return 2;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_TAB_CLASSES};
    ui::Context core;
    if (!InitCommonControlsEx(&controls) || !core.update_resources(96,ui::Theme::light)) return 3;
    if (core.high_contrast() || !ui::detail::BarSlide::enabled()) {
        std::puts("motion disabled");
        return 0;
    }
    ui::Tabs tabs;
    const auto module=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,640,90,nullptr,nullptr,module,nullptr);
    if (!host) return 4;
    struct Owner { HWND w; ~Owner() { DestroyWindow(w); } } owner{host};
    if (!tabs.create(host,module,101,core)) return 5;
    ui::place(tabs.window(),{0,44,640,80});
    HWND buttons[6]{};
    for (int i=0;i<6;++i) {
        auto& w=buttons[i];
        w=CreateWindowW(WC_BUTTONW,L"Mode",WS_CHILD|WS_VISIBLE,
            i*100,0,100,34,host,nullptr,module,nullptr);
        if (!w || !ui::style_tool_button(w,core,ui::ToolIcon::none,ui::ToolLabel::segment)) return 6;
        if (i<3 && !tabs.insert(i,L"Tab")) return 7;
    }
    tabs.select(0);
    ui::set_tool_button_active(buttons[0],true);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    const bool paintEach=argc==3;
    const int count=paintEach ? 121 : 1201;
    const auto frame=ui::detail::BarSlide::message();
    const auto measure=[&](const char* name,auto select,HWND tab) {
        ULONG64 first{},last{};
        QueryThreadCycleTime(GetCurrentThread(),&first);
        const auto start=Clock::now();
        for (int i=1;i<=count;++i) {
            select(i);
            if (paintEach || i==count)
                RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);
        }
        GdiFlush();
        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        QueryThreadCycleTime(GetCurrentThread(),&last);
        // Leave all frame messages queued until the final animation has expired.
        Sleep(250);
        MSG msg{};
        int messages=0;
        while (PeekMessageW(&msg,nullptr,frame,frame,PM_REMOVE)) {
            ++messages;
            DispatchMessageW(&msg);
        }
        RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);
        std::printf("%s count %d messages %d input_us %.1f cycles %llu\n",name,count,messages,us,last-first);
        if (messages!=1) return false;
        for (int i=0;i<(tab ? 3 : 6);++i) {
            RECT r{};
            if (tab && !TabCtrl_GetItemRect(tab,i,&r)) return false;
            const auto w=tab ? tab : buttons[i];
            const auto dc=GetDC(w);
            const auto color=GetPixel(dc,tab ? (r.left+r.right)/2 : 50,tab ? ui::tab_strip_height-1 : 33);
            ReleaseDC(w,dc);
            if (color==CLR_INVALID || (color==core.colors().accent)!=(i==1)) return false;
        }
        return true;
    };
    if (!measure("buttons",[&](int i) {
        ui::set_tool_button_active(buttons[(i-1)%6],false);
        ui::set_tool_button_active(buttons[i%6],true);
    },nullptr)) return 8;
    if (!measure("tabs",[&](int i) {tabs.select(i%3);},tabs.window())) return 9;
    return 0;
}
