#include "Fw3Ui.hpp"
#include <objidl.h>
#include "tools.hpp"
#include "resource.h"
#include <algorithm>
#include <cmath>
#include <windowsx.h>
#include <gdiplus.h>

namespace fw3::design {
namespace {
struct Editor {
    ui::DialogAppearance appearance;
    Shape& shape;
    Curves paths;
    size_t row{},index{};
    int drag=-1,part=0;
    std::wstring last;
    Point focus() {return part==1?current().out:part==2?next().in:current().p;}
    void announce(HWND view) {
        const auto p=focus();
        wchar_t text[240]{};
        swprintf_s(text,L"윤곽 %zu/%zu   노드 %zu/%zu   %s    X %.3f    Y %.3f DIP",
            row+1,paths.size(),index+1,paths[row].size(),part==1?L"시작 제어점":part==2?L"끝 제어점":L"꼭지점",p.x,p.y);
        if (last==text) return;
        last=text;
        SetDlgItemTextW(GetParent(view),680,text);
        SetWindowTextW(view,text);
        NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,view,OBJID_CLIENT,CHILDID_SELF);
    }
    bool changed{};
    double scale{};
    Point offset{};
    auto& current() {return paths[row][index];}
    auto& next() {return paths[row][(index+1)%paths[row].size()];}
    void fit(HWND view) {
        RECT r{};
        GetClientRect(view,&r);
        auto b=bounds(shape);
        for (auto& path:paths) for (auto& k:path) for (auto p:{k.p,k.in,k.out}) {
            b.left=std::min(b.left,p.x); b.right=std::max(b.right,p.x);
            b.top=std::min(b.top,p.y); b.bottom=std::max(b.bottom,p.y);
        }
        scale=.78*std::min(r.right/(b.right-b.left),r.bottom/(b.bottom-b.top));
        offset={(r.right-scale*(b.right+b.left))/2,(r.bottom-scale*(b.bottom+b.top))/2};
    }
    Gdiplus::PointF pixel(Point p) const {
        return {static_cast<float>(offset.x+p.x*scale),static_cast<float>(offset.y+p.y*scale)};
    }
    void paint(const DRAWITEMSTRUCT& item) {
        using namespace Gdiplus;
        auto& ctx=appearance.core;
        const auto& colors=ctx.colors();
        ui::fill(item.hDC,item.rcItem,colors.surface);
        if (!scale) fit(item.hwndItem);
        Graphics g(item.hDC);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        auto color=[](COLORREF c){return Color(GetRValue(c),GetGValue(c),GetBValue(c));};
        const float r=static_cast<float>(ctx.px(3));
        Pen stroke(color(colors.text),std::max(1.f,r/2)),wire(color(colors.accent));
        SolidBrush normal(color(colors.surface)),hot(color(colors.accent));
        GraphicsPath outline;
        for (auto& path:paths) {
            outline.StartFigure();
            for (size_t i=0;i<path.size();++i) {
                auto& a=path[i]; auto& b=path[(i+1)%path.size()];
                outline.AddBezier(pixel(a.p),pixel(a.out),pixel(b.in),pixel(b.p));
            }
            outline.CloseFigure();
        }
        g.DrawPath(&stroke,&outline);
        auto dot=[&](Point p,bool selected,bool handle=false) {
            const auto xy=pixel(p);
            if (handle) {g.FillEllipse(&hot,xy.X-r,xy.Y-r,2*r,2*r);return;}
            g.FillRectangle(selected?&hot:&normal,xy.X-r,xy.Y-r,2*r,2*r);
            g.DrawRectangle(&wire,xy.X-r,xy.Y-r,2*r,2*r);
        };
        for (auto& path:paths) for (auto& k:path) dot(k.p,false);
        auto& a=current(); auto& b=next();
        if (a.out!=a.p || b.in!=b.p) {
            g.DrawLine(&wire,pixel(a.p),pixel(a.out));g.DrawLine(&wire,pixel(b.p),pixel(b.in));
            dot(a.out,true,true);dot(b.in,true,true);
        }
        dot(a.p,true);
        if (GetFocus()==item.hwndItem) {
            auto q=pixel(focus());
            g.DrawEllipse(&stroke,q.X-2*r,q.Y-2*r,4*r,4*r);
        }
    }
    void down(HWND view,POINT xy) {
        double best=appearance.core.px(7);
        auto hit=[&](Point p) {
            auto q=pixel(p);
            auto d=std::hypot(double(q.X)-xy.x,double(q.Y)-xy.y);
            if (d>=best) return false;
            best=d; return true;
        };
        drag=-1;
        if (current().out!=current().p && hit(current().out)) drag=1;
        if (next().in!=next().p && hit(next().in)) drag=2;
        for (size_t i=0;i<paths.size();++i) for (size_t j=0;j<paths[i].size();++j)
            if (hit(paths[i][j].p)) {row=i;index=j;drag=0;}
        if (drag>=0) {part=drag;SetCapture(view);}
    }
    void move(Point p) {
        auto& a=current();
        if (part==1) a.out=p;
        else if (part==2) next().in=p;
        else {
            for (auto h:{&a.out,&a.in}) {h->x+=p.x-a.p.x;h->y+=p.y-a.p.y;}
            a.p=p;
        }
        changed=true;
    }
};

LRESULT CALLBACK pointer(HWND view,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto& e=*reinterpret_cast<Editor*>(data);
    POINT xy{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    switch (msg) {
    case WM_LBUTTONDOWN: SetFocus(view); e.down(view,xy);break;
    case WM_MOUSEMOVE:
        if (e.drag<0 || GetCapture()!=view) return DefSubclassProc(view,msg,wp,lp);
        e.move({(xy.x-e.offset.x)/e.scale,(xy.y-e.offset.y)/e.scale});break;
    case WM_LBUTTONUP: if (GetCapture()==view) ReleaseCapture();return 0;
    case WM_CAPTURECHANGED: e.drag=-1;return 0;
    case WM_MOUSEWHEEL: {
        ScreenToClient(view,&xy);
        const double ratio=GET_WHEEL_DELTA_WPARAM(wp)>0?1.25:.8;
        if (e.scale*ratio<.00001 || e.scale*ratio>1e5) return 0;
        e.scale*=ratio;
        e.offset={xy.x+(e.offset.x-xy.x)*ratio,xy.y+(e.offset.y-xy.y)*ratio};
        break;
    }
    case WM_GETDLGCODE: return DLGC_WANTARROWS|DLGC_WANTCHARS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(view,nullptr,FALSE);
        return DefSubclassProc(view,msg,wp,lp);
    case WM_KEYDOWN: {
        if (e.drag>=0) return 0;
        const bool ctrl=GetKeyState(VK_CONTROL)<0;
        const auto count=e.paths[e.row].size();
        switch (wp) {
        case VK_DELETE: case VK_INSERT: case '0':
            return SendMessageW(GetParent(view),WM_COMMAND,wp=='0'?IDC_NODE_FIT:wp==VK_INSERT?IDC_NODE_ADD:IDC_NODE_DEL,0);
        case VK_SPACE: e.part=(e.part+1)%3;break;
        case VK_HOME: case VK_END: e.index=wp==VK_HOME?0:count-1;e.part=0;break;
        case VK_PRIOR: case VK_NEXT:
            if (ctrl) {
                e.row=(e.row+(wp==VK_NEXT?1:e.paths.size()-1))%e.paths.size();
                e.index=0;
            } else e.index=(e.index+(wp==VK_NEXT?1:count-1))%count;
            e.part=0;break;
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: {
            const double step=ctrl?.1:GetKeyState(VK_SHIFT)<0?10.:1.;
            auto p=e.focus();
            p.x+=step*((wp==VK_RIGHT)-(wp==VK_LEFT));
            p.y+=step*((wp==VK_DOWN)-(wp==VK_UP));
            e.move(p);break;
        }
        case VK_ADD: case VK_OEM_PLUS: case VK_SUBTRACT: case VK_OEM_MINUS: {
            const auto ratio=(wp==VK_ADD||wp==VK_OEM_PLUS)?1.25:.8;
            if (e.scale*ratio<.00001 || e.scale*ratio>1e5) return 0;
            const auto p=e.focus();
            e.offset.x+=(1-ratio)*e.scale*p.x;
            e.offset.y+=(1-ratio)*e.scale*p.y;
            e.scale*=ratio;break;
        }
        default:return DefSubclassProc(view,msg,wp,lp);
        }
        RECT rect{};GetClientRect(view,&rect);
        const auto q=e.pixel(e.focus());
        if (q.X<8||q.X>rect.right-8||q.Y<8||q.Y>rect.bottom-8) {
            e.offset.x+=rect.right/2.-q.X;e.offset.y+=rect.bottom/2.-q.Y;
        }
        break;
    }
    default:return DefSubclassProc(view,msg,wp,lp);
    }
    e.announce(view);
    InvalidateRect(view,nullptr,FALSE);
    return 0;
}
INT_PTR CALLBACK dialog(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* e=reinterpret_cast<Editor*>(GetWindowLongPtrW(hwnd,DWLP_USER));
    if (msg==WM_INITDIALOG) {
        e=reinterpret_cast<Editor*>(lp);
        SetWindowLongPtrW(hwnd,DWLP_USER,lp);
        e->appearance.apply(hwnd,GetDpiForWindow(hwnd));
        auto view=GetDlgItem(hwnd,IDC_NODE_VIEW);
        SetWindowSubclass(view,pointer,1,lp);
        e->fit(view);
        e->announce(view);
        ui::add_tooltip(view,L"PgUp/PgDn 노드 · Ctrl과 함께 윤곽 · Space 제어점 · 방향키 이동 (Ctrl 0.1, Shift 10 DIP) · Insert 추가 · Delete 삭제 · +/- 확대/축소 · 0 전체 보기");
        ui::add_tooltip(GetDlgItem(hwnd,IDC_NODE_CURVE),L"선택한 노드에서 다음 노드까지의 변을 곡선으로 바꿉니다.");
        SetFocus(view);
        return FALSE;
    }
    if (!e) return FALSE;
    if (msg==WM_DRAWITEM && wp==IDC_NODE_VIEW) {e->paint(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}
    if (msg!=WM_COMMAND) return FALSE;
    const auto id=LOWORD(wp);
    if (id==IDCANCEL || (id==IDOK && !e->changed)) {EndDialog(hwnd,IDCANCEL);return TRUE;}
    if (id==IDOK) {
        if (set_nodes(e->shape,e->paths)) EndDialog(hwnd,IDOK);
        else SetDlgItemTextW(hwnd,IDC_ERROR,L"윤곽이 너무 복잡하거나 크기가 올바르지 않습니다.");
        return TRUE;
    }
    auto view=GetDlgItem(hwnd,IDC_NODE_VIEW);
    SetDlgItemTextW(hwnd,IDC_ERROR,L"");
    if (id==IDC_NODE_FIT) e->fit(view);
    else if (id==IDC_NODE_CURVE) {
        auto& a=e->current(); auto& b=e->next();
        auto dx=(b.p.x-a.p.x)/3,dy=(b.p.y-a.p.y)/3;
        a.out={a.p.x+dx+dy/2,a.p.y+dy-dx/2};
        b.in={b.p.x-dx+dy/2,b.p.y-dy-dx/2};
        e->changed=true;
        e->fit(view);
    } else if (id==IDC_NODE_ADD || id==IDC_NODE_LINE || id==IDC_NODE_DEL) {
        auto args=std::to_wstring(e->row+1)+L" "+std::to_wstring(e->index+1)+
            (id==IDC_NODE_ADD?L" add":id==IDC_NODE_LINE?L" straight":L" del");
        if (!node_edit(e->paths,args)) {SetDlgItemTextW(hwnd,IDC_ERROR,L"윤곽마다 최소 세 노드가 필요합니다.");return TRUE;}
        if (id==IDC_NODE_ADD) ++e->index;
        e->index%=e->paths[e->row].size();
        e->changed=true;
    } else return FALSE;
    if (id!=IDC_NODE_FIT) e->part=0;
    e->announce(view);
    SetFocus(view);
    InvalidateRect(view,nullptr,FALSE);
    return TRUE;
}
}
bool edit_nodes(HWND hwnd,ui::Theme theme,Shape& shape) {
    Editor e{ui::DialogAppearance(theme,IDC_ERROR),shape,nodes(shape)};
    if (e.paths.empty()) return false;
    return DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_NODES),hwnd,dialog,reinterpret_cast<LPARAM>(&e))==IDOK;
}
}
