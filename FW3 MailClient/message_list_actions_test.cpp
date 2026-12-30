#include "message_list.hpp"
#include <algorithm>
#include <cstdio>
#include <cwchar>

namespace {
namespace ui=fw3::ui;
using Action=mail::MessageListAction;
struct Commands {
    int flags{},trash{};
    static LRESULT CALLBACK receive(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref) {
        if (m==mail::messageListAction) {
            auto& actions=*reinterpret_cast<Commands*>(ref);
            if (Action(a)==Action::flag) ++actions.flags;
            if (Action(a)==Action::trash) ++actions.trash;
            return 0;
        }
        return DefSubclassProc(w,m,a,b);
    }
};

int check(UINT dpi,ui::Theme theme) {
    ui::Context core;
    if (!core.update_resources(dpi,theme)) return 2;
    mail::MessageListRow row{L"테스트",L"제목",L"오전 9:00"};
    mail::MessageList model;
    Commands commands;
    const auto host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,800,400,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    struct Owner { HWND w; ~Owner(){if(w) DestroyWindow(w);} } owner{host};
    if (!host || !SetWindowSubclass(host,Commands::receive,1,reinterpret_cast<DWORD_PTR>(&commands))) return 3;
    const auto list=model.create(host,core,1,[&](int){return &row;});
    if (!list) return 4;
    model.appearance();
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const int size=core.px(24);
    const int middle=core.px(ui::details_header_height(core))+core.px(MulDiv(
        std::max(48,2*(core.body_text_size()+4)+14),115,100))/2;
    for (int width:{184,360}) {
        ui::place(list,{0,0,core.px(width),core.px(160)});
        const int edge=core.px(width)-core.px(12);
        const int right=edge-core.px(2);
        for (int count:{1,100,1}) {
            model.replace({{"test",L"오늘",count}},0,false,false,false,{});
            RedrawWindow(host,nullptr,nullptr,RDW_UPDATENOW|RDW_ALLCHILDREN);
            const auto thumb=ChildWindowFromPointEx(list,{edge,middle},CWP_SKIPINVISIBLE);
            if (count==1 ? thumb!=list : !thumb || thumb==list) return 5;
            for (int y:{middle-size,middle-1,middle,middle+size-1}) {
                for (int x:{right-size,right-size/2,right-1,right}) {
                    if (ChildWindowFromPointEx(list,{x,y},CWP_SKIPINVISIBLE)!=list) return 6;
                    commands={};
                    const auto pt=MAKELPARAM(x,y);
                    SendMessageW(list,WM_MOUSEMOVE,0,pt);
                    SendMessageW(list,WM_LBUTTONDOWN,MK_LBUTTON,pt);
                    SendMessageW(list,WM_LBUTTONUP,0,pt);
                    if (commands.flags!=(x<right && y<middle) || commands.trash!=(x<right && y>=middle)) return 7;
                }
            }
        }
    }
    std::printf("dpi=%u theme=%d commands=96\n",dpi,int(theme));
    return 0;
}
}

int wmain(int argc,wchar_t** argv) {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_WIN95_CLASSES};
    if (argc!=2 || wcscmp(argv[1],L"--window") || !InitCommonControlsEx(&init)) return 1;
    for (auto theme:{ui::Theme::light,ui::Theme::dark})
        for (UINT dpi:{96u,120u,144u,192u})
            if (const auto result=check(dpi,theme)) return result;
    return 0;
}
