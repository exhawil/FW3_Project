#include "Fw3Ui.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cwchar>
#include <vector>
#include <oleacc.h>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")

namespace ui=fw3::ui;
struct Probe {
    unsigned paints{}, sync{},area{},fills{};
    bool inside{};
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
        auto& p=*reinterpret_cast<Probe*>(data);
        if(msg==PBM_GETSTATE) ++p.fills;
        if(msg==WM_PAINT) {
            RECT r{};
            if(GetUpdateRect(w,&r,FALSE)) {
                ++p.paints;
                p.sync+=p.inside;
                p.area+=(r.right-r.left)*(r.bottom-r.top);
            }
        }
        return DefSubclassProc(w,msg,wp,lp);
    }
};

static bool accessible(HWND w) {
    IAccessible* acc{};
    if(FAILED(AccessibleObjectFromWindow(w,static_cast<DWORD>(OBJID_CLIENT),
        IID_IAccessible,reinterpret_cast<void**>(&acc)))) return false;
    VARIANT self{},role{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{},value{};
    const auto n=acc->get_accName(self,&name), v=acc->get_accValue(self,&value);
    const bool ok=SUCCEEDED(acc->get_accRole(self,&role)) && role.vt==VT_I4 &&
        role.lVal==ROLE_SYSTEM_PROGRESSBAR && SUCCEEDED(n) &&
        name && !std::wcscmp(name,L"파일 전송") && SUCCEEDED(v) &&
        value && std::wcsstr(value,L"50");
    std::printf("role=%ld name=%u value=%u ok=%d\n",role.lVal,SysStringLen(name),SysStringLen(value),ok);
    SysFreeString(name);
    SysFreeString(value);
    VariantClear(&role);
    acc->Release();
    return ok;
}

static int run(UINT dpi,bool compact) {
    ui::Context core;
    if(!core.update_resources(dpi,dpi==96?ui::Theme::light:ui::Theme::dark)) return 1;
    const auto inst=GetModuleHandleW(nullptr);
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,core.px(280),core.px(80),nullptr,nullptr,inst,nullptr);
    if(!host) return 2;
    Probe probe;
    struct Cleanup { HWND w; ~Cleanup(){DestroyWindow(w);} } cleanup{host};
    HWND w=CreateWindowExW(0,PROGRESS_CLASSW,L"파일 전송",WS_CHILD|WS_VISIBLE|(compact?PBS_SMOOTH:0),
        10,10,core.px(200),core.px(10),host,nullptr,inst,nullptr);
    if(!w) return 3;
    ui::style_progress(core,w,L"파일 전송");
    SetWindowSubclass(w,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&probe));
    SendMessageW(w,PBM_SETRANGE32,0,1000);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    RECT r{};
    GetClientRect(w,&r);
    HDC screen=GetDC(w),mem=CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32};
    void* bits{};
    HBITMAP dib=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!mem || !dib || !SelectObject(mem,dib)) return 4;
    const auto snapshot=[&](bool live) {
        PatBlt(mem,0,0,r.right,r.bottom,BLACKNESS);
        if(live) BitBlt(mem,0,0,r.right,r.bottom,screen,0,0,SRCCOPY);
        else SendMessageW(w,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(mem),PRF_CLIENT);
        GdiFlush();
        const auto data=static_cast<DWORD*>(bits);
        std::vector<DWORD> result(data,data+r.right*r.bottom);
        for(auto& pixel:result) pixel&=0xffffff;
        return result;
    };
    bool valid=true;
    for(int step:{1,13}) {
        SendMessageW(w,PBM_SETPOS,0,0);
        UpdateWindow(w);
        probe={};
        unsigned errors=0,draws=0;
        ULONG64 cost{};
        int previous=0;
        for(int i=1;i<=200;++i) {
            const int pos=i*step%1001;
            ULONG64 start{},end{};
            QueryThreadCycleTime(GetCurrentThread(),&start);
            probe.fills=0;
            probe.inside=true;
            const auto old=SendMessageW(w,PBM_SETPOS,pos,0);
            probe.inside=false;
            UpdateWindow(w);
            GdiFlush();
            QueryThreadCycleTime(GetCurrentThread(),&end);
            cost+=end-start;
            draws+=probe.fills;
            if(old!=previous || SendMessageW(w,PBM_GETPOS,0,0)!=pos) return 5;
            previous=pos;
            if(i%7==0) {
                const auto live=snapshot(true),full=snapshot(false);
                if(live!=full && ++errors==1) {
                    int n=0;
                    for(int k=0;k<int(live.size());++k) if(live[k]!=full[k] && ++n<=4)
                        std::printf("i=%d x=%ld y=%ld rgb=%lx/%lx ",i,k%r.right,k/r.right,live[k],full[k]);
                    std::printf("n=%d\n",n);
                }
            }
        }
        std::printf("dpi=%u compact=%d step=%d paints=%u sync=%u area=%u errors=%u fills=%u cycles=%llu\n",
            dpi,compact,step,probe.paints,probe.sync,probe.area,errors,draws,cost/200);
        valid &= errors==0;
        if(step==1) valid &= draws==unsigned(r.right/5);
    }
    SendMessageW(w,PBM_SETPOS,500,0);
    UpdateWindow(w);
    valid &= accessible(w);
    for(int state:{PBST_ERROR,PBST_PAUSED,PBST_NORMAL}) {
        SendMessageW(w,PBM_SETSTATE,state,0);
        UpdateWindow(w);
        valid &= snapshot(true)==snapshot(false);
    }
    for(int pos:{1000,990,505,17,12,5,1,0,250,499,500,501,700}) {
        SendMessageW(w,PBM_SETPOS,pos,0);
        UpdateWindow(w);
        if(snapshot(true)!=snapshot(false)) return 8;
    }
    SendMessageW(w,PBM_SETRANGE32,10,210);
    SendMessageW(w,PBM_SETPOS,50,0);
    SendMessageW(w,PBM_SETSTEP,30,0);
    if(SendMessageW(w,PBM_STEPIT,0,0)!=50 || SendMessageW(w,PBM_DELTAPOS,30,0)!=80) return 9;
    UpdateWindow(w);
    if(!accessible(w) || snapshot(true)!=snapshot(false)) return 10;
    RECT damage{0,0,core.px(16),r.bottom};
    PatBlt(screen,0,0,damage.right,damage.bottom,BLACKNESS);
    InvalidateRect(w,&damage,FALSE);
    SendMessageW(w,PBM_SETPOS,111,0);
    UpdateWindow(w);
    if(snapshot(true)!=snapshot(false)) return 11;
    const auto style=GetWindowLongPtrW(w,GWL_STYLE);
    SetWindowLongPtrW(w,GWL_STYLE,style|PBS_MARQUEE);
    SendMessageW(w,PBM_SETMARQUEE,TRUE,20);
    RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    const auto before=snapshot(true);
    bool advanced=false;
    const auto limit=GetTickCount64()+800;
    while(GetTickCount64()<limit && !advanced) {
        MSG tick{};
        if(PeekMessageW(&tick,w,WM_TIMER,WM_TIMER,PM_REMOVE)) {
            DispatchMessageW(&tick);
            UpdateWindow(w);
            advanced=before!=snapshot(true);
        } else Sleep(5);
    }
    SendMessageW(w,PBM_SETMARQUEE,FALSE,0);
    SetWindowLongPtrW(w,GWL_STYLE,style);
    SendMessageW(w,PBM_SETPOS,130,0);
    UpdateWindow(w);
    std::printf("marquee=%d restored=%d\n",advanced,snapshot(true)==snapshot(false));
    if(!advanced || snapshot(true)!=snapshot(false)) return 12;
    DeleteDC(mem);
    DeleteObject(dib);
    ReleaseDC(w,screen);
    return valid?0:6;
}

int wmain() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_PROGRESS_CLASS};
    if(!InitCommonControlsEx(&controls) || FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 7;
    int result=0;
    for(UINT dpi:{96u,144u}) for(bool compact:{true,false})
        result=std::max(result,run(dpi,compact));
    CoUninitialize();
    return result;
}
