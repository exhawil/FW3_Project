#include "Fw3Tabs.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>

namespace ui = fw3::ui;
struct Window {
    HWND hwnd;
    ~Window() { if (hwnd) DestroyWindow(hwnd); }
};

struct Counts {
    int rects{}, captions{};
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
        auto& c = *reinterpret_cast<Counts*>(ref);
        if (m==TCM_GETITEMRECT) ++c.rects;
        if (m==TCM_GETITEMW && lp && (reinterpret_cast<TCITEMW*>(lp)->mask&TCIF_TEXT)) ++c.captions;
        return DefSubclassProc(w,m,wp,lp);
    }
};

static bool measure(HWND host, const ui::Context& core, int count) {
    ui::Tabs tabs;
    if (!tabs.create(host,GetModuleHandleW(nullptr),42,core)) return false;
    Counts calls;
    const Window control{tabs.window()};
    const auto w = control.hwnd;
    const int width = 976, height = tabs.height();
    ui::place(w,{0,0,width,height});
    for (int i=0;i<count;++i) {
        wchar_t title[64]{};
        swprintf_s(title,L"문서 %d - Report.txt",i);
        if (!tabs.insert(i,title)) return false;
        tabs.update(i,title,i%2 ? ui::TabStatus::saved : ui::TabStatus::modified);
    }
    tabs.select(count-1);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN|RDW_INVALIDATE);
    RECT tab{};
    if (!TabCtrl_GetItemRect(w,count-1,&tab) || tab.left<0 || tab.left>=width) return false;
    if (!SetWindowSubclass(w,Counts::proc,1,reinterpret_cast<DWORD_PTR>(&calls))) return false;
    wchar_t current[64]{};
    swprintf_s(current,L"문서 %d - Report.txt",count-1);
    int invalidated=0;
    for (int i=0;i<100;++i) {
        tabs.update(count-1,current,ui::TabStatus::saved);
        invalidated+=GetUpdateRect(w,nullptr,FALSE)!=FALSE;
        UpdateWindow(w);
    }
    fprintf(stderr,"tabs=%d identical_updates=100 invalidated=%d\n",count,invalidated);
    tabs.update(count-1,current,ui::TabStatus::modified);
    if (!GetUpdateRect(w,nullptr,FALSE)) return false;
    tabs.update(count-1,current,ui::TabStatus::saved);
    UpdateWindow(w);
    const int barY = height-core.px(ui::metrics::activeBarHeight);
    const RECT regions[]{{tab.left-20,barY,tab.right,height},{tab.left,0,tab.right,height},{0,0,width,height}};
    const char* names[]{"bar","tab","strip"};
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    for (int k=0;k<3;++k) {
        auto draw = [&] {
            RedrawWindow(w,&regions[k],nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOCHILDREN);
            GdiFlush();
        };
        for(int i=0;i<12;++i) draw();
        calls={};
        const auto gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        std::array<double,301> samples{};
        ULONG64 cyclesBefore{}, cyclesAfter{};
        if (!QueryThreadCycleTime(GetCurrentThread(),&cyclesBefore)) return false;
        for(auto& us:samples) {
            LARGE_INTEGER start{},end{};
            QueryPerformanceCounter(&start);
            draw();
            QueryPerformanceCounter(&end);
            us=1e6*(end.QuadPart-start.QuadPart)/freq.QuadPart;
        }
        if (!QueryThreadCycleTime(GetCurrentThread(),&cyclesAfter)) return false;
        std::sort(samples.begin(),samples.end());
        const auto dc=GetDC(w);
        const auto copy=CreateCompatibleDC(dc);
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),width-48,-height,1,32,BI_RGB};
        void* pixels{};
        const auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        const auto old=SelectObject(copy,bitmap);
        const bool ok=old && BitBlt(copy,0,0,width-48,height,dc,0,0,SRCCOPY) && GdiFlush();
        uint32_t hash=2166136261u;
        if (ok) for(int i=0;i<(width-48)*height;++i)
            hash=(hash^(static_cast<DWORD*>(pixels)[i]&0xffffffu))*16777619u;
        SelectObject(copy,old);
        DeleteObject(bitmap);
        DeleteDC(copy);
        ReleaseDC(w,dc);
        if (!ok) return false;
        const auto growth=int(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS))-int(gdi);
        printf("%d,%s,%.2f,%.2f,%d,%d,%d,%08x,%llu\n",count,names[k],samples[150],samples[285],
               calls.rects/301,calls.captions/301,growth,hash,(cyclesAfter-cyclesBefore)/samples.size());
        if (growth>0 || !calls.rects) return false;
    }
    return true;
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_TAB_CLASSES};
    if(!InitCommonControlsEx(&controls)) return 1;
    ui::Context core;
    if(!core.update_resources(96,ui::Theme::light)) return 2;
    const Window host{CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        24,48,976,30,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr)};
    puts("count,region,median_us,p95_us,rects,captions,gdi_delta,hash,cycles");
    if(!host.hwnd || !measure(host.hwnd,core,6) || !measure(host.hwnd,core,256)) return 3;
    return 0;
}
