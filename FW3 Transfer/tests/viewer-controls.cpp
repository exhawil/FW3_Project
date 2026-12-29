// Real viewer window and toolbar, no connection, input hook or hardware cursor movement.
#include "test-viewer.inc"
#include <oleacc.h>
#include <cstdio>
using namespace fw3::transfer;
using namespace fw3::transfer::remote;
#define require(x) do { if(!(x)){std::fprintf(stderr,"Failed at %d\n",__LINE__);return 1;} } while(false)
std::wstring read_name(HWND hwnd){
    IAccessible* obj{};
    if(FAILED(AccessibleObjectFromWindow(hwnd,OBJID_CLIENT,IID_PPV_ARGS(&obj))))return {};
    VARIANT self{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{};
    obj->get_accName(self,&name);
    std::wstring text(name?name:L"");
    SysFreeString(name);
    obj->Release();
    return text;
}


int main(){
    require(SUCCEEDED(OleInitialize(nullptr)));
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_STANDARD_CLASSES|ICC_WIN95_CLASSES};
    require(InitCommonControlsEx(&init));
    Viewer::State state;
    state.name=L"Device 1";
    auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW c{};
    c.hInstance=instance;c.lpszClassName=L"FW3ViewerControlTest";c.lpfnWndProc=Viewer::State::proc;
    require(RegisterClassW(&c));
    state.window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,c.lpszClassName,L"test",WS_POPUP,
        -30000,-30000,960,640,nullptr,nullptr,instance,&state);
    require(state.window);
    state.create_toolbar(instance);
    ShowWindow(state.window,SW_SHOWNOACTIVATE);
    auto name=read_name(state.window);
    require(name.find(L"Ctrl+Shift+F10")!=name.npos&&name.find(L"Ctrl+Shift+F12")!=name.npos);
    require(name.find(L"접속 확인 중")!=name.npos);
    state.connection=ConnectionPath::lan;
    state.show_input_status(InputStatus::hostNeedsElevation);
    name=read_name(state.window);
    require(name.find(L"관리자")!=name.npos&&name.find(L"일반 접속")!=name.npos);
    state.androidHost=true;
    state.show_input_status(InputStatus::rejected);
    require(read_name(state.window).find(L"접근성")!=name.npos);
    state.show_input_status(InputStatus::available);
    require(read_name(state.window).find(L"접근성")==name.npos);
    state.reveal_toolbar(true);
    auto view=read_name(state.viewButton);
    require(view.find(L"Ctrl+Shift+F10")!=name.npos);
    state.mode.view=View::guestDisplay;
    state.update_toolbar();
    require(read_name(state.viewButton).find(L"단독 가상 화면")!=name.npos);
    require(!read_name(state.fullscreenButton).empty()&&!read_name(state.minimizeButton).empty());
    require(read_name(state.closeButton).find(L"Ctrl+Shift+F12")!=name.npos);
    std::puts("PASS native MSAA names, shortcuts, mode, denied input and recovery");
    state.toolbarMenuOpen=true;
    state.reveal_toolbar(true);
    require(!state.timerPeriod&&state.revealAmount==positionScale);
    state.toolbarMenuOpen=false;
    SendMessageW(state.viewButton,WM_MOUSELEAVE,0,0);
    require(state.timerPeriod==hideDelay);
    const auto end=GetTickCount64()+1200;
    unsigned ticks=0;
    while(GetTickCount64()<end){
        const auto now=GetTickCount64();
        if(now>=end)break;
        MsgWaitForMultipleObjects(0,nullptr,FALSE,DWORD(end-now),QS_ALLINPUT);
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.hwnd==state.toolbar&&msg.message==WM_TIMER&&msg.wParam==toolbarTimer)++ticks;
            DispatchMessageW(&msg);
        }
    }
    std::printf("toolbar animation and hide timer messages=%u\n",ticks);
    require(!state.timerPeriod&&!state.revealAmount&&ticks>0&&ticks<=14);
    state.animations=false;
    state.reveal_toolbar(true);
    state.hideAfter=0;
    state.animate_toolbar();
    require(!state.timerPeriod&&!state.revealAmount);
    DestroyWindow(state.window);
    require(!state.window&&!state.toolbar);
    OleUninitialize();
    std::puts("PASS popup idle, button leave, animation, no-animation, teardown");
}
