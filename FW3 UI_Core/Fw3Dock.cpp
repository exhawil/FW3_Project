#include "Fw3Dock.hpp"
#include <windowsx.h>
#include <algorithm>
#include <cstdlib>
#include <cwchar>

namespace fw3::ui {
namespace {
constexpr wchar_t paneClass[]=L"FW3.Core.DockPane";
constexpr wchar_t floatClass[]=L"FW3.Core.FloatingPane";
constexpr int menuId=1,closeId=2,collapseId=3;

bool register_window(const wchar_t* name,WNDPROC proc) {
    WNDCLASSW cls{};
    cls.style=CS_DBLCLKS;
    cls.lpszClassName=name;
    cls.lpfnWndProc=proc;
    cls.hInstance=GetModuleHandleW(nullptr);
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    return RegisterClassW(&cls) || GetLastError()==ERROR_CLASS_ALREADY_EXISTS;
}

RECT screen_client(HWND hwnd) {
    RECT r{};
    GetClientRect(hwnd,&r);
    MapWindowPoints(hwnd,nullptr,reinterpret_cast<POINT*>(&r),2);
    return r;
}
}

DockPane::~DockPane() {
    if(window_) DestroyWindow(window_);
    if(floating_) DestroyWindow(floating_);
}

bool DockPane::create(HWND owner,int id,const wchar_t* title,SIZE minimum,SIZE preferred,bool canHide) {
    owner_=owner;id_=id;title_=title;minimum_=minimum;preferred_=preferred;canHide_=canHide;
    if(!register_window(paneClass,pane_proc)) return false;
    window_=CreateWindowExW(WS_EX_CONTROLPARENT|WS_EX_COMPOSITED,paneClass,title,WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
        0,0,0,0,owner,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),this);
    if(!window_) return false;
    const auto button=[&](int id,const wchar_t* label,ToolIcon icon,ToolLabel look) {
        const auto result=CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_CLIPSIBLINGS,
            0,0,0,0,window_,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
        // Icon buttons already expose their window text through the shared tooltip.
        (void)style_tool_button(result,ui_,icon,look);
        return result;
    };
    (void)ui_.update_resources(GetDpiForWindow(owner_),theme_);
    menu_=button(menuId,L"패널 도킹 옵션",ToolIcon::dockPanel,ToolLabel::iconMenu);
    if(canHide_) close_=button(closeId,L"패널 숨기기",ToolIcon::close,ToolLabel::iconOnly);
    collapse_=button(collapseId,L"패널 접기 / 펼치기",ToolIcon::collapsePane,ToolLabel::iconOnly);
    return true;
}

void DockPane::notify(UINT message) {
    if(owner_ && IsWindow(owner_)) SendMessageW(owner_,message,WPARAM(id_),0);
}

void DockPane::style(Theme theme) {
    theme_=theme;
    if(!window_) return;
    (void)ui_.update_resources(GetDpiForWindow(window_),theme);
    if(floating_) ui_.apply_window_theme(floating_);
    ui_.set_font(menu_);
    if(close_) ui_.set_font(close_);
    ui_.set_font(collapse_);
    headerWidth_=0; // DPI or dock side can change without a width change.
    size();
    ui_.release_previous_fonts();
    RedrawWindow(window_,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}

bool DockPane::ensure_float() {
    if(floating_) return true;
    if(!register_window(floatClass,float_proc)) return false;
    floating_=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT,floatClass,title_,
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_CLIPCHILDREN,
        0,0,0,0,owner_,nullptr,GetModuleHandleW(nullptr),this);
    return floating_!=nullptr;
}

