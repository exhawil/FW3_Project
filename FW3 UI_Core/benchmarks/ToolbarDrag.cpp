#include "Fw3Ui.hpp"
#include <cstdio>
#include <cwchar>

namespace ui=fw3::ui;
struct Probe {
    ui::ToolbarLayout toolbar;
    HWND buttons[8]{};
    unsigned fixed{},moving{},frames{},misplaced{};
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM a,LPARAM b,UINT_PTR id,DWORD_PTR data) {
        auto& p=*reinterpret_cast<Probe*>(data);
        if (msg==WM_PAINT) {
            if (id==8) {
                PAINTSTRUCT ps{};
                const auto dc=BeginPaint(w,&ps);
                FillRect(dc,&ps.rcPaint,GetSysColorBrush(COLOR_WINDOW));
                p.toolbar.paint(dc);
                EndPaint(w,&ps);
                return 0;
            }
            ++(id<2?p.moving:p.fixed);
        }
        return DefSubclassProc(w,msg,a,b);
    }
    void check(HWND host) {
        for (unsigned i=0;i<8;++i) {
            RECT actual{};
            GetWindowRect(buttons[i],&actual);
            MapWindowPoints(nullptr,host,reinterpret_cast<POINT*>(&actual),2);
            const auto expected=toolbar.item(i,0);
            if (!IsRectEmpty(&expected) && !EqualRect(&expected,&actual)) ++misplaced;
        }
    }
    void pump(HWND host,DWORD duration) {
        const auto frame=RegisterWindowMessageW(L"FW3.UI.Core.AnimationFrame");
        const auto start=GetTickCount64();
        do {
            MSG m{};
            while (PeekMessageW(&m,host,frame,frame,PM_REMOVE)) {
                DispatchMessageW(&m);
                ++frames;
                check(host);
            }
            RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
            Sleep(1);
        } while (GetTickCount64()-start<duration);
        check(host);
    }
};

int wmain(int argc,wchar_t** argv) {
    if (argc!=2 || wcscmp(argv[1],L"--window")) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES};
    if (!ui::enable_per_monitor_dpi() || !InitCommonControlsEx(&controls)) return 2;
    ui::Context core;
    if (!core.update_resources(96,ui::Theme::light)) return 3;
    Probe p;
    const auto host=CreateWindowW(WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,40,40,800,88,
                                  nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host) return 4;
    struct Cleanup { HWND w; ~Cleanup(){DestroyWindow(w);} } cleanup{host};
    p.toolbar.attach(host,core,nullptr);
    const auto watch=[&](HWND w,unsigned id) {
        return w && SetWindowSubclass(w,Probe::proc,id,reinterpret_cast<DWORD_PTR>(&p));
    };
    if (!watch(host,8)) return 5;
    ui::ToolbarLayout::Button buttons[8]{};
    std::span<const ui::ToolbarLayout::Button> groups[8]{};
    for (unsigned i=0;i<8;++i) {
        const auto w=CreateWindowW(WC_BUTTONW,L"Tool",WS_CHILD|WS_VISIBLE,
            0,0,0,0,host,nullptr,GetModuleHandleW(nullptr),nullptr);
        p.buttons[i]=w;
        if (!w || !ui::style_tool_button(w,core,ui::ToolIcon::none,ui::ToolLabel::iconOnly) || !watch(w,i)) return 6;
        buttons[i]={w,68};
        groups[i]={buttons+i,1};
    }
    p.toolbar.place_dynamic({4,4,792,36},groups,0,0);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    p.pump(host,80);
    const auto first=p.toolbar.group(0),second=p.toolbar.group(1);
    const auto from=MAKELPARAM(first.left+3,first.top+10),to=MAKELPARAM(second.right-1,second.top+10);
    p.fixed=p.moving=0;
    LARGE_INTEGER start{},end{},freq{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    for (int i=0;i<100;++i) {
        SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,from);
        if (GetCapture()!=host) return 7;
        SendMessageW(host,WM_LBUTTONUP,0,from);
    }
    GdiFlush();
    QueryPerformanceCounter(&end);
    std::printf("click_us %.2f fixed_paints %u moving_paints %u\n",
        double(end.QuadPart-start.QuadPart)*10000/freq.QuadPart,p.fixed,p.moving);
    const auto idle=p.fixed;
    p.fixed=p.moving=0;
    for (int i=0;i<4;++i) {
        SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,from);
        SendMessageW(host,WM_MOUSEMOVE,MK_LBUTTON,to);
        if (i==0 || i==3) {
            p.pump(host,70);
            SendMessageW(host,WM_KEYDOWN,VK_ESCAPE,1);
        } else SendMessageW(host,WM_LBUTTONUP,0,to);
        p.pump(host,320);
        if (GetCapture()==host || p.toolbar.group(0).left!=(i==1?second.left:first.left)) return 8;
    }
    std::printf("frames %u fixed_paints %u moving_paints %u misplaced %u\n",
                p.frames,p.fixed,p.moving,p.misplaced);
    if (p.misplaced || !p.moving || idle || p.fixed) return 9;
    for (int i=0;i<4;++i) {
        SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,from);
        SendMessageW(host,WM_MOUSEMOVE,MK_LBUTTON,to);
        if (i==0) SetWindowPos(host,nullptr,0,0,0,0,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOMOVE|SWP_HIDEWINDOW);
        if (i==1) EnableWindow(host,FALSE);
        if (i==2) SetCapture(p.buttons[6]);
        if (i==3) {
            // A duplicate press must not replace the saved layout for Escape.
            SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,from);
            SendMessageW(host,WM_KEYDOWN,VK_ESCAPE,1);
        }
        if (GetCapture()==host || (i==2 && GetCapture()!=p.buttons[6])) return 10+i;
        if (i==0) ShowWindow(host,SW_SHOWNOACTIVATE);
        if (i==1) EnableWindow(host,TRUE);
        if (i==2) ReleaseCapture();
        p.pump(host,320);
        if (p.toolbar.group(0).left!=first.left || p.misplaced) return 14+i;
    }
    // Exchange the last and first groups of adjacent rows at a compressed width.
    p.toolbar.place_dynamic({4,4,308,36},groups,4,308,false,4);
    p.pump(host,60);
    const auto upper=p.toolbar.group(3),lower=p.toolbar.group(4);
    const auto across=MAKELPARAM(lower.right-1,lower.top+10);
    SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(upper.left+3,upper.top+10));
    SendMessageW(host,WM_MOUSEMOVE,MK_LBUTTON,across);
    SendMessageW(host,WM_LBUTTONUP,0,across);
    p.pump(host,320);
    const auto nowUpper=p.toolbar.group(4),nowLower=p.toolbar.group(3);
    if (!EqualRect(&nowUpper,&upper) || !EqualRect(&nowLower,&lower) || p.misplaced) return 18;
    return 0;
}
