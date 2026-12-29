#include "Fw3ColorPicker.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cwchar>

static unsigned tipPixels(HWND w) {
    RECT r{};
    if(!IsWindowVisible(w) || !GetClientRect(w,&r) || IsRectEmpty(&r)) return 0;
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32};
    HDC dc=CreateCompatibleDC(nullptr);
    void* data{};
    HBITMAP dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    unsigned hash=0;
    if(dc && dib && SelectObject(dc,dib)) {
        PatBlt(dc,0,0,r.right,r.bottom,BLACKNESS);
        SendMessageW(w,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
        GdiFlush();
        hash=2166136261u;
        const auto pixels=static_cast<DWORD*>(data);
        bool varied=false;
        for(int i=0;i<r.right*r.bottom;++i) {
            varied |= ((pixels[i]^pixels[0])&0xffffff)!=0;
            hash=(hash^(pixels[i]&0xffffff))*16777619u;
        }
        if(!varied) hash=0;
    }
    if(dc) DeleteDC(dc);
    if(dib) DeleteObject(dib);
    return hash;
}

namespace ui=fw3::ui;
struct Probe {
    inline static HWND tooltip{};
    unsigned paints{},sets{},scrolls{},changes{},ends{};
    unsigned positions{};
    ULONG64 textCycles{},moveCycles{},scrollCycles{},flushCycles{},totalCycles{};
    bool redirect{};
    static BOOL CALLBACK observeTip(HWND w,LPARAM lp) {
        wchar_t name[64]{};
        GetClassNameW(w,name,64);
        if(!std::wcscmp(name,TOOLTIPS_CLASSW) && IsWindowVisible(w)) {
            tooltip=w;
            SetWindowSubclass(w,proc,3,static_cast<DWORD_PTR>(lp));
        }
        return TRUE;
    }
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
        auto& p=*reinterpret_cast<Probe*>(ref);
        if(id==3 && msg==TTM_TRACKPOSITION) ++p.positions;
        if(id==1 && msg==WM_PAINT) ++p.paints;
        if(msg==TBM_SETPOS && id==1) ++p.sets;
        if(msg==WM_HSCROLL || msg==WM_VSCROLL) ++p.scrolls;
        if(msg==ui::color_picker_drag_end) ++p.ends;
        if(msg==ui::color_picker_changed) {
            ++p.changes;
            if(p.redirect) SetCapture(w);
        }
        ULONG64* cost=nullptr;
        if(id==3 && (msg==TTM_UPDATETIPTEXTW || msg==TTM_SETTOOLINFOW)) cost=&p.textCycles;
        if(id==3 && msg==TTM_TRACKPOSITION) cost=&p.moveCycles;
        if(msg==WM_HSCROLL || msg==WM_VSCROLL) cost=&p.scrollCycles;
        if(!cost) return DefSubclassProc(w,msg,wp,lp);
        ULONG64 start{},end{};
        QueryThreadCycleTime(GetCurrentThread(),&start);
        const auto result=DefSubclassProc(w,msg,wp,lp);
        QueryThreadCycleTime(GetCurrentThread(),&end);
        *cost+=end-start;
        return result;
    }
};

