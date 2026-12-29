#include "Fw3Ui.hpp"
#include <cstdio>

namespace ui=fw3::ui;
namespace {
struct Probe {
    int committed{}, moves{}, position{};
    bool changeShift{};
    UINT releaseKey{};
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
        auto& p=*reinterpret_cast<Probe*>(data);
        if (msg==WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->code==ui::pane_resize) {
            const auto& e=*reinterpret_cast<ui::PaneResize*>(lp);
            if (e.phase==ui::PaneDrag::begin && p.changeShift) {
                // A synchronous parent callback can pump input before returning.
                BYTE keys[256]{};
                keys[VK_SHIFT]=0x80;
                SetKeyboardState(keys);
            }
            if (e.phase==ui::PaneDrag::commit) p.committed=e.delta;
            if (e.phase==ui::PaneDrag::begin && p.releaseKey)
                SendMessageW(e.header.hwndFrom,WM_KEYUP,p.releaseKey,1);
            if (e.phase==ui::PaneDrag::move) { ++p.moves; p.position=e.delta; }
            return 0;
        }
        return DefSubclassProc(w,msg,wp,lp);
    }
};

int run(bool horizontal) {
    ui::Context core;
    if (!core.update_resources(96,ui::Theme::light)) return 1;
    Probe probe{};
    HWND host=CreateWindowW(L"STATIC",L"",WS_POPUP|WS_VISIBLE,0,0,300,300,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!host || !SetWindowSubclass(host,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&probe))) return 2;
    struct Cleanup {
        HWND host;
        BYTE keys[256]{};
        ~Cleanup() { SetKeyboardState(keys); DestroyWindow(host); }
    } guard{host};
    if (!GetKeyboardState(guard.keys)) return 3;
    auto bar=ui::create_pane_divider(host,core,horizontal?ui::DividerDirection::horizontal:ui::DividerDirection::vertical);
    if (!bar) return 4;
    ui::place(bar,horizontal?RECT{0,100,300,106}:RECT{100,0,106,300});
    SetFocus(bar);
    BYTE keys[256]{};
    if (GetFocus()!=bar || !SetKeyboardState(keys)) return 5;
    const auto key=horizontal?VK_DOWN:VK_RIGHT;
    probe.changeShift=true;
    SendMessageW(bar,WM_KEYDOWN,key,3);
    SendMessageW(bar,WM_KEYDOWN,key,0x40000002);
    SendMessageW(bar,WM_KEYUP,key,1);
    const int keyboard=probe.committed;
    probe.changeShift=false;
    if (!SetKeyboardState(keys)) return 12;
    probe.releaseKey=key;
    SendMessageW(bar,WM_KEYDOWN,key,2);
    probe.releaseKey=0;
    const int released=probe.committed;
    const auto frame=RegisterWindowMessageW(L"FW3.UI.Core.AnimationFrame");
    const auto pump=[&] {
        MSG msg{};
        int count=0;
        const auto end=GetTickCount64()+100;
        do {
            while (PeekMessageW(&msg,bar,frame,frame,PM_REMOVE)) {
                ++count;
                DispatchMessageW(&msg);
            }
            Sleep(1);
        } while (GetTickCount64()<end);
        return count;
    };
    pump();
    const auto pointer=[&](UINT message,int d) {
        SendMessageW(bar,message,message==WM_LBUTTONUP?0:MK_LBUTTON,
                     MAKELPARAM(horizontal?2:2+d,horizontal?2+d:2));
    };
    pointer(WM_LBUTTONDOWN,0);
    if (GetCapture()!=bar) return 6;
    pointer(WM_MOUSEMOVE,12);
    pointer(WM_MOUSEMOVE,0);
    pump();
    if (probe.moves) return 7;
    pointer(WM_MOUSEMOVE,15);
    pump();
    if (probe.moves!=1 || probe.position!=15) return 8;
    int redundant=0;
    for (int i=0;i<4;++i) {
        for (int n=0;n<1000;++n) pointer(WM_MOUSEMOVE,15);
        redundant+=pump();
    }
    pointer(WM_LBUTTONUP,35);
    std::printf("horizontal=%d keyboard=%d released=%d redundant=%d moves=%d final=%d\n",
                horizontal,keyboard,released,redundant,probe.moves,probe.committed);
    if (GetCapture()==bar || probe.moves!=1 || probe.committed!=35) return 9;
    return keyboard==26 && released==16 && !redundant ? 0 : 10;
}
}
int wmain(int argc,wchar_t** argv) {
    if (argc!=2 || wcscmp(argv[1],L"--window")) return 11;
    const int v=run(false),h=run(true);
    return v?v:h;
}
