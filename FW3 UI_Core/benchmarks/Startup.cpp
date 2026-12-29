#include "Fw3Dock.hpp"
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>

namespace ui=fw3::ui;
using Clock=std::chrono::steady_clock;
static double us(Clock::time_point from,Clock::time_point to) {
    return std::chrono::duration<double,std::micro>(to-from).count();
}
static DWORD gdi() { return GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS); }

static int resources() {
    constexpr int count=301;
    std::array<double,count> cold{},media{};
    // Warm up process-wide GDI state before counting live objects.
    for (int i=0;i<16;++i) {
        ui::Context seed[4];
        for (auto& c : seed)
            if (!c.update_resources(96,ui::Theme::light)) return 1;
        if (!seed[0].update_media_resources(96,ui::Theme::dark)) return 1;
    }
    GdiFlush();
    const auto start=gdi();
    DWORD peak{};
    for (int i=0;i<count;++i) {
        ui::Context group[4];
        const auto before=Clock::now();
        for (auto& c : group)
            if (!c.update_resources(96,ui::Theme::light)) return 2;
        cold[i]=us(before,Clock::now());
        if (!i) peak=gdi()-start;
        if (!group[0].update_media_resources(96,ui::Theme::dark)) return 3;
        const auto refresh=Clock::now();
        for (int j=0;j<16;++j)
            if (!group[0].update_media_resources(96,ui::Theme::dark)) return 4;
        media[i]=us(refresh,Clock::now())/16;
    }
    GdiFlush();
    std::sort(cold.begin(),cold.end());
    std::sort(media.begin(),media.end());
    std::printf("four_us %.3f %.3f media_us %.3f %.3f live_gdi %lu retained_gdi %ld\n",
        cold[150],cold[285],media[150],media[285],peak,long(gdi())-long(start));
    return gdi()>start ? 5 : 0;
}

static int window(Clock::time_point entry,bool resize=false) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 6;
    const auto before=Clock::now();
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        50,50,780,220,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host) return 7;
    struct Owner { HWND w; ~Owner() { DestroyWindow(w); } } owner{host};
    ui::Context core;
    if (!core.update_resources(GetDpiForWindow(host),ui::Theme::light)) return 8;
    ui::DockPane panes[3];
    const wchar_t* names[]{L"색상 선택",L"레이어",L"편집 히스토리"};
    for (int i=0;i<3;++i) {
        auto& pane=panes[i];
        if (!pane.create(host,100+i,names[i],{180,100},{260,220})) return 9;
        pane.restore({});
        pane.style(ui::Theme::light);
        pane.place({260*i,0,260*(i+1),220});
    }
    const auto created=Clock::now();
    ui::show_window(host,nullptr,SW_SHOWNOACTIVATE);
    GdiFlush();
    const auto painted=Clock::now();
    if (FAILED(DwmFlush())) return 10;
    const auto composed=Clock::now();
    for (const auto& pane:panes)
        if (!IsWindowVisible(pane.window()) || GetUpdateRect(pane.window(),nullptr,FALSE)) return 11;
    std::printf("create_us %.3f paint_us %.3f entry_paint_us %.3f entry_dwm_us %.3f gdi %lu\n",
        us(before,created),us(created,painted),us(entry,painted),us(entry,composed),gdi());
    if (!resize) return 0;
    auto& pane=panes[0];
    const auto button=GetDlgItem(pane.window(),2);
    RECT initial{};
    if (!GetWindowRect(button,&initial)) return 14;
    const int header=pane.header_height(GetDpiForWindow(pane.window()));
    unsigned headerDirty{};
    const auto start=Clock::now();
    for (int i=0;i<400;++i) {
        const int h=i%2 ? 220 : 180;
        pane.place({0,0,260,h});
        RECT dirty{};
        const bool invalid=GetUpdateRect(pane.window(),&dirty,FALSE)!=FALSE;
        if (invalid && dirty.top<header) ++headerDirty;
        if (h==220 && (!invalid || dirty.bottom<h || dirty.top>180)) return 19;
        RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
        RECT current{};
        if (!GetWindowRect(button,&current) || !EqualRect(&initial,&current) ||
            pane.body().bottom!=h || !IsWindowVisible(button)) return 15;
    }
    GdiFlush();
    std::printf("resize_us %.3f header_dirty %u\n",us(start,Clock::now())/400,headerDirty);
    if (headerDirty==400) return 20;
    pane.place({0,0,210,220});
    RECT narrow{};
    if (!GetWindowRect(button,&narrow) || initial.left-narrow.left!=50) return 16;
    pane.set_side(ui::DockSide::floating);
    if (IsWindowVisible(button) || !IsWindowVisible(pane.window())) return 17;
    pane.set_side(ui::DockSide::right);
    pane.place({0,0,260,220});
    return IsWindowVisible(button) ? 0 : 18;
}

// Tear down the first window immediately, while font initialization may still run.
static int lifetime() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 6;
    const auto users=[] { return GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS); };
    DWORD fonts{},windows{};
    Clock::time_point start{};
    for (int i=0;i<210;++i) {
        const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP,
            0,0,260,220,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!host) return 7;
        {
            ui::DockPane pane;
            if (!pane.create(host,100,L"레이어",{180,100},{260,220})) {
                DestroyWindow(host);
                return 9;
            }
        }
        DestroyWindow(host);
        if (i==9) {
            GdiFlush();
            fonts=gdi();
            windows=users();
            start=Clock::now();
        }
    }
    GdiFlush();
    const auto dg=long(gdi())-long(fonts),du=long(users())-long(windows);
    std::printf("iterations 200 reopen_us %.3f gdi_delta %ld user_delta %ld\n",us(start,Clock::now())/200,dg,du);
    return dg>0 || du>0 ? 13 : 0;
}

int wmain(int argc,wchar_t** argv) {
    const auto entry=Clock::now();
    if (!ui::enable_per_monitor_dpi()) return 12;
    if (argc==2 && !wcscmp(argv[1],L"--window")) return window(entry);
    if (argc==2 && !wcscmp(argv[1],L"--lifetime")) return lifetime();
    if (argc==2 && !wcscmp(argv[1],L"--resize")) return window(entry,true);
    return resources();
}
