#include "Fw3Ui.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <vector>

namespace ui=fw3::ui;
namespace {
struct State {
    LRESULT result,selection,top,caret,dropped;
    wchar_t text[64]{};
    bool operator==(const State&) const=default;
};
State capture(HWND w,UINT message,WPARAM value) {
    State s{};
    s.result=SendMessageW(w,message,value,0);
    COMBOBOXINFO info{};
    info.cbSize=sizeof(info);
    GetComboBoxInfo(w,&info);
    s.selection=SendMessageW(w,CB_GETCURSEL,0,0);
    s.top=SendMessageW(w,CB_GETTOPINDEX,0,0);
    s.caret=SendMessageW(info.hwndList,LB_GETCARETINDEX,0,0);
    s.dropped=SendMessageW(w,CB_GETDROPPEDSTATE,0,0);
    GetWindowTextW(w,s.text,64);
    return s;
}
struct Probe {
    unsigned redraw{},hidden{},changes{};
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref) {
        auto& p=*reinterpret_cast<Probe*>(ref);
        if (m==WM_SETREDRAW && !a) ++p.redraw;
        if (m==CB_SETCURSEL && !IsWindowVisible(w)) ++p.hidden;
        if (m==WM_COMMAND && HIWORD(a)==CBN_SELCHANGE) ++p.changes;
        return DefSubclassProc(w,m,a,b);
    }
};
bool run(ui::Theme theme) {
    Probe p{};
    ui::DialogAppearance appearance(theme);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
                                    20,20,470,260,nullptr,nullptr,nullptr,nullptr);
    if (!host) return false;
    struct Owner { HWND w; ~Owner(){DestroyWindow(w);} } owner{host};
    const auto create=[&](int x) {
        return CreateWindowW(WC_COMBOBOXW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST,
                             x,8,210,160,host,nullptr,nullptr,nullptr);
    };
    const auto combo=create(8);
    if (!combo || !SetWindowSubclass(combo,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&p)) ||
        !SetWindowSubclass(host,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&p))) return false;
    appearance.apply(host,96);
    const auto native=create(240);
    if (!native) return false;
    SendMessageW(native,WM_SETFONT,SendMessageW(combo,WM_GETFONT,0,0),FALSE);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    auto exercise=[&](HWND w) {
        std::array<State,24> data{};
        SetFocus(w);
        for (int i=0;i<48;++i) {
            wchar_t text[64]{};
            swprintf_s(text,L"Choice %02d",i);
            SendMessageW(w,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
        }
        size_t index=0;
        const auto step=[&](UINT m,WPARAM a) {
            data[index++]=capture(w,m,a);
        };
        step(CB_SETCURSEL,17);
        step(CB_SETCURSEL,17);
        step(CB_SETTOPINDEX,13);
        step(CB_SETCURSEL,17);
        step(CB_SETTOPINDEX,0);
        step(CB_SETCURSEL,17);
        step(CB_SHOWDROPDOWN,TRUE);
        step(CB_SETTOPINDEX,0);
        step(CB_SETCURSEL,17);
        step(WM_KEYDOWN,VK_DOWN);
        step(WM_KEYUP,VK_DOWN);
        step(CB_SETCURSEL,18);
        step(CB_SHOWDROPDOWN,FALSE);
        step(CB_SETCURSEL,47);
        step(CB_SETCURSEL,47);
        step(CB_SETCURSEL,500);
        step(CB_SETCURSEL,WPARAM(-1));
        step(CB_SETCURSEL,WPARAM(-1));
        step(CB_SETCURSEL,0);
        step(WM_KEYDOWN,VK_DOWN);
        step(WM_KEYUP,VK_DOWN);
        step(CB_DELETESTRING,1);
        step(CB_SETCURSEL,0);
        step(CB_SETCURSEL,0);
        return data;
    };
    auto expected=exercise(native);
    auto actual=exercise(combo);
    bool ok=expected[6].dropped && expected[9].selection==18 && expected[19].selection==1;
    for (size_t i=0;i<actual.size();++i) {
        auto& a=actual[i];auto& e=expected[i];
        if (a==e) continue;
        std::printf("step=%zu result=%lld/%lld selected=%lld/%lld top=%lld/%lld caret=%lld/%lld open=%lld/%lld\n",
                    i,a.result,e.result,a.selection,e.selection,a.top,e.top,a.caret,e.caret,a.dropped,e.dropped);
        ok=false;
    }
    std::printf("native top=%lld/%lld/%lld/%lld last=%lld caret=%lld ok=%d\n",
                expected[0].top,expected[3].top,expected[5].top,expected[8].top,expected[14].top,expected[14].caret,ok);
    RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW);
    const auto pixels=[&] {
        RECT r{};
        GetClientRect(combo,&r);
        const auto dc=GetDC(combo);
        const auto copy=CreateCompatibleDC(dc);
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=r.right;
        info.bmiHeader.biHeight=-r.bottom;
        info.bmiHeader.biPlanes=1;
        info.bmiHeader.biBitCount=32;
        void* bits{};
        auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        std::vector<DWORD> image;
        if (dc && copy && bitmap && SelectObject(copy,bitmap) && BitBlt(copy,0,0,r.right,r.bottom,dc,0,0,SRCCOPY)) {
            GdiFlush();
            const auto data=static_cast<DWORD*>(bits);
            image.assign(data,data+r.right*r.bottom);
            for (auto& color:image) color&=0xffffff;
        }
        if (copy) DeleteDC(copy);
        if (bitmap) DeleteObject(bitmap);
        if (dc) ReleaseDC(combo,dc);
        return image;
    };
    unsigned early=0,stale=0;
    for (int target:{0,0,17,17,47,47,0}) {
        const auto before=pixels();
        SendMessageW(combo,CB_SETCURSEL,target,0);
        const auto immediate=pixels();
        UpdateWindow(combo);
        const auto after=pixels();
        RedrawWindow(combo,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
        const auto full=pixels();
        early+=immediate!=before && immediate!=full;
        stale+=after!=full || full.empty();
    }
    std::printf("early=%u stale=%u\n",early,stale);
    ok &= !early && !stale;
    const auto measure=[&](int repeat) {
        using Clock=std::chrono::steady_clock;
        std::array<double,61> samples{};
        SendMessageW(combo,CB_SETCURSEL,repeat>0 ? repeat : 0,0);
        UpdateWindow(combo);
        p={};
        unsigned dirty{};
        int i=0;
        for (auto& elapsed:samples) {
            const auto target=repeat>=0 ? repeat : ++i%2;
            const auto start=Clock::now();
            const auto result=SendMessageW(combo,CB_SETCURSEL,target,0);
            dirty+=GetUpdateRect(combo,nullptr,FALSE)!=FALSE;
            UpdateWindow(combo);
            elapsed=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
            ok &= result==target && SendMessageW(combo,CB_GETCURSEL,0,0)==target;
        }
        std::sort(samples.begin(),samples.end());
        std::printf("repeat=%d redraw=%u hidden=%u dirty=%u notifications=%u median=%.2f\n",
                    repeat,p.redraw,p.hidden,dirty,p.changes,samples[30]);
        ok &= !p.changes && (repeat<0 || (!dirty && !p.redraw && !p.hidden));
    };
    measure(0);
    measure(46);
    measure(-1);
    RECT request{4,4,10,10},damage{};
    InvalidateRect(combo,&request,FALSE);
    SendMessageW(combo,CB_SETCURSEL,1,0);
    const bool retained=GetUpdateRect(combo,&damage,FALSE) && EqualRect(&request,&damage);
    ok &= retained;
    unsigned compared=0;
    for (const int count:{1,3,8,20,64,256}) {
        for (auto w:{native,combo}) {
            SendMessageW(w,CB_RESETCONTENT,0,0);
            ok &= !SendMessageW(w,CB_GETCOUNT,0,0) && SendMessageW(w,CB_GETCURSEL,0,0)==CB_ERR;
            for (int i=0;i<count;++i)
                SendMessageW(w,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(i%2?L"하나":L"둘"));
        }
        for (int index:{0,count/2,count-1}) {
            for (int top:{0,index/2,count-1}) {
                const auto select=[&](HWND w) {
                    SendMessageW(w,CB_SETCURSEL,index,0);
                    SendMessageW(w,CB_SETTOPINDEX,top,0);
                    return capture(w,CB_SETCURSEL,index);
                };
                auto a=select(combo),b=select(native);
                if (a!=b) {
                    std::printf("count=%d index=%d top=%d actual=%lld native=%lld\n",count,index,top,a.top,b.top);
                    return false;
                }
                ++compared;
            }
        }
    }
    std::printf("retained=%d comparisons=%u\n",retained,compared);
    return ok;
}
}
int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_STANDARD_CLASSES};
    if (argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&cc)) return 1;
    bool ok=run(ui::Theme::light);
    ok &= run(ui::Theme::dark);
    return ok?0:2;
}
