#include "Fw3Tabs.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <vector>
#include <string>

namespace ui=fw3::ui;
using Clock=std::chrono::steady_clock;

struct Probe {
    unsigned captions{},requests{},changes{},attempts{},paints{};
    bool veto{},redirect{};
    bool replace{},replaced{},destroy{};
    ui::Tabs* tabs{};
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data) {
        auto& probe=*reinterpret_cast<Probe*>(data);
        if (msg==TCM_GETITEMW && b && (reinterpret_cast<TCITEMW*>(b)->mask&TCIF_TEXT)) ++probe.captions;
        if (msg==WM_PAINT && w==probe.tabs->window()) ++probe.paints;
        if (msg==WM_NOTIFY && b) {
            const auto& note=*reinterpret_cast<NMHDR*>(b);
            if (note.hwndFrom==probe.tabs->window()) {
                if (note.code==TCN_SELCHANGE) {
                    ++probe.changes;
                    if (probe.redirect) probe.tabs->select(0);
                }
                if (note.code==TCN_SELCHANGING) {
                    ++probe.attempts;
                    if (probe.veto) return TRUE;
                }
            }
        }
        if (msg==WM_NOTIFY && b && reinterpret_cast<NMHDR*>(b)->code==ui::tab_close_requested)
            ++probe.requests;
        if (msg==WM_CAPTURECHANGED && w==probe.tabs->window() && probe.destroy) {
            probe.destroy=false;
            DestroyWindow(w);
            return 0;
        }
        if (msg==WM_CAPTURECHANGED && w==probe.tabs->window() && probe.replace) {
            probe.replace=false;
            probe.tabs->erase(0);
            probe.tabs->select(0);
            probe.replaced=true;
        }
        return DefSubclassProc(w,msg,a,b);
    }
};

