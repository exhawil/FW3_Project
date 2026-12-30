#include "Fw3Ui.hpp"
#include <cstdio>
#include <cwchar>

namespace ui=fw3::ui;
namespace {
constexpr COLORREF paper=RGB(255,255,255), band=RGB(221,235,252), icon=RGB(55,80,110);
LONG edge=130;
unsigned fixedPaints{};
LRESULT CALLBACK scrollList(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR) {
    if (m==WM_VSCROLL && LOWORD(a)==SB_THUMBTRACK) {
        const int next=HIWORD(a),delta=GetScrollPos(w,SB_VERT)-next;
        SetScrollPos(w,SB_VERT,next,TRUE);
        ScrollWindowEx(w,0,delta,nullptr,nullptr,nullptr,nullptr,SW_INVALIDATE);
        return 0;
    }
    return DefSubclassProc(w,m,a,b);
}
LRESULT CALLBACK paint(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR) {
    if (m==WM_PAINT) {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(w,&ps);
        ui::fill(dc,ps.rcPaint,paper);
        ui::fill(dc,{edge+14,34,470,60},band);
        ui::fill(dc,{edge+18,40,edge+28,54},icon);
        ui::fill(dc,{edge+14,66,470,92},band);
        EndPaint(w,&ps);
        return 0;
    }
    return DefSubclassProc(w,m,a,b);
}
LRESULT CALLBACK observe(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR) {
    if (m==WM_PAINT || m==WM_ERASEBKGND) ++fixedPaints;
    return DefSubclassProc(w,m,a,b);
}
int run() {
    ui::Context core;
    if (!core.update_resources(96,ui::Theme::light)) return 2;
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        30,30,480,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    struct Close { HWND w; ~Close(){if(w) DestroyWindow(w);} } close{host};
    if (!host || !SetWindowSubclass(host,paint,1,0)) return 3;
    const auto child=[&](DWORD style=0) {
        return CreateWindowW(WC_STATICW,L"",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS|style,
            0,0,1,1,host,nullptr,nullptr,nullptr);
    };
    const auto list=child(WS_VSCROLL),date=child(),party=child(),fixed=child();
    const auto divider=ui::create_pane_divider(host,core,ui::DividerDirection::vertical);
    if (!list || !date || !party || !divider || !fixed || !SetWindowSubclass(fixed,observe,1,0)) return 4;
    if (!SetWindowSubclass(list,scrollList,1,0)) return 8;
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE,0,199,12};
    SetScrollInfo(list,SB_VERT,&info,FALSE);
    if (!ui::style_scrollbars(core,list)) return 7;
    const auto layout=[&] {
        const ui::WindowPlacement items[]{
            {list,{0,0,edge-6,180}},{divider,{edge-6,0,edge,180}},
            {date,{edge+34,38,466,56}},{party,{edge+34,70,430,88}},
            {fixed,{435,70,466,88}}
        };
        ui::place_windows(items);
    };
    layout();
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    fixedPaints=0;
    const auto errors=[&] {
        unsigned wrong=0;
        auto dc=GetDC(host);
        for (int y:{35,45,59,67,91}) for (LONG x=edge;x<edge+34;++x) {
            const auto expected=x<edge+14 ? paper :
                y==45 && x>=edge+18 && x<edge+28 ? icon : band;
            if (GetPixel(dc,x,y)!=expected) ++wrong;
        }
        ReleaseDC(host,dc);
        return wrong;
    };
    if (errors()) return 5;
    unsigned scroll{},move{};
    for (LONG next:{156,183,233,200,131,130}) {
        const auto thumb=GetWindow(list,GW_CHILD);
        if (!thumb || !IsWindowVisible(thumb)) return 9;
        SendMessageW(thumb,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(5,10));
        if (GetCapture()!=thumb) return 10;
        SendMessageW(thumb,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(5,40));
        if (GetScrollPos(list,SB_VERT)<=0) return 11;
        UpdateWindow(list);
        scroll+=errors();
        SendMessageW(thumb,WM_LBUTTONUP,0,MAKELPARAM(5,10));
        if (GetCapture()==thumb || GetScrollPos(list,SB_VERT)!=0) return 12;
        UpdateWindow(list);
        scroll+=errors();
        {
            ui::PaneLayoutPaint frame(list);
            edge=next;
            layout();
            frame.repaint({0,0,480,180});
        }
        const auto failed=errors();
        move+=failed;
        if (failed) RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_NOCHILDREN|RDW_UPDATENOW);
    }
    std::printf("scroll=%u move=%u fixed=%u\n",scroll,move,fixedPaints);
    return scroll || move || fixedPaints ? 6 : 0;
}
}
int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_WIN95_CLASSES};
    if (argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&common)) return 1;
    return run();
}
