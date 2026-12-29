#include "Fw3MediaToolbar.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cwchar>
#include <vector>

namespace ui=fw3::ui;
struct Probe {
    ui::MediaToolbar bar;
    HWND tip{};
    unsigned width{},ends{},tracks{},lines{};
    unsigned text{},moves{},draws{},commands{};
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) {
        auto& p=*reinterpret_cast<Probe*>(ref);
        if(id==3 && msg==WM_PAINT) {
            RECT dirty{};
            if(GetUpdateRect(w,&dirty,FALSE)) p.width+=dirty.right-dirty.left;
        } else if(id==2) {
            if(msg==TTM_UPDATETIPTEXTW) ++p.text;
            if(msg==TTM_TRACKPOSITION) ++p.moves;
        } else if(id==1) {
            if(msg==WM_HSCROLL && reinterpret_cast<HWND>(lp)==p.bar.controls().timeline) {
                if(LOWORD(wp)==TB_ENDTRACK) ++p.ends;
                if(LOWORD(wp)==TB_THUMBTRACK) ++p.tracks;
                if(LOWORD(wp)==TB_LINEDOWN) ++p.lines;
            }
            if(msg==WM_NOTIFY && lp) {
                const auto& hdr=*reinterpret_cast<NMHDR*>(lp);
                if(hdr.code==NM_CUSTOMDRAW && hdr.hwndFrom==p.bar.controls().timeline) ++p.draws;
                return p.bar.customize(hdr);
            }
            if(msg==WM_COMMAND && LOWORD(wp)==501) ++p.commands;
        }
        return DefSubclassProc(w,msg,wp,lp);
    }
    static BOOL CALLBACK find(HWND w,LPARAM lp) {
        wchar_t name[64]{};
        GetClassNameW(w,name,64);
        if(!std::wcscmp(name,TOOLTIPS_CLASSW) && IsWindowVisible(w)) {
            reinterpret_cast<Probe*>(lp)->tip=w;
            SetWindowSubclass(w,proc,2,static_cast<DWORD_PTR>(lp));
        }
        return TRUE;
    }
    bool matches(const wchar_t* expected) const {
        wchar_t actual[512]{};
        GetWindowTextW(tip,actual,512);
        return IsWindowVisible(tip) && !std::wcscmp(actual,expected);
    }
};

