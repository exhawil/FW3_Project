#include "Fw3Ui.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace ui=fw3::ui;
namespace {
struct Probe {
    ui::DialogAppearance appearance{ui::Theme::light};
    unsigned reads{},sets{},themes{};
    bool manual{},destroy{};
    static INT_PTR CALLBACK dialog(HWND w,UINT msg,WPARAM a,LPARAM b) {
        if (msg==WM_INITDIALOG) {
            SetWindowLongPtrW(w,DWLP_USER,b);
            return TRUE;
        }
        if (msg==WM_DPICHANGED) {
            auto p=reinterpret_cast<Probe*>(GetWindowLongPtrW(w,DWLP_USER));
            if (p->destroy) DestroyWindow(w);
            else if (p->manual) p->appearance.apply(w,HIWORD(a));
            return TRUE;
        }
        return FALSE;
    }
    static LRESULT CALLBACK child(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data) {
        auto& p=*reinterpret_cast<Probe*>(data);
        if (m==WM_GETFONT) ++p.reads;
        if (m==WM_SETFONT) ++p.sets;
        if (m==WM_THEMECHANGED) ++p.themes;
        return DefSubclassProc(w,m,a,b);
    }
};

bool run(bool manual) {
    Probe p;
    p.manual=manual;
    struct alignas(4) Template {DLGTEMPLATE dlg;WORD menu,klass,text;};
    Template model{};
    model.dlg.style=WS_POPUP|WS_CLIPCHILDREN;
    model.dlg.cx=310;
    model.dlg.cy=190;
    auto w=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&model.dlg,nullptr,Probe::dialog,
                                      reinterpret_cast<LPARAM>(&p));
    if (!w) return false;
    struct Owner { HWND w; ~Owner(){ if (IsWindow(w)) DestroyWindow(w); } } owner{w};
    auto create=[&](int i,const wchar_t* type,DWORD style) {
        return CreateWindowW(type,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,
                             8+i%4*110,8+i/4*36,100,28,w,nullptr,nullptr,nullptr);
    };
    const auto edit=create(0,WC_EDITW,WS_BORDER|ES_AUTOHSCROLL);
    const auto check=create(1,WC_BUTTONW,BS_AUTOCHECKBOX);
    if (!edit || !check || !SetWindowSubclass(check,Probe::child,1,reinterpret_cast<DWORD_PTR>(&p))) return false;
    auto combo=create(2,WC_COMBOBOXW,CBS_DROPDOWNLIST);
    if (!combo) return false;
    COMBOBOXINFO info{};
    info.cbSize=sizeof(info);
    if (!GetComboBoxInfo(combo,&info) ||
        !SetWindowSubclass(info.hwndList,Probe::child,1,reinterpret_cast<DWORD_PTR>(&p))) return false;
    for (int i=3;i<24;++i)
        if (!create(i,i%4==2?WC_COMBOBOXW:WC_BUTTONW,i%4==2?CBS_DROPDOWNLIST:BS_PUSHBUTTON)) return false;
    for (auto s:{L"First",L"Second"}) SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(s));
    SendMessageW(combo,CB_SETCURSEL,1,0);
    SendMessageW(check,BM_SETCHECK,BST_CHECKED,0);
    p.appearance.apply(w,96);
    ShowWindow(w,SW_SHOWNOACTIVATE);
    SetFocus(edit);
    SetWindowTextW(edit,L"Test ABC");
    SendMessageW(edit,EM_SETSEL,1,4);
    auto state=[&](UINT dpi) {
        return p.appearance.core.dpi()==dpi && GetFocus()==edit &&
            SendMessageW(edit,EM_GETSEL,0,0)==MAKELONG(1,4) && GetWindowTextLengthW(edit)==8 &&
            SendMessageW(check,BM_GETCHECK,0,0)==BST_CHECKED && SendMessageW(combo,CB_GETCURSEL,0,0)==1 &&
            SendMessageW(check,WM_GETFONT,0,0)==reinterpret_cast<LRESULT>(p.appearance.core.font());
    };
    RECT area{};
    GetWindowRect(w,&area);
    auto scale=[&](UINT dpi) {
        SendMessageW(w,WM_DPICHANGED,MAKELONG(dpi,dpi),reinterpret_cast<LPARAM>(&area));
    };
    using Clock=std::chrono::steady_clock;
    std::array<double,20> samples{};
    bool ok=state(96);
    p.reads=p.sets=p.themes=0;
    for (size_t i=0;i<samples.size();++i) {
        const UINT dpi=i%2 ? 96 : 144;
        const auto start=Clock::now();
        scale(dpi);
        samples[i]=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        RedrawWindow(w,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
        ok &= state(dpi);
    }
    std::sort(samples.begin(),samples.end());
    std::printf("manual=%d reads=%u sets=%u themes=%u valid=%d us=%.2f\n",manual,p.reads,p.sets,p.themes,ok,samples[9]);
    ok &= p.reads==samples.size()*2 && !p.themes;
    const auto extra=create(24,WC_BUTTONW,BS_PUSHBUTTON);
    p.appearance.theme=ui::Theme::dark;
    SendMessageW(w,WM_SYSCOLORCHANGE,0,0);
    const bool refreshed=state(96) && p.appearance.core.theme()==ui::Theme::dark &&
        SendMessageW(extra,WM_GETFONT,0,0)==reinterpret_cast<LRESULT>(p.appearance.core.font());
    p.appearance.theme=ui::Theme::light;
    SendMessageW(w,WM_SETTINGCHANGE,SPI_SETHIGHCONTRAST,0);
    const bool settings=state(96) && p.appearance.core.theme()==ui::Theme::light;
    std::printf("refreshed=%d settings=%d\n",refreshed,settings);
    ok &= refreshed && settings;
    p.destroy=true;
    scale(144);
    std::printf("destroyed=%d finalDpi=%u\n",!IsWindow(w),p.appearance.core.dpi());
    return ok && !IsWindow(w) && p.appearance.core.dpi()==96;
}
}
int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};
    if (argc!=2 || wcscmp(argv[1],L"--window") || !ui::enable_per_monitor_dpi() || !InitCommonControlsEx(&controls)) return 1;
    const bool automatic=run(false),manual=run(true);
    return automatic && manual ? 0 : 2;
}