void DockPane::place_float(const POINT* at) {
    auto desired=placement_.floating;
    const auto reference=at ? MonitorFromPoint(*at,MONITOR_DEFAULTTONEAREST) :
        !IsRectEmpty(&desired) ? MonitorFromRect(&desired,MONITOR_DEFAULTTONULL) : nullptr;
    const auto monitor=reference ? reference : MonitorFromWindow(owner_,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if(!GetMonitorInfoW(monitor,&info)) return;
    const auto work=info.rcWork;
    if(!reference || IsRectEmpty(&desired)) {
        const auto dpi=GetDpiForWindow(owner_);
        const auto width=scale(preferred_.cx,dpi),height=scale(preferred_.cy,dpi);
        const auto parent=screen_client(owner_);
        const auto centerX=(parent.left+parent.right-width)/2;
        const auto centerY=(parent.top+parent.bottom-height)/2;
        desired={centerX,centerY,centerX+width,centerY+height};
    }
    const LONG width=std::clamp(desired.right-desired.left,1L,work.right-work.left);
    const LONG height=std::clamp(collapsed_?LONG(collapsed_height(GetDpiForWindow(floating_))):
        desired.bottom-desired.top,1L,work.bottom-work.top);
    const auto x=std::clamp(at?at->x-width/2:desired.left,work.left,work.right-width);
    const auto y=std::clamp(at?at->y-ui_.px(12):desired.top,work.top,work.bottom-height);
    SetWindowPos(floating_,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
}

void DockPane::apply_visibility() {
    ShowWindow(window_,placement_.visible?SW_SHOWNA:SW_HIDE);
    if(floating_) ShowWindow(floating_,placement_.visible && placement_.side==DockSide::floating?SW_SHOWNA:SW_HIDE);
}

void DockPane::restore(DockPlacement value) {
    if(unsigned(value.side)>unsigned(DockSide::floating) || unsigned(value.returnSide)>unsigned(DockSide::right) ||
       value.visible>1) return;
    placement_.floating=value.floating;
    placement_.returnSide=value.returnSide;
    placement_.visible=canHide_?value.visible:1;
    change_side(value.side);
    if(value.side==DockSide::floating) place_float();
    apply_visibility();
}

void DockPane::set_visible(bool visible) {
    if(!canHide_ && !visible) return;
    if(bool(placement_.visible)==visible) return;
    placement_.visible=visible;
    apply_visibility();
    if(visible && placement_.side==DockSide::floating) SetForegroundWindow(floating_);
    notify(dock_pane_changed);
}

int DockPane::collapsed_height(UINT dpi) const {
    RECT bounds{0,0,0,scale(header,dpi)};
    AdjustWindowRectExForDpi(&bounds,WS_CAPTION|WS_SYSMENU|WS_THICKFRAME,FALSE,WS_EX_TOOLWINDOW,dpi);
    return bounds.bottom-bounds.top;
}

void DockPane::remember_float() {
    RECT bounds{};
    if(!GetWindowRect(floating_,&bounds)) return;
    if(collapsed_) {
        const int expanded=placement_.floating.bottom-placement_.floating.top;
        bounds.bottom=bounds.top+(expanded>0?expanded:scale(preferred_.cy,GetDpiForWindow(floating_)));
    }
    placement_.floating=bounds;
}

void DockPane::set_collapsed(bool collapsed) {
    if(collapsed_==collapsed) return;
    if(placement_.side==DockSide::floating) remember_float();
    collapsed_=collapsed;
    (void)style_tool_button(collapse_,ui_,collapsed_?ToolIcon::expandPane:ToolIcon::collapsePane,ToolLabel::iconOnly);
    if(placement_.side==DockSide::floating) place_float();
    size();
    notify(dock_pane_changed);
}

void DockPane::set_side(DockSide side) { change_side(side); }

void DockPane::change_side(DockSide side,const POINT* at) {
    if(!window_ || placement_.side==side) return;
    if(side==DockSide::floating && !ensure_float()) return;
    const auto target=side==DockSide::floating?floating_:owner_;
    switching_=true;
    ShowWindow(window_,SW_HIDE);
    if(!SetParent(window_,target)) {
        switching_=false;
        apply_visibility();
        return;
    }
    if(placement_.side==DockSide::floating) remember_float();
    if(side!=DockSide::floating) placement_.returnSide=side;
    placement_.side=side;
    if(side==DockSide::floating) {
        if(!at) place_float();
        else place_float(at);
        const auto area=screen_client(floating_);
        ui::place(window_,{0,0,area.right-area.left,area.bottom-area.top});
    }
    switching_=false;
    style(theme_);
    notify(dock_pane_changed);
    apply_visibility();
}

void DockPane::place(RECT area) {
    if(!window_ || placement_.side==DockSide::floating || !placement_.visible) return;
    // A composited pane can move and resize together when the tab strip
    // appears. Copying its old pixels also copies stale child controls.
    const WindowPlacement pane{window_,area};
    place_windows({&pane,1});
}

RECT DockPane::body() const {
    RECT area{};
    GetClientRect(window_,&area);
    area.top=std::min(area.bottom,LONG(ui_.px(header)));
    if(collapsed_) area.bottom=area.top;
    return area;
}

void DockPane::size() {
    if(switching_ || !menu_) return;
    RECT area{};
    // Initial styling precedes the first placement. WM_SIZE will lay out the
    // controls once the pane has a body instead of notifying with negative bounds.
    if (!GetClientRect(window_,&area) || IsRectEmpty(&area)) return;
    // Height-only changes still resize the body. Windows already invalidates
    // exposed pixels, and a composited divider frame owns its complete damage.
    if(headerWidth_!=area.right) {
        headerWidth_=area.right;
        const int button=ui_.px(metrics::toolbarButton), pad=ui_.px(space::xs);
        const int y=(ui_.px(header)-button)/2;
        const bool floating=placement_.side==DockSide::floating;
        const int left=area.right-pad-button;
        const int menuLeft=floating || !close_?left:left-button-pad;
        const int foldLeft=menuLeft-button-pad;
        const WindowPlacement buttons[]{
            {close_,{left,y,left+button,y+button},floating?-1:1},
            {menu_,{menuLeft,y,menuLeft+button,y+button}},
            {collapse_,{foldLeft,y,foldLeft+button,y+button}}
        };
        place_windows(buttons);
        area.bottom=ui_.px(header);
        InvalidateRect(window_,&area,FALSE);
    }
    notify(dock_pane_layout);
}

void DockPane::set_detail(int count) {
    if(count_==count) return;
    count_=count;
    RECT area{};
    GetClientRect(window_,&area);
    area.bottom=ui_.px(header);
    InvalidateRect(window_,&area,FALSE);
}

void DockPane::paint(HDC dc) {
    RECT a{};
    GetClientRect(window_,&a);
    const auto& c=ui_.colors();
    fill(dc,a,c.surface);
    const auto top=ui_.px(header);
    const RECT titleArea{0,0,a.right,top};
    if(!RectVisible(dc,&titleArea)) return;
    paint_toolbar(dc,titleArea,ui_,{});
    const bool floating=placement_.side==DockSide::floating;
    const int controls=floating || !close_?2:3;
    const int gap=ui_.px(space::sm);
    const int left=ui_.px(space::md);
    int textRight=a.right-controls*(ui_.px(metrics::toolbarButton)+ui_.px(space::xs))-gap;
    if(count_ && textRight>left) {
        wchar_t text[16]{};
        swprintf_s(text,L"%d",count_);
        const auto old=SelectObject(dc,ui_.font(Type::caption));
        SIZE extent{};
        GetTextExtentPoint32W(dc,text,int(wcslen(text)),&extent);
        SelectObject(dc,old);
        if(extent.cx<=textRight-left) {
            const int countLeft=textRight-extent.cx;
            ui_.text(dc,{countLeft,0,textRight,top},text,Type::caption,c.muted,
                DT_SINGLELINE|DT_VCENTER|DT_RIGHT|DT_NOPREFIX);
            textRight=countLeft-gap;
        }
    }
    if(!floating && textRight>left) {
        ui_.text(dc,{left,0,textRight,top},title_,Type::strong,c.text,
            DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    }
}

void DockPane::show_menu(POINT point,HWND trigger) {
    const auto menu=CreatePopupMenu();
    if(!menu) return;
    AppendMenuW(menu,MF_STRING|(placement_.side==DockSide::left?MF_CHECKED:0),1,L"왼쪽에 도킹");
    AppendMenuW(menu,MF_STRING|(placement_.side==DockSide::right?MF_CHECKED:0),2,L"오른쪽에 도킹");
    AppendMenuW(menu,MF_STRING|(placement_.side==DockSide::floating?MF_CHECKED:0),3,L"분리");
    const auto choice=track_popup_menu(ui_,menu,TPM_RETURNCMD|TPM_NONOTIFY,point.x,point.y,window_,
        {{1,ToolIcon::dockPanel},{2,ToolIcon::dockPanel},{3,ToolIcon::explorer}},trigger);
    DestroyMenu(menu);
    if(choice>=1 && choice<=3) change_side(DockSide(choice-1));
}

void DockPane::drop() {
    if(placement_.side!=DockSide::floating) return;
    POINT point{};
    GetCursorPos(&point);
    const auto bounds=screen_client(owner_);
    if(moving_ && PtInRect(&bounds,point) && point.y>=bounds.top+ui_.px(metrics::toolbarRow)) {
        const int edge=scale(68,GetDpiForWindow(owner_));
        if(point.x<bounds.left+edge) {change_side(DockSide::left);return;}
        if(point.x>=bounds.right-edge) {change_side(DockSide::right);return;}
    }
    remember_float();
    notify(dock_pane_changed);
}

LRESULT DockPane::pane_message(UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_SIZE: size();return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        paint(BeginPaint(window_,&ps));
        EndPaint(window_,&ps);
        return 0;
    }
    case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(wp));return 0;
    case WM_ERASEBKGND: return 1;
    case WM_DPICHANGED_AFTERPARENT: if(!switching_) style(theme_);return 0;
    case WM_CTLCOLORLISTBOX: {
        const auto dc=reinterpret_cast<HDC>(wp);
        SetTextColor(dc,ui_.colors().text);
        SetBkColor(dc,ui_.colors().surface);
        return reinterpret_cast<LRESULT>(ui_.surface_brush());
    }
    case WM_COMMAND:
        if(menu_ && reinterpret_cast<HWND>(lp)==menu_) {
            RECT a{};GetWindowRect(menu_,&a);show_menu({a.left,a.bottom},menu_);return 0;
        }
        if(close_ && reinterpret_cast<HWND>(lp)==close_) {set_visible(false);return 0;}
        if(collapse_ && reinterpret_cast<HWND>(lp)==collapse_) {set_collapsed(!collapsed_);return 0;}
        [[fallthrough]];
    case WM_DRAWITEM:case WM_MEASUREITEM:case WM_NOTIFY:
        return SendMessageW(owner_,msg,wp,lp);
    case WM_LBUTTONDBLCLK:
        if(GET_Y_LPARAM(lp)<ui_.px(header)) {
            change_side(placement_.side==DockSide::floating?placement_.returnSide:DockSide::floating);
            return 0;
        }
        break;
    case WM_LBUTTONDOWN:
        if(GET_Y_LPARAM(lp)<ui_.px(header) && placement_.side!=DockSide::floating) {
            drag_={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            dragging_=true;SetCapture(window_);return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if(dragging_ && (wp&MK_LBUTTON) && (std::abs(GET_X_LPARAM(lp)-drag_.x)>GetSystemMetrics(SM_CXDRAG) ||
            std::abs(GET_Y_LPARAM(lp)-drag_.y)>GetSystemMetrics(SM_CYDRAG))) {
            POINT point{};GetCursorPos(&point);
            dragging_=false;ReleaseCapture();
            change_side(DockSide::floating,&point);
            if(placement_.side==DockSide::floating) {
                SetForegroundWindow(floating_);
                SendMessageW(floating_,WM_NCLBUTTONDOWN,HTCAPTION,MAKELPARAM(point.x,point.y));
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if(dragging_) {dragging_=false;ReleaseCapture();}
        return 0;
    case WM_CAPTURECHANGED:dragging_=false;return 0;
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(point.x==-1 && point.y==-1) {
            RECT area{};GetWindowRect(menu_,&area);point={area.left,area.bottom};
        }
        show_menu(point);return 0;
    }
    }
    return DefWindowProcW(window_,msg,wp,lp);
}

LRESULT DockPane::float_message(UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_SIZE:
        if(window_ && GetParent(window_)==floating_) {
            RECT r{};GetClientRect(floating_,&r);ui::place(window_,r);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        const auto dpi=GetDpiForWindow(floating_);
        auto& limits=*reinterpret_cast<MINMAXINFO*>(lp);
        limits.ptMinTrackSize={scale(minimum_.cx,dpi),collapsed_?collapsed_height(dpi):scale(minimum_.cy,dpi)};
        if(collapsed_) limits.ptMaxTrackSize.y=limits.ptMinTrackSize.y;
        return 0;
    }
    case WM_DPICHANGED:
        apply_dpi_rect(floating_,*reinterpret_cast<const RECT*>(lp));style(theme_);return 0;
    case WM_ENTERSIZEMOVE:moving_=false;return 0;
    case WM_MOVING:moving_=true;return TRUE;
    case WM_EXITSIZEMOVE:drop();moving_=false;return 0;
    case WM_NCLBUTTONDBLCLK:
        if(wp==HTCAPTION){change_side(placement_.returnSide);return 0;}
        break;
    case WM_CLOSE:
        if(canHide_) set_visible(false);else change_side(placement_.returnSide);
        return 0;
    }
    return DefWindowProcW(floating_,msg,wp,lp);
}

LRESULT CALLBACK DockPane::pane_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* self=reinterpret_cast<DockPane*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        self=static_cast<DockPane*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if(!self) return DefWindowProcW(hwnd,msg,wp,lp);
    const auto result=self->pane_message(msg,wp,lp);
    if(msg==WM_NCDESTROY) self->window_=nullptr;
    return result;
}

LRESULT CALLBACK DockPane::float_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* self=reinterpret_cast<DockPane*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        self=static_cast<DockPane*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        self->floating_=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if(!self) return DefWindowProcW(hwnd,msg,wp,lp);
    const auto result=self->float_message(msg,wp,lp);
    if(msg==WM_NCDESTROY) self->floating_=nullptr;
    return result;
}
}