// Read the actual client pixels twice without advancing the underline clock.
static std::vector<DWORD> pixels(HWND w,int width,int height) {
    std::vector<DWORD> out;
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
    const auto dc=GetDC(w);
    const auto mem=CreateCompatibleDC(dc);
    void* bits{};
    const auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if (dc && mem && bmp) {
        const auto prev=SelectObject(mem,bmp);
        if (BitBlt(mem,0,0,width,height,dc,0,0,SRCCOPY)) {
            GdiFlush();
            auto* first=static_cast<DWORD*>(bits);
            out.assign(first,first+width*height);
            for (auto& color:out) color&=0xffffff;
        }
        SelectObject(mem,prev);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    if (dc) ReleaseDC(w,dc);
    return out;
}

static int run(ui::Theme theme,UINT dpi,int count,bool keys,bool sections=false,bool paths=false) {
    ui::Context core;
    ui::Tabs tabs;
    Probe probe;
    if (!core.update_resources(dpi,theme)) return 2;
    const auto module=GetModuleHandleW(nullptr);
    const int width=sections?core.px(530):1140,height=core.px(sections?180:ui::tab_strip_height);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        10,10,width,height,nullptr,nullptr,module,nullptr);
    if (!host) return 3;
    struct Cleanup { HWND w; ~Cleanup(){ DestroyWindow(w); } } cleanup{host};
    if (!tabs.create(host,module,123,core,sections?ui::TabKind::sections:ui::TabKind::documents)) return 4;
    probe.tabs=&tabs;
    const auto w=tabs.window();
    ui::place(w,{0,0,width,height});
    for (int i=0;i<count;++i) {
        wchar_t name[40]{};
        swprintf_s(name,L"Document %d",i);
        if (!tabs.insert(i,name)) return 5;
        tabs.update(i,name,i%2?ui::TabStatus::modified:ui::TabStatus::saved);
    }
    if (!SetWindowSubclass(w,Probe::proc,3,reinterpret_cast<DWORD_PTR>(&probe))) return 6;
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto full=[&]{RedrawWindow(w,nullptr,nullptr,RDW_UPDATENOW|RDW_INVALIDATE|RDW_ALLCHILDREN);};
    full();
    const auto select=[&](int i){ tabs.select(i); UpdateWindow(w); };
    const auto same=[&]{
        const auto before=pixels(w,width,height);
        full();
        const auto after=pixels(w,width,height);
        if (before.empty() || before.size()!=after.size()) return false;
        int x0=width,x1=0,y0=height,y1=0,n=0;
        for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
            const auto k=y*width+x;
            if (before[k]==after[k]) continue;
            ++n;
            x0=std::min(x,x0); x1=std::max(x,x1);
            y0=std::min(y,y0); y1=std::max(y,y1);
        }
        if (n) std::printf("selected=%d pixel_diff=%d x=%d..%d y=%d..%d\n",tabs.selected(),n,x0,x1,y0,y1);
        return !n;
    };
    select(1);
    if (paths) {
        bool valid=true;
        for (const size_t length:{258u,259u,260u,1023u,1024u,4096u,32766u}) {
            std::wstring path=L"C:\\";
            while (path.size()<length) path+=L"Folder\\";
            path.resize(length-6);
            path+=L"\\A.txt";
            const auto show=[&] {
                tabs.update(1,path.c_str(),ui::TabStatus::saved);
                UpdateWindow(w);
                return pixels(w,width,height);
            };
            const auto before=show();
            unsigned paints=0;
            ULONG64 begin{},end{};
            QueryThreadCycleTime(GetCurrentThread(),&begin);
            for (int i=0;i<30;++i) {
                tabs.update(1,path.c_str(),ui::TabStatus::saved);
                paints+=GetUpdateRect(w,nullptr,FALSE)!=FALSE;
                UpdateWindow(w);
            }
            GdiFlush();
            QueryThreadCycleTime(GetCurrentThread(),&end);
            path.replace(length-3,3,L"png");
            const auto after=show();
            std::wstring actual(length+2,L'\0');
            TCITEMW item{};
            item.mask=TCIF_TEXT;
            item.pszText=actual.data();
            item.cchTextMax=static_cast<int>(actual.size());
            if (!TabCtrl_GetItem(w,1,&item)) return 48;
            const bool stored=!wcscmp(actual.c_str(),path.c_str());
            const bool changed=!before.empty() && before!=after;
            std::printf("path dpi=%u len=%zu stored=%d changed=%d invalidated=%u cycles=%llu\n",
                dpi,length,stored,changed,paints,(end-begin)/30);
            valid &= stored && changed && !paints && same();
        }
        std::wstring filename;
        for (int i=0;i<20;++i) filename+=L"📄보고서";
        for (const auto& prefix:{std::wstring{},std::wstring(1100,L'가')+L"\\"}) {
            const auto base=prefix+filename;
            tabs.update(1,(base+L".xlsx").c_str());
            UpdateWindow(w);
            const auto first=pixels(w,width,height);
            tabs.update(1,(base+L".docx").c_str());
            UpdateWindow(w);
            if (first.empty() || first==pixels(w,width,height) || !same()) return 50;
        }
        return valid?0:49;
    }
    if (!sections && !keys) for (const int distance:{1,3}) {
        probe.captions=0;
        const auto start=Clock::now();
        for (int i=0;i<60;++i) select(i%2?1:1+distance);
        GdiFlush();
        const double us=std::chrono::duration<double,std::micro>(Clock::now()-start).count()/60;
        std::printf("dpi=%u tabs=%d step=%d titles=%u us=%.2f\n",dpi,count,distance,probe.captions,us);
        if (dpi<=120 && probe.captions!=120) return 19;
        if (tabs.selected()!=1 || !same()) return 7;
    }
    SetFocus(w);
    SendMessageW(w,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
    full();
    if (!SetWindowSubclass(host,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&probe))) return 13;
    if (!keys && !sections) {
        RECT tab{};
        if (!TabCtrl_GetItemRect(w,1,&tab)) return 40;
        for (const bool hover : {false,true}) {
            probe.captions=0;
            LONG area=0;
            ULONG64 start{},end{};
            QueryThreadCycleTime(GetCurrentThread(),&start);
            for (int i=0;i<60;++i) {
                if (hover) SendMessageW(w,WM_MOUSEMOVE,0,MAKELPARAM(tab.right-core.px(i%2?48:20),height/2));
                else tabs.update(1,L"Document 1",i%2?ui::TabStatus::modified:ui::TabStatus::saved);
                RECT r{};
                if (!GetUpdateRect(w,&r,FALSE)) return 41;
                area+=(r.right-r.left)*(r.bottom-r.top);
                UpdateWindow(w);
            }
            GdiFlush();
            QueryThreadCycleTime(GetCurrentThread(),&end);
            std::printf("flag dpi=%u hover=%d titles=%u area=%ld cycles=%llu\n",
                        dpi,hover,probe.captions,area/60,(end-start)/60);
            if (probe.captions!=(hover?0u:60u) || !same()) return 42;
            const auto side=core.px(7)+core.px(2);
            if (!hover && area>60*side*side) return 44;
        }
        for (const auto status:{ui::TabStatus::none,ui::TabStatus::saved,ui::TabStatus::modified}) {
            tabs.update(1,L"Document 1",status);
            UpdateWindow(w);
            if (!same()) return 43;
        }
        SendMessageW(w,WM_MOUSELEAVE,0,0);
        full();
        // Preserve a pending caption repair while updating an inactive corner.
        RECT pending{tab.left+16,tab.top+5,tab.left+64,tab.top+12};
        InvalidateRect(w,&pending,FALSE);
        tabs.update(0,L"Document 0",ui::TabStatus::modified);
        RECT dirty{};
        if (!GetUpdateRect(w,&dirty,FALSE) || dirty.right<pending.right) return 45;
        UpdateWindow(w);
        if (!same()) return 46;
        tabs.update(0,L"Renamed",ui::TabStatus::saved);
        UpdateWindow(w);
        if (!same()) return 47;
    }
    if (keys) {
        const auto key=[&](UINT code) {
            MSG msg{w,WM_KEYDOWN,code,1};
            if (!IsDialogMessageW(host,&msg)) DispatchMessageW(&msg);
            UpdateWindow(w);
            SendMessageW(w,WM_KEYUP,code,1);
            UpdateWindow(w);
        };
        TabCtrl_SetCurFocus(w,1);
        full();
        for (const bool commit : {false,true}) {
            probe.paints=probe.captions=probe.changes=0;
            const auto start=Clock::now();
            for (int i=0;i<30;++i) {
                const int expected=i%2 ? 1 : 2;
                const int before=tabs.selected();
                key(i%2 ? VK_LEFT : VK_RIGHT);
                if (TabCtrl_GetCurFocus(w)!=expected || tabs.selected()!=before) return 33;
                if (commit) {
                    key(VK_SPACE);
                    if (tabs.selected()!=expected) return 34;
                }
            }
            GdiFlush();
            const double us=std::chrono::duration<double,std::micro>(Clock::now()-start).count()/30;
            std::printf("key dpi=%u sections=%d commit=%d titles=%u paints=%u changes=%u us=%.2f\n",
                        dpi,sections,commit,probe.captions,probe.paints,probe.changes,us);
            if (probe.captions>(commit?150u:90u)) return 42;
            if (probe.changes!=(commit?30u:0u) || !same()) return 35;
        }
        key(VK_RIGHT);
        if (!same()) return 36;
        probe.veto=true;
        probe.changes=probe.attempts=0;
        key(VK_SPACE);
        if (!probe.attempts || probe.changes || tabs.selected()!=1 || !same()) return 37;
        probe.veto=false;
        TabCtrl_SetCurFocus(w,2);
        UpdateWindow(w);
        probe.changes=0;
        probe.redirect=true;
        key(VK_SPACE);
        probe.redirect=false;
        if (probe.changes!=1 || tabs.selected()!=0 || !same()) return 43;
        if (!sections) {
            TabCtrl_SetCurFocus(w,0);
            UpdateWindow(w);
            for (int i=1;i<std::min(count,9);++i) {
                key(VK_RIGHT);
                if (TabCtrl_GetCurFocus(w)!=i || !same()) return 44;
            }
        }
        for (const int i:{count-1,0,3}) {
            TabCtrl_SetCurFocus(w,i);
            UpdateWindow(w);
            if (TabCtrl_GetCurFocus(w)!=i || !same()) return 38;
        }
        SetFocus(host);
        UpdateWindow(w);
        if (!same()) return 39;
        probe.paints=0;
        for (const auto mode:{UIS_SET,UIS_CLEAR}) {
            SendMessageW(host,WM_CHANGEUISTATE,MAKEWPARAM(mode,UISF_HIDEFOCUS),0);
            UpdateWindow(w);
        }
        const auto unfocused=probe.paints;
        SetFocus(w);
        UpdateWindow(w);
        if (!same()) return 40;
        probe.paints=0;
        for (const auto mode:{UIS_SET,UIS_CLEAR}) {
            SendMessageW(host,WM_CHANGEUISTATE,MAKEWPARAM(mode,UISF_HIDEACCEL),0);
            UpdateWindow(w);
        }
        std::printf("cues dpi=%u sections=%d unfocused=%u mnemonic=%u\n",dpi,sections,unfocused,probe.paints);
        if (unfocused || probe.paints) return 51;
        RECT pending{0,0,3,3};
        InvalidateRect(w,&pending,FALSE);
        SendMessageW(host,WM_CHANGEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEACCEL),0);
        RECT dirty{};
        if (!GetUpdateRect(w,&dirty,FALSE) || !EqualRect(&dirty,&pending)) return 54;
        UpdateWindow(w);
        const auto visibleFocus=pixels(w,width,height);
        for (const auto mode:{UIS_SET,UIS_CLEAR}) {
            SendMessageW(w,WM_CHANGEUISTATE,MAKEWPARAM(mode,UISF_HIDEFOCUS),0);
            UpdateWindow(w);
            if (!same()) return 41;
            if (bool(SendMessageW(w,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)!=(mode==UIS_SET)) return 52;
            if ((visibleFocus==pixels(w,width,height))!=(mode==UIS_CLEAR)) return 53;
        }
        return 0;
    }
    const auto press=[&](int index) {
        RECT bounds{};
        if (!TabCtrl_GetItemRect(w,index,&bounds)) return false;
        const auto point=MAKELPARAM(bounds.left+core.px(25),(bounds.top+bounds.bottom)/2);
        SendMessageW(w,WM_MOUSEMOVE,0,point);
        UpdateWindow(w);
        SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point);
        UpdateWindow(w);
        SendMessageW(w,WM_LBUTTONUP,0,point);
        UpdateWindow(w);
        return GetCapture()!=w;
    };
    if (sections) {
        if (TabCtrl_GetRowCount(w)<2) return 27;
        for (const int i:{count-1,0,2,count-2,1}) {
            if (!press(i) || tabs.selected()!=i || !same()) return 28;
        }
        std::printf("sections dpi=%u changes=%u\n",dpi,probe.changes);
        return probe.changes==5 ? 0 : 29;
    }
    for (const int distance:{0,1,2}) {
        probe.paints=probe.captions=probe.changes=probe.attempts=0;
        const auto start=Clock::now();
        for (int i=0;i<20;++i) {
            const auto index=1+(i%2?0:distance);
            if (!press(index) || tabs.selected()!=index) return 24;
        }
        GdiFlush();
        const double us=std::chrono::duration<double,std::micro>(Clock::now()-start).count()/20;
        std::printf("mouse dpi=%u step=%d titles=%u paints=%u changes=%u us=%.2f\n",
            dpi,distance,probe.captions,probe.paints,probe.changes,us);
        // Allow native hover/focus paints, but fail on repeated full strips.
        if (probe.captions>(distance?120u:60u)) return 31;
        if (probe.changes!=(distance?20u:0u) || !same()) return 25;
    }
    for (const int i:{2,1,3,0,1}) {
        if (!press(i) || tabs.selected()!=i || !same()) return 30;
    }
    probe.veto=true;
    probe.attempts=probe.changes=0;
    if (!press(2) || !probe.attempts || probe.changes || tabs.selected()!=1 || !same()) return 26;
    probe.veto=false;
    probe.redirect=true;
    if (!press(2) || probe.changes!=1 || tabs.selected()!=0 || !same()) return 32;
    probe.redirect=false;
    for (const int i:{2,4,count-1,count-2,0,3}) {
        select(i);
        if (tabs.selected()!=i || !same()) return 8;
    }
    RECT item{};
    if (!TabCtrl_GetItemRect(w,1,&item)) return 9;
    SendMessageW(w,WM_MOUSEMOVE,0,MAKELPARAM(item.left+8,item.top+10));
    UpdateWindow(w);
    select(2);
    if (!same()) return 10;
    tabs.update(1,L"Updated");
    select(3);
    if (!same()) return 11;
    tabs.select(1);
    tabs.select(4);
    select(0);
    if (!same()) return 12;

    if (!TabCtrl_GetItemRect(w,0,&item)) return 14;
    const auto point=MAKELPARAM(item.right-core.px(20),height/2);
    const auto click=[&] {
        SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point);
        if (GetCapture()!=w) return false;
        SendMessageW(w,WM_LBUTTONUP,0,point);
        return GetCapture()!=w;
    };
    if (!click() || probe.requests!=1) return 15;
    probe.replace=true;
    if (!click() || !probe.replaced) return 16;
    std::printf("replacement_close_requests=%u\n",probe.requests-1);
    if (probe.requests!=1) return 18;
    if (!click() || probe.requests!=2) return 17;
    SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point);
    if (GetCapture()!=w) return 20;
    SetWindowPos(w,nullptr,0,0,0,0,SWP_HIDEWINDOW|SWP_NOZORDER|SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    if (GetCapture()==w) return 21;
    ShowWindow(w,SW_SHOWNA);
    SendMessageW(w,WM_LBUTTONUP,0,point);
    if (probe.requests!=2) return 22;
    probe.destroy=true;
    if (!click() || IsWindow(w) || probe.requests!=2) return 23;
    return 0;
}

int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_TAB_CLASSES};
    const bool paths=argc==2 && !wcscmp(argv[1],L"--paths");
    const bool keys=argc==2 && !wcscmp(argv[1],L"--keys");
    if (argc!=2 || (!keys && !paths && wcscmp(argv[1],L"--window")) || !ui::enable_per_monitor_dpi() ||
        !InitCommonControlsEx(&controls)) return 1;
    if (paths) {
        const auto light=run(ui::Theme::light,96,7,false,false,true);
        const auto dark=run(ui::Theme::dark,144,32,false,false,true);
        return light ? light : dark;
    }
    if (const auto rc=run(ui::Theme::light,96,7,keys)) return rc;
    if (const auto rc=run(ui::Theme::dark,120,256,keys)) return rc;
    if (const auto rc=run(ui::Theme::light,144,32,keys)) return rc;
    if (const auto rc=run(ui::Theme::light,96,10,keys,true)) return rc;
    return run(ui::Theme::dark,120,10,keys,true);
}