static int run(UINT dpi,bool playback) {
    ui::Context ui;
    if(!ui.update_resources(dpi,dpi==96?ui::Theme::light:ui::Theme::dark)) return 1;
    const auto inst=GetModuleHandleW(nullptr);
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,ui.px(640),ui.px(170),nullptr,nullptr,inst,nullptr);
    Probe p;
    if(!host || !SetWindowSubclass(host,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&p)) ||
        !p.bar.create(host,inst,ui,{10,11,12,13,14,15,16,17,18,19,20,21,22,23},10000)) return 2;
    HWND w=p.bar.controls().timeline;
    if(!SetWindowSubclass(w,Probe::proc,3,reinterpret_cast<DWORD_PTR>(&p))) return 17;
    p.bar.show(false);
    SetWindowPos(w,nullptr,ui.px(8),ui.px(112),ui.px(620),ui.px(30),SWP_SHOWWINDOW|SWP_NOZORDER);
    p.bar.set_seek_enabled(true);
    p.bar.set_times(3600,7200);
    SendMessageW(w,TBM_SETPOS,TRUE,5000);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    RECT rail{},r{};
    SendMessageW(w,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&rail));
    GetClientRect(w,&r);
    const int span=rail.right-rail.left;
    if(span<=0) return 3;
    const auto point=[&](int x) {return MAKELPARAM(x,r.bottom/2);};
    const auto move=[&](int x) {
        SendMessageW(w,WM_MOUSEMOVE,0,point(x));
        UpdateWindow(w);
        GdiFlush();
    };
    HDC screen=GetDC(w),mem=CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32};
    void* bits{};
    HBITMAP dib=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!mem || !dib || !SelectObject(mem,dib)) return 4;
    const auto pixels=[&] {
        if(!BitBlt(mem,0,0,r.right,r.bottom,screen,0,0,SRCCOPY)) return std::vector<DWORD>{};
        GdiFlush();
        const auto data=static_cast<DWORD*>(bits);
        std::vector<DWORD> rgb(data,data+r.right*r.bottom);
        for(auto& v:rgb) v&=0xffffff;
        return rgb;
    };
    const auto same=[&] {
        const auto before=pixels();
        RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
        return !before.empty() && before==pixels();
    };
    if(playback) {
        HWND reference=CreateWindowExW(0,TRACKBAR_CLASSW,L"",WS_CHILD|TBS_NOTICKS,
            0,0,r.right,r.bottom,host,nullptr,inst,nullptr);
        if(!reference) return 26;
        SendMessageW(reference,TBM_SETRANGEMAX,FALSE,10000);
        p.bar.set_loop_marks(3590,3610,7200);
        p.bar.set_chapter_marks({{4990,501,L"챕터"},{5250,502,L"다음"}});
        SetFocus(w);
        SendMessageW(w,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
        const auto thumb=[](HWND slider) {
            RECT rect{};
            SendMessageW(slider,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&rect));
            return rect;
        };
        for(int jump:{1,30,997}) {
            SendMessageW(w,TBM_SETPOS,TRUE,4900);
            UpdateWindow(w);
            auto previous=thumb(w);
            p.width=p.draws=0;
            ULONG64 cost{};
            unsigned moved=0;
            for(int i=1;i<=120;++i) {
                const int pos=(4900+i*jump)%10001;
                ULONG64 a{},b{};
                QueryThreadCycleTime(GetCurrentThread(),&a);
                SendMessageW(w,TBM_SETPOS,TRUE,pos);
                UpdateWindow(w);
                GdiFlush();
                QueryThreadCycleTime(GetCurrentThread(),&b);
                cost+=b-a;
                SendMessageW(reference,TBM_SETPOS,TRUE,pos);
                const auto current=thumb(w),expected=thumb(reference);
                if(SendMessageW(w,TBM_GETPOS,0,0)!=pos || current.left!=expected.left) {
                    std::printf("pos=%d left=%ld expected=%ld\n",pos,current.left,expected.left);
                    return 27;
                }
                if(current.left!=previous.left) ++moved;
                previous=current;
                if(i%11==0 || i==120) {
                    const auto width=p.width,draws=p.draws;
                    if(!same()) return 28;
                    p.width=width;
                    p.draws=draws;
                }
            }
            std::printf("play dpi=%u jump=%d moved=%u draws=%u width=%u cycles=%llu\n",
                dpi,jump,moved,p.draws,p.width,cost/120);
            if(p.draws!=moved) return 38;
        }
        p.bar.set_chapter_marks({});
        const auto drain=[&] {
            MSG msg{};
            while(PeekMessageW(&msg,w,WM_APP,WM_APP+32,PM_REMOVE)) DispatchMessageW(&msg);
            UpdateWindow(w);
        };
        SendMessageW(w,TBM_SETPOS,TRUE,5000);
        drain();
        for(int cancel:{0,1,2}) {
            p.ends=p.tracks=0;
            SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point(rail.left+span/4));
            if(GetCapture()!=w) return 29;
            UpdateWindow(w);
            if(!same()) return 35;
            for(int fraction:{27,45,80,30}) {
                SendMessageW(w,WM_MOUSEMOVE,MK_LBUTTON,point(rail.left+span*fraction/100));
                UpdateWindow(w);
                if(!same()) return 36;
            }
            if(cancel==2) SetCapture(host);
            else SendMessageW(w,cancel?WM_CANCELMODE:WM_LBUTTONUP,0,point(rail.left+span/4));
            if(cancel==2 && GetCapture()!=host) return 37;
            if(GetCapture()==host) ReleaseCapture();
            const auto sync=p.ends;
            drain();
            std::printf("sync=%u cancel=%d ends=%u tracks=%u\n",sync,cancel,p.ends,p.tracks);
            if(GetCapture()==w || p.ends!=1 || !p.tracks) return 30;
            if(!same()) return 32;
            SendMessageW(w,TBM_SETPOS,TRUE,5000);
            drain();
        }
        p.ends=p.lines=0;
        SendMessageW(w,WM_KEYDOWN,VK_RIGHT,1);
        SendMessageW(w,WM_KEYUP,VK_RIGHT,1);
        drain();
        std::printf("keys ends=%u lines=%u pos=%lld\n",p.ends,p.lines,SendMessageW(w,TBM_GETPOS,0,0));
        if(!same() || p.ends!=1 || p.lines!=1 || SendMessageW(w,TBM_GETPOS,0,0)!=5100) return 31;
        ShowWindow(w,SW_HIDE);
        ReleaseDC(w,screen);
        w=p.bar.controls().volume;
        SetWindowPos(w,nullptr,ui.px(8),ui.px(112),r.right,r.bottom,SWP_SHOWWINDOW|SWP_NOZORDER);
        screen=GetDC(w);
        for(int pos:{0,50,100,1,2,78}) {
            SendMessageW(w,TBM_SETPOS,TRUE,pos);
            UpdateWindow(w);
            if(SendMessageW(w,TBM_GETPOS,0,0)!=pos || !same()) return 33;
        }
        SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point(rail.left+span/4));
        SendMessageW(w,WM_LBUTTONUP,0,point(rail.left+span/4));
        UpdateWindow(w);
        if(GetCapture()==w || !same()) return 34;
        DeleteDC(mem);
        DeleteObject(dib);
        ReleaseDC(w,screen);
        DestroyWindow(host);
        return 0;
    }
    move(rail.left);
    EnumThreadWindows(GetCurrentThreadId(),Probe::find,reinterpret_cast<LPARAM>(&p));
    if(!p.matches(L"0:00")) return 5;
    for(const int jump:{1,17}) {
        std::array<ULONG64,60> samples{};
        p.moves=p.text=p.draws=p.width=0;
        for(int i=0;i<60;++i) {
            const int delta=1+(i*jump)%span;
            ULONG64 a{},b{};
            QueryThreadCycleTime(GetCurrentThread(),&a);
            move(rail.left+delta);
            QueryThreadCycleTime(GetCurrentThread(),&b);
            samples[i]=b-a;
            wchar_t expected[24]{};
            ui::format_media_time(expected,7200.0*delta/span);
            if(!p.matches(expected)) return 6;
            const auto width=p.width;
            if(i%13==0 && !same()) return 7;
            p.width=width;
        }
        std::sort(samples.begin(),samples.end());
        std::printf("dpi=%u jump=%d moves=%u text=%u draws=%u width=%u cycles=%llu/%llu\n",
            dpi,jump,p.moves,p.text,p.draws,p.width,samples[30],samples[56]);
        if(p.moves!=60 || p.text || p.width>=unsigned(r.right)*30) return 8;
    }
    const int mid=rail.left+MulDiv(5000,span,10000);
    const std::wstring title=L"챕터 & " + std::wstring(85,L'A');
    p.bar.set_chapter_marks({{5000,501,title}});
    move(mid);
    if(!p.matches(title.c_str()) || !same()) return 9;
    move(mid+1);
    if(!p.matches(title.c_str()) || !same()) return 10;
    SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point(mid));
    SendMessageW(w,WM_LBUTTONUP,0,point(mid));
    if(p.commands!=1 || GetCapture()==w || IsWindowVisible(p.tip)) return 11;
    move(mid);
    SendMessageW(w,WM_LBUTTONDOWN,MK_LBUTTON,point(mid));
    if(GetCapture()!=w) return 20;
    SendMessageW(w,WM_CANCELMODE,0,0);
    SendMessageW(w,WM_LBUTTONUP,0,point(mid));
    if(GetCapture()==w || p.commands!=1) return 21;
    move(mid);
    p.bar.set_chapter_marks({});
    if(IsWindowVisible(p.tip)) return 12;
    move(rail.right);
    if(!p.matches(L"2:00:00") || !same()) return 13;
    SendMessageW(w,WM_MOUSELEAVE,0,0);
    UpdateWindow(w);
    if(IsWindowVisible(p.tip) || !same()) return 14;
    p.bar.set_loop_marks(3590,3610,7200);
    SetFocus(w);
    SendMessageW(w,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
    for(int x=mid-ui.px(9);x<=mid+ui.px(9);++x) {
        move(x);
        if(!same()) return 22;
    }
    p.bar.set_times(0,8);
    move(rail.left+1);
    if(!p.matches(L"0:00")) return 23;
    move(rail.left+2);
    if(!p.matches(L"0:00")) return 24;
    const auto count=p.moves;
    move(rail.left+2);
    if(count!=p.moves) return 25;
    move(mid);
    SendMessageW(w,WM_CANCELMODE,0,0);
    const bool cancelled=!IsWindowVisible(p.tip);
    p.bar.clear_hover();
    move(mid);
    SetWindowPos(w,nullptr,0,0,r.right-20,r.bottom,SWP_NOMOVE|SWP_NOZORDER);
    const bool resized=!IsWindowVisible(p.tip);
    std::printf("cancelled=%d resized=%d\n",cancelled,resized);
    DeleteDC(mem);
    DeleteObject(dib);
    ReleaseDC(w,screen);
    DestroyWindow(host);
    if(IsWindow(p.tip)) return 15;
    return !cancelled?18:!resized?19:0;
}

int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES};
    if(!InitCommonControlsEx(&controls)) return 16;
    const bool playback=argc==2 && !std::wcscmp(argv[1],L"--playback");
    const int a=run(96,playback),b=run(144,playback);
    return a?a:b;
}
