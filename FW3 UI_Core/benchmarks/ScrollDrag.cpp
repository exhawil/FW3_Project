#include "Fw3Ui.hpp"
#include <algorithm>
#include <richedit.h>
#include <cstdio>
#include <cwchar>
namespace ui=fw3::ui;

static int run(bool vertical) {
    ui::Context core;
    const auto instance=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,600,320,nullptr,nullptr,instance,nullptr);
    struct Cleanup { HWND w; ~Cleanup(){if(w) DestroyWindow(w);} } cleanup{host};
    if (!host || !core.update_resources(GetDpiForWindow(host),ui::Theme::dark)) return 1;
    if (core.high_contrast()) return 2;
    const auto list=CreateWindowW(WC_LISTVIEWW,L"",WS_CHILD|WS_VISIBLE|LVS_REPORT|LVS_OWNERDATA,
        5,5,540,280,host,nullptr,instance,nullptr);
    if (!list || !ui::style_list(core,list)) return 3;
    LVCOLUMNW col{LVCF_WIDTH};
    col.cx=vertical?540:30000;
    ListView_InsertColumn(list,0,&col);
    ListView_SetItemCountEx(list,vertical?100000:1,0);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_INVALIDATE|RDW_ALLCHILDREN);
    const auto bar=FindWindowExW(list,nullptr,L"FW3.UI.ScrollbarView",nullptr);
    RECT rect{},row{};
    if (!bar || !GetClientRect(bar,&rect) || !ListView_GetItemRect(list,0,&row,LVIR_BOUNDS)) return 4;
    const int extent=vertical?rect.bottom:rect.right;
    const auto axis=vertical?SB_VERT:SB_HORZ;
    const auto pos=[&] {return GetScrollPos(list,axis);};
    const auto input=[&](UINT msg,int x) {
        const auto point=vertical?MAKELPARAM(6,x):MAKELPARAM(x,6);
        SendMessageW(bar,msg,msg==WM_LBUTTONUP?0:MK_LBUTTON,point);
    };
    const auto seek=[&](int n){
        const int delta=n-pos();
        ListView_Scroll(list,vertical?0:delta,vertical?delta*(row.bottom-row.top):0);
        UpdateWindow(list);
    };
    seek(12345);
    if(pos()!=12345) return 5;
    SCROLLINFO info{sizeof(info),SIF_ALL};
    if(!GetScrollInfo(list,axis,&info)) return 6;
    const int limit=info.nMax-int(info.nPage)+1;
    const int travel=extent-core.px(4)*2-core.px(32);
    const int start=core.px(4)+MulDiv(travel,pos(),limit)+core.px(6);
    input(WM_LBUTTONDOWN,start);
    if(GetCapture()!=bar) return 7;
    input(WM_MOUSEMOVE,start);
    const int stationary=pos();
    ULONG64 begin{},end{};
    QueryThreadCycleTime(GetCurrentThread(),&begin);
    for(int i=0;i<10000;++i) input(WM_MOUSEMOVE,start);
    QueryThreadCycleTime(GetCurrentThread(),&end);
    input(WM_MOUSEMOVE,start+10);
    const int middle=pos();
    input(WM_MOUSEMOVE,start);
    const int restored=pos();
    input(WM_MOUSEMOVE,start+10);
    input(WM_LBUTTONUP,extent+20);
    const int final=pos();
    std::printf("vertical=%d stationary=%d middle=%d final=%d limit=%d cycles=%llu\n",
        vertical,stationary,middle,final,limit,(end-begin)/10000);
    bool ok=stationary==12345 && restored==12345 && middle>12345 && final==limit && GetCapture()!=bar;
    seek(0);
    const int grab=core.px(10);
    input(WM_LBUTTONDOWN,grab);
    input(WM_LBUTTONUP,extent);
    if (pos()!=limit || GetCapture()==bar) return 11;
    seek(0);
    SetCapture(host);
    const SUBCLASSPROC interrupt=[](HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR)->LRESULT{
        if(m==WM_CAPTURECHANGED && b) SendMessageW(reinterpret_cast<HWND>(b),WM_CANCELMODE,0,0);
        return DefSubclassProc(w,m,a,b);
    };
    if(!SetWindowSubclass(host,interrupt,1,0)) return 8;
    input(WM_LBUTTONDOWN,grab);
    RemoveWindowSubclass(host,interrupt,1);
    input(WM_MOUSEMOVE,extent);
    const int stale=pos();
    std::printf("afterCancel=%d captured=%d\n",stale,GetCapture()==bar);
    ok &= !stale && GetCapture()!=bar;
    input(WM_CANCELMODE,0);
    seek(0);
    for (int mode=0;mode<4;++mode) {
        input(WM_LBUTTONDOWN,grab);
        if (GetCapture()!=bar) return 12;
        if (mode==0) SetCapture(host);
        if (mode==1) EnableWindow(list,FALSE);
        if (mode==2) ShowWindow(list,SW_HIDE);
        if (mode==3) {
            if (vertical) ListView_SetItemCountEx(list,0,0);
            else ListView_SetColumnWidth(list,0,100);
            UpdateWindow(list);
        }
        const bool released=GetCapture()!=bar;
        input(WM_MOUSEMOVE,extent);
        input(WM_LBUTTONUP,0);
        const bool unchanged=pos()==0;
        std::printf("mode=%d released=%d unchanged=%d\n",mode,released,unchanged);
        ok &= released && unchanged;
        if (mode==0) {
            if (GetCapture()!=host) return 13;
            ReleaseCapture();
        }
        if (mode==1) EnableWindow(list,TRUE);
        if (mode==2) ShowWindow(list,SW_SHOWNA);
        seek(0);
    }
    return ok?0:9;
}
static int standalone() {
    ui::Context core;
    const auto instance=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        40,40,400,320,nullptr,nullptr,instance,nullptr);
    struct Cleanup { HWND w; ~Cleanup(){if(w) DestroyWindow(w);} } cleanup{host};
    if (!host || !core.update_resources(GetDpiForWindow(host),ui::Theme::light)) return 14;
    ui::VerticalScrollbar surface(host,core,L"썸네일 스크롤");
    const RECT viewport{5,5,385,285};
    const auto content=surface.content(viewport);
    surface.layout(viewport,0,0);
    if (content.right!=viewport.right-core.px(12) || FindWindowExW(host,nullptr,WC_SCROLLBARW,nullptr)) return 15;
    surface.layout(viewport,199501,0);
    const auto bar=FindWindowExW(host,nullptr,WC_SCROLLBARW,L"썸네일 스크롤");
    if (!bar) return 16;
    RECT bounds{};
    GetWindowRect(bar,&bounds);
    MapWindowPoints(nullptr,host,reinterpret_cast<POINT*>(&bounds),2);
    if (bounds.right!=viewport.right || bounds.left!=content.right || surface.content(viewport).right!=content.right ||
        bounds.top!=viewport.top || bounds.bottom!=viewport.bottom ||
        surface.destination(bar,SB_PAGEDOWN,10)!=280 || surface.destination(bar,SB_LINEDOWN,10)!=10 ||
        surface.destination(bar,SB_BOTTOM,10)!=199501 || surface.destination(host,SB_TOP,10)) return 20;
    const SUBCLASSPROC track=[](HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data)->LRESULT{
        if (m==WM_VSCROLL) {
            auto& control=*reinterpret_cast<ui::VerticalScrollbar*>(data);
            if (const auto next=control.destination(reinterpret_cast<HWND>(b),LOWORD(a),10))
                control.set_position(*next);
            return 0;
        }
        return DefSubclassProc(w,m,a,b);
    };
    if (!SetWindowSubclass(host,track,1,reinterpret_cast<DWORD_PTR>(&surface))) return 21;
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto grab=MAKELPARAM(5,core.px(10));
    for (int mode=0;mode<4;++mode) {
        surface.layout(viewport,199501,0);
        RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
        SendMessageW(bar,WM_LBUTTONDOWN,MK_LBUTTON,grab);
        if (GetCapture()!=bar) return 17;
        if (mode==1) EnableWindow(bar,FALSE);
        if (mode==2) surface.hide();
        if (mode==3) surface.layout(viewport,0,0);
        if (mode && GetCapture()==bar) return 18;
        SendMessageW(bar,WM_LBUTTONUP,0,MAKELPARAM(5,300));
        const int value=GetScrollPos(bar,SB_CTL);
        std::printf("standalone mode=%d pos=%d\n",mode,value);
        if (GetCapture()==bar || value!=(mode?0:199501)) return 19;
        EnableWindow(bar,TRUE);
    }
    RemoveWindowSubclass(host,track,1);
    if (core.high_contrast()) return 0;
    if (!LoadLibraryW(L"Msftedit.dll")) return 23;
    for (const auto cls:{WC_EDITW,MSFTEDIT_CLASS}) {
        const auto edit=CreateWindowW(cls,L"",WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,
            0,0,300,120,host,nullptr,instance,nullptr);
        if (!edit || !ui::style_scrollbars(core,edit)) return 24;
        for (int margin:{4,30,4}) {
            SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(6,margin));
            for (UINT dpi:{96u,144u,96u}) {
                if (!core.update_resources(dpi,ui::Theme::dark) || !ui::style_scrollbars(core,edit)) return 25;
                const auto value=SendMessageW(edit,EM_GETMARGINS,0,0);
                if (LOWORD(value)!=6 || HIWORD(value)!=std::max(margin,core.px(12))) {
                    std::printf("margin %ls style=%lx dpi=%u got=%u,%u\n",cls,GetWindowLongW(edit,GWL_STYLE),dpi,LOWORD(value),HIWORD(value));
                    return 26;
                }
            }
        }
        DestroyWindow(edit);
    }
    return 0;
}

int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES};
    if(argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&init)) return 10;
    int a=run(true),b=run(false),c=standalone();
    return a?a:b?b:c;
}
