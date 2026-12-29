#include "Fw3Tabs.hpp"
#include <cstdio>
#include <cwchar>
#include <string>
namespace ui=fw3::ui;

struct Probe {
    unsigned reads{};
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data) {
        if (m==TCM_GETITEMW) ++reinterpret_cast<Probe*>(data)->reads;
        return DefSubclassProc(w,m,a,b);
    }
};

static int run(UINT dpi,ui::TabKind kind) {
    ui::Context ui;
    if (!ui.update_resources(dpi,dpi==96?ui::Theme::light:ui::Theme::dark)) return 1;
    ui::Tabs tabs;
    Probe probe;
    const auto module=GetModuleHandleW(nullptr);
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        10,10,800,320,nullptr,nullptr,module,nullptr);
    struct Cleanup { HWND w; ~Cleanup(){ if(w) DestroyWindow(w); } } cleanup{host};
    if (!host || !tabs.create(host,module,10,ui,kind)) return 2;
    const auto w=tabs.window();
    ui::place(w,{0,0,750,ui.px(80)});
    const auto button=CreateWindowExW(0,WC_BUTTONW,L"A",WS_CHILD|WS_VISIBLE,
        0,200,90,30,host,nullptr,module,nullptr);
    ui::add_tooltip(button,L"Button");
    const auto tip=reinterpret_cast<HWND>(GetPropW(host,L"FW3.Core.Tooltips"));
    const auto count=[&]{ return SendMessageW(tip,TTM_GETTOOLCOUNT,0,0); };
    const std::wstring title=L"문서 & 원본 "+std::wstring(115,L'a')+L"보고서.xlsx";
    if (!tip || !tabs.insert(0,title.c_str()) || !tabs.insert(1,L"Short")) return 3;
    if (kind==ui::TabKind::documents)
        for (int i=2;i<256;++i) if (!tabs.insert(i,L"Other")) return 4;
    tabs.select(0);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    RedrawWindow(host,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
    if (count()!=1 || !SetWindowSubclass(w,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&probe))) return 5;
    const auto move=[&](int index,bool close=false){
        RECT r{};
        TabCtrl_GetItemRect(w,index,&r);
        SendMessageW(w,WM_MOUSEMOVE,0,MAKELPARAM(close?r.right-ui.px(20):r.left+10,(r.top+r.bottom)/2));
    };
    const auto matches=[&](const wchar_t* expected){
        wchar_t text[1024]{};
        TTTOOLINFOW tool{sizeof(tool)};
        tool.hwnd=w;
        tool.uId=1;
        tool.lpszText=text;
        SendMessageW(tip,TTM_GETTEXTW,std::size(text),reinterpret_cast<LPARAM>(&tool));
        std::printf("len=%zu expected=%zu count=%lld reads=%u\n",wcslen(text),wcslen(expected),count(),probe.reads);
        return count()==2 && !wcscmp(expected,text);
    };
    POINT cursor{};
    const bool pos=GetCursorPos(&cursor)!=FALSE;
    RECT first{};
    TabCtrl_GetItemRect(w,0,&first);
    SetWindowPos(host,HWND_TOP,cursor.x-first.left-10,cursor.y-(first.top+first.bottom)/2,
                 0,0,SWP_NOACTIVATE|SWP_NOSIZE);
    SendMessageW(tip,TTM_SETDELAYTIME,TTDT_INITIAL,25);
    for (int i=0;i<1000;++i) move(0);
    std::printf("dpi=%u docs=%d moves=1000 reads=%u\n",dpi,kind==ui::TabKind::documents,probe.reads);
    if (probe.reads || !matches(title.c_str())) return 6;
    const auto stop=GetTickCount64()+(pos?500:0);
    while (!IsWindowVisible(tip) && GetTickCount64()<stop) {
        MSG m{};
        while (PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    RECT shown{};
    GetWindowRect(tip,&shown);
    std::printf("pos=%d x=%ld y=%ld target=%d visible=%d width=%ld height=%ld\n",pos,cursor.x,cursor.y,
        WindowFromPoint(cursor)==w,IsWindowVisible(tip),shown.right-shown.left,shown.bottom-shown.top);
    if (pos && (!IsWindowVisible(tip) || shown.right-shown.left>ui::scale(540,GetDpiForWindow(host)))) return 14;
    move(1);
    if (IsWindowVisible(tip)) return 16;
    if (!matches(L"")) return 7;
    if (kind==ui::TabKind::documents) {
        move(0,true);
        if (!matches(L"탭 닫기 (Ctrl+W)")) return 8;
    }
    move(0);
    const auto renamed=title+L".bak";
    tabs.update(0,renamed.c_str());
    if (!matches(renamed.c_str())) return 9;
    const std::wstring longPath=std::wstring(239,L'x')+L"📁"+std::wstring(2000,L'a')+L"📄"+
        std::wstring(235,L'b')+L".txt";
    tabs.update(0,longPath.c_str());
    if (!matches((std::wstring(239,L'x')+L"…"+std::wstring(235,L'b')+L".txt").c_str())) return 15;
    SendMessageW(w,WM_MOUSELEAVE,0,0);
    if (count()!=1) return 10;
    move(1);
    EnableWindow(w,FALSE);
    if (count()!=1) return 17;
    EnableWindow(w,TRUE);
    move(1);
    tabs.erase(1);
    if (count()!=1) return 11;
    move(0);
    DestroyWindow(w);
    return count()==1 ? 0 : 12;
}

int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_TAB_CLASSES};
    if (argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&controls)) return 13;
    for (UINT dpi:{96u,144u}) for(auto kind:{ui::TabKind::documents,ui::TabKind::sections})
        if(const auto result=run(dpi,kind)) return result;
    return 0;
}
