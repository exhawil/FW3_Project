#include "Fw3Paint.hpp"
#include "Fw3ColorPicker.hpp"
#include <cstdio>
#include <cwchar>
#include <array>

namespace ui = fw3::ui;

static bool shapes() {
    HDC screen = GetDC(nullptr);
    HDC dest = CreateCompatibleDC(screen);
    HBITMAP image = CreateCompatibleBitmap(screen,128,128);
    ReleaseDC(nullptr,screen);
    if (!dest || !image || !SelectObject(dest,image)) return false;
    PatBlt(dest,0,0,128,128,BLACKNESS);
    GdiFlush();
    const auto handles = [] {return GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);};
    const DWORD before = handles();
    int direct = 0, changed = 0;
    bool valid = true;
    {
        ui::detail::PaintBuffer buffer;
        HGDIOBJ ids[2]{};
        const RECT areas[] = {{7,11,1927,43},{7,11,327,191}};
        for (int i=0;i<200;++i) {
            auto& id = ids[i%2];
            const auto area = areas[i%2];
            buffer.draw(dest,area,[&](HDC dc) {
                if (dc==dest) ++direct;
                const auto selected = GetCurrentObject(dc,OBJ_BITMAP);
                if (id && selected!=id) ++changed;
                id = selected;
                FillRect(dc,&area,GetSysColorBrush(COLOR_WINDOW));
            });
        }
        valid = GetPixel(dest,7,11)==GetSysColor(COLOR_WINDOW) && GetPixel(dest,6,11)==0;
        for (RECT area : {RECT{0,0,8192,24},RECT{0,0,5120,48},RECT{0,0,700,600}}) {
            buffer.draw(dest,area,[&](HDC dc) {
                if (dc==dest) ++direct;
                buffer.draw(dest,area,[&](HDC nested) { valid &= nested==dest; });
                PatBlt(dc,0,0,area.right,area.bottom,WHITENESS);
            });
        }
        valid &= GetPixel(dest,0,0)==RGB(255,255,255);
    }
    GdiFlush();
    const DWORD after = handles();
    std::printf("direct=%d changed=%d gdi=%lu/%lu pixels_nested=%d\n",direct,changed,before,after,valid);
    DeleteDC(dest);
    DeleteObject(image);
    return valid && before==after && !direct && !changed;
}

static bool window_test() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES};
    ui::Context core;
    if (!InitCommonControlsEx(&controls) || !core.update_resources(96,ui::Theme::light)) return false;
    HWND host = CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        50,50,360,360,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    ui::ColorPicker picker;
    if (!host || !picker.create(host,host,core,100)) return false;
    picker.place({0,0,360,360});
    picker.set_color(0xff4499aa);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    bool valid = true;
    for (HWND child : {GetDlgItem(picker.window(),11),GetDlgItem(picker.window(),12),picker.window()}) {
        RECT rect{};
        if (!IsWindowVisible(child) || !GetClientRect(child,&rect) || IsRectEmpty(&rect)) return false;
        std::array<ULONG64,121> times{};
        for (auto& elapsed : times) {
            ULONG64 a{},b{};
            QueryThreadCycleTime(GetCurrentThread(),&a);
            valid &= RedrawWindow(child,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_NOCHILDREN)!=FALSE;
            GdiFlush();
            QueryThreadCycleTime(GetCurrentThread(),&b);
            elapsed = b-a;
        }
        std::sort(times.begin(),times.end());
        HDC dc = GetDC(child);
        auto pixel = GetPixel(dc,rect.right/3,rect.bottom/2);
        ReleaseDC(child,dc);
        std::printf("id=%d %ldx%ld cycles=%llu/%llu sample=%08lx\n",GetDlgCtrlID(child),
            rect.right,rect.bottom,times[60],times[114],pixel);
        if (child!=picker.window()) valid &= pixel!=CLR_INVALID;
    }
    // Compare partially repainted live tracks with the uncached full-client path.
    HDC screen = GetDC(host);
    HDC reference = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen,360,360);
    ReleaseDC(host,screen);
    if (!reference || !bitmap || !SelectObject(reference,bitmap)) return false;
    unsigned mismatches = 0;
    for (int i=0;i<100;++i) {
        picker.place({0,0,360-i*47%77,360-i*31%61});
        RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);
        for (int id : {11,12}) {
            HWND track = GetDlgItem(picker.window(),id);
            RECT bounds{};
            if (!GetClientRect(track,&bounds) || IsRectEmpty(&bounds)) return false;
            RECT dirty{bounds.right/4,2,3*bounds.right/4,bounds.bottom-2};
            RedrawWindow(track,&dirty,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
            SendMessageW(track,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(reference),PRF_CLIENT);
            HDC live = GetDC(track);
            for (LONG x=dirty.left;x<dirty.right;x+=17) {
                LONG y = bounds.bottom/2;
                const auto pixel = GetPixel(live,x,y);
                if (pixel==CLR_INVALID || pixel!=GetPixel(reference,x,y)) ++mismatches;
            }
            ReleaseDC(track,live);
        }
    }
    DeleteDC(reference);
    DeleteObject(bitmap);
    std::printf("resizes=100 track_mismatches=%u\n",mismatches);
    valid &= !mismatches;
    DestroyWindow(host);
    return valid;
}

int wmain(int argc,wchar_t** argv) {
    bool ok = shapes();
    if (argc==2 && !std::wcscmp(argv[1],L"--window")) ok &= window_test();
    return ok ? 0 : 1;
}
