#include "Fw3Ui.hpp"
#include <psapi.h>
#include <array>
#include <cstdio>
#include <string>

namespace ui=fw3::ui;
namespace {
struct Stats {
    unsigned updates{},added{},removed{};
    static LRESULT CALLBACK observe(HWND w,UINT msg,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR data) {
        auto& s=*reinterpret_cast<Stats*>(data);
        if(msg==TTM_UPDATETIPTEXTW || msg==TTM_UPDATE) ++s.updates;
        if(msg==TTM_ADDTOOLW) ++s.added;
        if(msg==TTM_DELTOOLW) ++s.removed;
        return DefSubclassProc(w,msg,a,b);
    }
};

int run() {
    Stats stats{};
    ui::Context core;
    if(!core.update_resources(96,ui::Theme::light)) return 1;
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
                                   30,30,400,150,nullptr,nullptr,nullptr,nullptr);
    if(!host) return 2;
    struct Close { HWND w; ~Close(){DestroyWindow(w);} } close{host};
    const auto make=[&](int x) {
        return CreateWindowW(WC_BUTTONW,L"&Open && view",WS_CHILD|WS_VISIBLE|WS_TABSTOP,x,10,110,36,
                             host,nullptr,nullptr,nullptr);
    };
    auto a=make(5),b=make(125);
    if(!a || !b || !ui::style_tool_button(a,core,ui::ToolIcon::folder,ui::ToolLabel::iconOnly)) return 3;
    ui::add_tooltip(b,L"Other");
    const auto tip=ui::detail::shared_tooltip(host);
    if(!tip || !SetWindowSubclass(tip,Stats::observe,1,reinterpret_cast<DWORD_PTR>(&stats))) return 4;
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto count=[&]{return SendMessageW(tip,TTM_GETTOOLCOUNT,0,0);};
    const auto read=[&](HWND w) {
        wchar_t text[2048]{};
        TTTOOLINFOW tool{sizeof(tool)};
        tool.hwnd=host;
        tool.uFlags=TTF_IDISHWND;
        tool.uId=reinterpret_cast<UINT_PTR>(w);
        tool.lpszText=text;
        SendMessageW(tip,TTM_GETTEXTW,std::size(text),reinterpret_cast<LPARAM>(&tool));
        return std::wstring(text);
    };
    if(count()!=2 || read(a)!=L"Open & view" || read(b)!=L"Other") return 5;
    const std::wstring caption=std::wstring(78,L'가')+L"📂 && &Open "+std::wstring(200,L'x');
    const std::wstring expected=std::wstring(78,L'가')+L"📂 & Open "+std::wstring(200,L'x');
    SetWindowTextW(a,caption.c_str());
    const auto automatic=read(a);
    std::printf("automatic=%zu expected=%zu\n",automatic.size(),expected.size());
    std::wstring mutableText=L"열기 (Ctrl+O)";
    ui::update_tooltip(a,mutableText.c_str());
    mutableText[0]=L'바';
    if(read(a)!=L"열기 (Ctrl+O)") return 6;
    ui::update_tooltip(a,mutableText.c_str());
    if(!ui::style_tool_button(a,core,ui::ToolIcon::save,ui::ToolLabel::iconMenu) ||
       read(a)!=mutableText || read(b)!=L"Other") return 7;
    const auto measure=[&](bool same) {
        stats={};
        ULONG64 begin{},end{};
        QueryThreadCycleTime(GetCurrentThread(),&begin);
        for(int i=0;i<10000;++i)
            ui::update_tooltip(a,same || (i&1) ? mutableText.c_str() : L"저장 (Ctrl+S)");
        QueryThreadCycleTime(GetCurrentThread(),&end);
        std::printf("same=%d updates=%u cycles=%llu\n",same,stats.updates,(end-begin)/10000);
        return stats.updates;
    };
    const auto redundant=measure(true);
    measure(false);
    if(read(a)!=mutableText || read(b)!=L"Other") return 8;
    POINT cursor{};
    const bool positioned=GetCursorPos(&cursor)!=FALSE;
    if(positioned)
        SetWindowPos(host,HWND_TOP,cursor.x-20,cursor.y-24,0,0,SWP_NOSIZE|SWP_NOACTIVATE);
    SendMessageW(tip,TTM_SETDELAYTIME,TTDT_INITIAL,10);
    SendMessageW(a,WM_MOUSEMOVE,0,MAKELPARAM(15,14));
    SendMessageW(tip,TTM_POPUP,0,0);
    auto wait=[&](DWORD delay) {
        const auto end=GetTickCount64()+delay;
        do {
            MSG message{};
            while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&message);
            Sleep(1);
        } while(GetTickCount64()<end);
    };
    TTTOOLINFOW track{sizeof(track)};
    track.hwnd=host;
    track.uId=reinterpret_cast<UINT_PTR>(a);
    track.uFlags=TTF_IDISHWND|TTF_SUBCLASS|TTF_TRACK|TTF_ABSOLUTE;
    track.lpszText=LPSTR_TEXTCALLBACKW;
    if(!positioned) {
        SendMessageW(tip,TTM_DELTOOLW,0,reinterpret_cast<LPARAM>(&track));
        track.uFlags=TTF_IDISHWND|TTF_TRACK|TTF_ABSOLUTE;
        if(!SendMessageW(tip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&track))) return 17;
        std::printf("tracking count=%lld len=%zu\n",count(),read(a).size());
        SendMessageW(tip,TTM_TRACKPOSITION,0,MAKELPARAM(40,60));
        SendMessageW(tip,TTM_TRACKACTIVATE,TRUE,reinterpret_cast<LPARAM>(&track));
    }
    wait(60);
    const bool hover=IsWindowVisible(tip)!=FALSE;
    stats={};
    ui::update_tooltip(a,mutableText.c_str());
    ui::update_tooltip(b,L"Updated");
    if(stats.updates || read(b)!=L"Updated") return 18;
    ui::update_tooltip(b,L"Other");
    RECT before{},after{};
    GetWindowRect(tip,&before);
    ui::update_tooltip(a,caption.c_str());
    wait(20);
    GetWindowRect(tip,&after);
    const bool resized=IsWindowVisible(tip) && after.bottom-after.top>before.bottom-before.top;
    ui::update_tooltip(a,L"");
    wait(20);
    std::printf("positioned=%d hover=%d resized=%d hidden=%d\n",positioned,hover,resized,!IsWindowVisible(tip));
    if(!hover || !resized || IsWindowVisible(tip)) return 16;
    if(!read(a).empty()) return 9;
    ui::update_tooltip(a,caption.c_str());
    if(read(a)!=caption) return 10;
    DestroyWindow(a);
    if(count()!=1 || read(b)!=L"Other") return 11;
    const auto cycle=[&] {
        auto button=make(5);
        ui::add_tooltip(button,L"First");
        ui::update_tooltip(button,L"Next");
        const bool valid=count()==2 && read(button)==L"Next";
        DestroyWindow(button);
        return valid && count()==1;
    };
    for(int i=0;i<20;++i) if(!cycle()) return 12;
    auto resources=[](DWORD flag){return int(GetGuiResources(GetCurrentProcess(),flag));};
    const auto gdi=resources(GR_GDIOBJECTS),user=resources(GR_USEROBJECTS);
    const auto privateBytes=[] {
        PROCESS_MEMORY_COUNTERS_EX m{};
        if(!K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof(m)))
            return SIZE_T{};
        return m.PrivateUsage;
    };
    stats={};
    constexpr int batches=10, perBatch=2000;
    for(int batch=0;batch<=batches;++batch) {
        const auto bytes=privateBytes();
        if(!bytes) return 22;
        std::printf("added=%u private_bytes=%zu\n",stats.added,bytes);
        if(batch<batches) for(int i=0;i<perBatch;++i) if(!cycle()) return 13;
    }
    const int dg=resources(GR_GDIOBJECTS)-gdi,du=resources(GR_USEROBJECTS)-user;
    std::printf("added=%u removed=%u gdi=%d user=%d\n",stats.added,stats.removed,dg,du);
    if(stats.added!=batches*perBatch || stats.removed!=stats.added) return 23;
    // A reparented child can outlive the original owner of its shared tooltip.
    const auto other=CreateWindowW(WC_STATICW,L"",WS_POPUP,0,0,140,80,nullptr,nullptr,nullptr,nullptr);
    if(!other) return 19;
    auto moved=CreateWindowW(WC_BUTTONW,L"Move",WS_CHILD|WS_VISIBLE,0,0,100,30,other,nullptr,nullptr,nullptr);
    ui::add_tooltip(moved,L"Previous");
    if(!SetParent(moved,host)) return 20;
    DestroyWindow(other);
    ui::update_tooltip(moved,L"Moved");
    if(count()!=2 || read(moved)!=L"Moved") return 21;
    DestroyWindow(moved);
    return !redundant && automatic==expected && dg<=0 && du<=0 && count()==1 && read(b)==L"Other" ? 0 : 14;
}
}
int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_WIN95_CLASSES};
    if(argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&init)) return 15;
    return run();
}