static int run(UINT dpi) {
    ui::Context ui;
    if(!ui.update_resources(dpi,dpi==96?ui::Theme::light:ui::Theme::dark)) return 1;
    const int side=ui.px(340);
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,side,side,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Probe p;
    ui::ColorPicker picker;
    if(!host || !picker.create(host,host,ui,100,L"Primary",L"Secondary")) return 2;
    picker.place({0,0,side,side});
    picker.set_color(0xffff0000);
    HWND w=picker.window(),hue=GetDlgItem(w,11),alpha=GetDlgItem(w,12);
    for(HWND child:{host,w,hue,alpha})
        if(!SetWindowSubclass(child,Probe::proc,child==hue||child==alpha?1:2,reinterpret_cast<DWORD_PTR>(&p))) return 3;
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto flush=[&] {
        RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);
        GdiFlush();
    };
    flush();
    bool valid=true;
    for(HWND control:{hue,alpha}) {
        const bool vertical=control==alpha;
        if(vertical) SendMessageW(GetDlgItem(w,16),BM_CLICK,0,0);
        if(!IsWindowVisible(control)) return 4;
        RECT track{};
        if(vertical) {
            GetClientRect(control,&track);
            track.top=ui.px(9);
            track.bottom-=track.top;
        } else SendMessageW(hue,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&track));
        const auto point=[&](int i) {
            return vertical?MAKELPARAM(track.right/2,track.top+MulDiv(i,track.bottom-track.top-1,60)):
                MAKELPARAM(track.left+MulDiv(i,track.right-track.left-1,60),ui.px(12));
        };
        SendMessageW(control,WM_LBUTTONDOWN,MK_LBUTTON,point(0));
        if(GetCapture()!=control) return 5;
        Probe::tooltip=nullptr;
        flush();
        EnumThreadWindows(GetCurrentThreadId(),Probe::observeTip,reinterpret_cast<LPARAM>(&p));
        if(!Probe::tooltip) return 12;
        for(int repeats:{1,4}) {
            std::array<ULONG64,60> cycles{};
            unsigned pixels=0;
            p={};
            for(int i=0;i<60;++i) {
                ULONG64 start{},end{};
                QueryThreadCycleTime(GetCurrentThread(),&start);
                for(int j=0;j<repeats;++j) {
                    SendMessageW(control,WM_MOUSEMOVE,MK_LBUTTON,point(repeats==1?i+1:59-i));
                    ULONG64 a{},b{};
                    QueryThreadCycleTime(GetCurrentThread(),&a);
                    flush();
                    QueryThreadCycleTime(GetCurrentThread(),&b);
                    p.flushCycles+=b-a;
                }
                QueryThreadCycleTime(GetCurrentThread(),&end);
                cycles[i]=end-start;
                p.totalCycles+=cycles[i];
                const int pos=int(SendMessageW(control,TBM_GETPOS,0,0));
                wchar_t expected[24]{},actual[64]{};
                swprintf_s(expected,vertical?L"%d":L"%d°",vertical?255-pos:pos);
                GetWindowTextW(Probe::tooltip,actual,64);
                if(i==0 || i==1 || i==16 || i==17 || i==59) {
                    const auto hash=tipPixels(Probe::tooltip);
                    if(!hash) return 11;
                    pixels=pixels*31+hash;
                }
                if(std::wcscmp(expected,actual)) {
                    std::printf("mismatch i=%d pos=%d length=%zu first=%d\n",i,pos,std::wcslen(actual),int(*actual));
                    return 10;
                }
            }
            std::sort(cycles.begin(),cycles.end());
            std::printf("dpi=%u vertical=%d repeats=%d sets=%u scrolls=%u paints=%u changes=%u positions=%u cycles=%llu/%llu\n",
                dpi,vertical,repeats,p.sets,p.scrolls,p.paints,p.changes,p.positions,cycles[30],cycles[56]);
            std::printf("avg pixels=%08x text=%llu move=%llu scroll=%llu flush=%llu total=%llu\n",
                pixels,p.textCycles/60,p.moveCycles/60,p.scrollCycles/60,p.flushCycles/60,p.totalCycles/60);
            valid &= !p.textCycles && p.positions==60 && p.paints==60 && p.sets==60 && p.scrolls==60 && p.changes==60 && p.ends==0;
            if(SendMessageW(control,TBM_GETPOS,0,0)!=(repeats==4?0:vertical?255:359)) return 6;
        }
        p={};
        ULONG64 a{},b{};
        QueryThreadCycleTime(GetCurrentThread(),&a);
        for(int i=0;i<300;++i) SendMessageW(control,WM_MOUSEMOVE,MK_LBUTTON,point(0));
        QueryThreadCycleTime(GetCurrentThread(),&b);
        std::printf("duplicates dpi=%u vertical=%d sets=%u positions=%u cycles=%llu\n",dpi,vertical,p.sets,p.positions,(b-a)/300);
        valid &= !p.changes && !p.ends && !p.sets && !p.positions;
        SendMessageW(control,WM_MOUSEMOVE,MK_LBUTTON,point(0)+(vertical?1:65536));
        valid &= p.positions==1 && !p.changes && !p.sets;
        p.redirect=true;
        SendMessageW(control,WM_LBUTTONUP,0,point(30));
        std::printf("slider=%d capture_retained=%d ends=%u\n",vertical,GetCapture()==host,p.ends);
        valid &= GetCapture()==host && p.ends==1;
        if(GetCapture()==host) ReleaseCapture();
        p={};
        SendMessageW(control,WM_LBUTTONDOWN,MK_LBUTTON,point(15));
        SendMessageW(control,WM_CANCELMODE,0,0);
        valid &= !GetCapture() && p.ends==1;
        if(GetCapture()) ReleaseCapture();
    }
    p={};
    SendMessageW(w,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(ui.px(50),ui.px(80)));
    if(GetCapture()!=w) return 7;
    p.redirect=true;
    SendMessageW(w,WM_RBUTTONUP,0,MAKELPARAM(ui.px(200),ui.px(120)));
    std::printf("square capture_retained=%d ends=%u\n",GetCapture()==host,p.ends);
    valid &= GetCapture()==host && p.ends==1;
    if(GetCapture()) ReleaseCapture();
    p={};
    SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(ui.px(50),ui.px(80)));
    SetFocus(hue);
    valid &= !GetCapture() && p.ends==1;
    const auto before=picker.color();
    SendMessageW(w,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(ui.px(201),ui.px(121)));
    valid &= picker.color()==before;
    DestroyWindow(host);
    return valid?0:8;
}

int wmain() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES};
    if(!InitCommonControlsEx(&controls)) return 9;
    const int a=run(96),b=run(144);
    return a?a:b;
}
