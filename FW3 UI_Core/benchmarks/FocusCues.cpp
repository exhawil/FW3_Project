#include "Fw3Ui.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace ui=fw3::ui;

namespace {
struct Counts {
    unsigned paint{},redraw{},hidden{},updates{};
    static LRESULT CALLBACK observe(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref) {
        auto& c=*reinterpret_cast<Counts*>(ref);
        if (m==WM_SETREDRAW) ++c.redraw;
        if (m==WM_UPDATEUISTATE) {
            ++c.updates;
            if (!IsWindowVisible(w)) ++c.hidden;
        }
        return DefSubclassProc(w,m,a,b);
    }
};

bool captions(ui::Theme theme,bool dialog) {
    ui::DialogAppearance appearance(theme);
    const auto& core=appearance.core;
    Counts peer{};
    auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
                             50,50,430,60,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner(){ DestroyWindow(w); } } owner{host};
    HWND buttons[3]{};
    for (int i=0;i<3;++i) {
        buttons[i]=CreateWindowW(WC_BUTTONW,i==1?L"&Save":L"Tool",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                                  i*140,0,130,36,host,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!buttons[i]) return false;
    }
    if (dialog) appearance.apply(host,96);
    else {
        if (!appearance.core.update_resources(96,theme)) return false;
        for (auto w:buttons)
            if (!ui::style_tool_button(w,core,ui::ToolIcon::save,ui::ToolLabel::besideIcon)) return false;
    }
    if (!SetWindowSubclass(buttons[2],[](HWND h,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref)->LRESULT {
        if (m==WM_PAINT) ++reinterpret_cast<Counts*>(ref)->paint;
        return DefSubclassProc(h,m,a,b);
    },1,reinterpret_cast<DWORD_PTR>(&peer))) return false;
    ShowWindow(host,SW_SHOWNOACTIVATE);
    SetFocus(buttons[0]);
    const auto cues=[&](UINT action,UINT flags) {
        SendMessageW(host,WM_CHANGEUISTATE,MAKEWPARAM(action,flags),0);
        RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
    };
    const auto pixels=[&] {
        std::array<DWORD,130*36> image{};
        const auto dc=GetDC(buttons[1]);
        auto copy=CreateCompatibleDC(dc);
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=130;
        info.bmiHeader.biHeight=-36;
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        void* bits{};
        auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        if (dc && copy && bitmap && SelectObject(copy,bitmap) && BitBlt(copy,0,0,130,36,dc,0,0,SRCCOPY)) {
            GdiFlush();
            for (size_t i=0;i<image.size();++i) image[i]=static_cast<DWORD*>(bits)[i]&0xffffff;
        }
        if (copy) DeleteDC(copy);
        if (bitmap) DeleteObject(bitmap);
        if (dc) ReleaseDC(buttons[1],dc);
        return image;
    };
    cues(UIS_SET,UISF_HIDEFOCUS|UISF_HIDEACCEL);
    const auto before=pixels();
    peer.paint=0;
    cues(UIS_CLEAR,UISF_HIDEFOCUS);
    const auto unrelated=peer.paint;
    InvalidateRect(buttons[2],nullptr,FALSE);
    cues(UIS_SET,UISF_HIDEFOCUS);
    const bool retained=peer.paint==unrelated+1;
    cues(UIS_CLEAR,UISF_HIDEACCEL);
    const bool changed=before!=pixels();
    cues(UIS_SET,UISF_HIDEACCEL);
    const bool restored=before==pixels();
    std::printf("dialog=%d unrelated=%u retained=%d mnemonic=%d restored=%d\n",dialog,unrelated,retained,changed,restored);
    return !unrelated && retained && changed && restored;
}

template<size_t N>
bool run(const ui::Context& core) {
    Counts counts[N]{};
    auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
                             50,50,520,180,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner(){ DestroyWindow(w); } } owner{host};
    HWND items[N]{};
    for (int i=0;i<int(N);++i) {
        auto w=CreateWindowW(WC_BUTTONW,L"Save",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
                             i%16*32,i/16*34,30,30,host,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!w || !SetWindowSubclass(w,Counts::observe,1,reinterpret_cast<DWORD_PTR>(&counts[i])) ||
            !ui::style_tool_button(w,core,ui::ToolIcon::save,ui::ToolLabel::iconOnly)) return false;
        if (!SetWindowSubclass(w,[](HWND h,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref)->LRESULT {
            if (m==WM_PAINT) ++reinterpret_cast<Counts*>(ref)->paint;
            return DefSubclassProc(h,m,a,b);
        },2,reinterpret_cast<DWORD_PTR>(&counts[i]))) return false;
        items[i]=w;
    }
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto reset=[&] {
        SetFocus(items[0]);
        SendMessageW(host,WM_CHANGEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS),0);
        RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
        for (auto& c:counts) c={};
    };
    reset();
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN);
    using Clock=std::chrono::steady_clock;
    std::array<double,31> input{},total{},query{},focus{};
    unsigned others{},hidden{},redraw{},updates{};
    for (size_t i=0;i<input.size();++i) {
        reset();
        if (!(SendMessageW(items[0],WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) return false;
        MSG key{items[0],WM_KEYDOWN,VK_RIGHT,1};
        const auto start=Clock::now();
        if (!IsDialogMessageW(host,&key)) DispatchMessageW(&key);
        const auto moved=Clock::now();
        RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
        const auto drawn=Clock::now();
        if (GetFocus()!=items[1] || (SendMessageW(items[1],WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) return false;
        auto dc=GetDC(items[1]);
        const auto outline=GetPixel(dc,2,15);
        ReleaseDC(items[1],dc);
        if (outline!=core.colors().focus) return false;
        for (size_t j=0;j<N;++j) {
            const auto& c=counts[j];
            if (j>1) others+=c.paint;
            hidden+=c.hidden;
            redraw+=c.redraw;
            updates+=c.updates;
        }
        const auto before=Clock::now();
        SetFocus(items[0]);
        const auto after=Clock::now();
        for (int k=0;k<50;++k)
            if (!(SendMessageW(items[0],WM_GETDLGCODE,VK_RIGHT,reinterpret_cast<LPARAM>(&key))&DLGC_WANTMESSAGE)) return false;
        const auto end=Clock::now();
        using Us=std::chrono::duration<double,std::micro>;
        query[i]=Us(end-after).count()/50;
        focus[i]=Us(after-before).count();
        input[i]=Us(moved-start).count();
        total[i]=Us(drawn-start).count();
    }
    const auto median=[](auto values) { std::sort(values.begin(),values.end());return values[values.size()/2]; };
    std::printf("n=%zu updates=%u hidden=%u redraw=%u others=%u query=%.2f focus=%.2f input=%.2f total=%.2f\n",
                N,updates,hidden,redraw,others,median(query),median(focus),median(input),median(total));
    return updates>=N*input.size() && !others && !hidden && !redraw;
}
}
int wmain(int argc,wchar_t** argv) {
    if (argc!=2 || wcscmp(argv[1],L"--window")) return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};
    ui::Context core;
    if (!InitCommonControlsEx(&controls) || !core.update_resources(96,ui::Theme::light)) return 2;
    const bool small=run<3>(core),large=run<64>(core);
    bool labels=true;
    for (auto theme:{ui::Theme::light,ui::Theme::dark})
        for (bool dialog:{false,true}) labels &= captions(theme,dialog);
    return small && large && labels ? 0 : 3;
}
