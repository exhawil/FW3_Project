#include "runtime.hpp"
#include "Fw3Ui.hpp"
#include <shellapi.h>
#include <wrl.h>
#include <WebView2.h>
#include <thread>
#include <algorithm>
#include <memory>

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;
namespace ui=fw3::ui;
namespace {
HWND win,refresh,settings;
ui::Context context;
ui::Theme theme=ui::Theme::light;
bool busy=false,cpu=false;
bool ready=false;
Text selected=L"comfyui";
Text minimizeKey() {return L"minimize-"+selected;}
bool minimizeOnLaunch() {
    DWORD value=0,n=sizeof(value);
    return fw3::data::read(group,minimizeKey().c_str(),&value,n) && value==1;
}
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> web;
constexpr UINT update=WM_APP+5;

Text resource(int id) {
    auto res=FindResource(nullptr,MAKEINTRESOURCE(id),RT_RCDATA);
    auto data=static_cast<const char*>(LockResource(LoadResource(nullptr,res)));
    int n=SizeofResource(nullptr,res);
    Text s(n,0);
    s.resize(MultiByteToWideChar(CP_UTF8,0,data,n,s.data(),n));
    return s;
}
void send(const Text& msg) {
    if(web) web->PostWebMessageAsString(msg.c_str());
}
// Keep WebView glyphs in sync with the native FW3 toolbar at every DPI.
void sendIcons() {
    using I=ui::ToolIcon;
    const struct {const wchar_t* name; I glyph;} icons[]={
        {L"play",I::play},{L"stop",I::stop},{L"open",I::externalLink},
        {L"device",I::graphicsCard},{L"fast",I::sparkles},{L"mini",I::minimize},
        {L"convert",I::layerMerge},{L"source",I::files},{L"recipe",I::settings},
        {L"folder",I::folder},{L"output",I::picture},{L"checkpoints",I::database},
        {L"repair",I::shield},{L"reload",I::refresh},{L"install",I::download},
        {L"cpu",I::processor},{L"done",I::apply},{L"down",I::chevronDown},
        {L"system",I::terminal}
    };
    auto dc=CreateCompatibleDC(nullptr);
    if(!dc) return;
    Text message=L"icons|"+std::to_wstring(ui::toolIconPathSize)+L"|"+std::to_wstring(ui::metrics::commandIcon);
    for(auto& item:icons) {
        if(!ui::trace_tool_icon_path(dc,item.glyph)) continue;
        int n=GetPath(dc,nullptr,nullptr,0);
        if(n<=0) continue;
        std::vector<POINT> points(n);
        std::vector<BYTE> verbs(n);
        if(GetPath(dc,points.data(),verbs.data(),n)!=n) continue;
        message+=Text(L"|")+item.name+L"=";
        for(int i=0;i<n;++i) {
            auto op=verbs[i]&~PT_CLOSEFIGURE;
            message+=op==PT_MOVETO?L"M":op==PT_LINETO?L"L":L"C";
            int count=op==PT_BEZIERTO?3:1;
            for(int j=0;j<count && i+j<n;++j) {
                auto pt=points[i+j];
                message+=std::to_wstring(pt.x)+L" "+std::to_wstring(pt.y)+L" ";
            }
            i+=count-1;
            if(i<n && (verbs[i]&PT_CLOSEFIGURE)) message+=L"Z";
        }
    }
    DeleteDC(dc);
    send(message);
}
void showMode() {
    send(Text(L"mode|")+(cpu?L"cpu":L"auto")+(fastMode()?L"|fast":L"|standard")+(minimizeOnLaunch()?L"|1":L"|0"));
}
void appearance() {
    (void)context.update_resources(GetDpiForWindow(win),theme);
    context.apply_window_theme(win);
    context.set_font(refresh);
    context.set_font(settings);
    (void)ui::style_tool_button(refresh,context,ui::ToolIcon::refresh,ui::ToolLabel::iconOnly);
    (void)ui::style_tool_button(settings,context,ui::ToolIcon::settings,ui::ToolLabel::iconOnly);
    context.release_previous_fonts();
    InvalidateRect(win,nullptr,TRUE);
    const auto& p=context.colors();
    Text css=L"theme|body="+std::to_wstring(context.body_text_size())+L"px|title="+std::to_wstring(ui::metrics::titleText)+L"px";
    auto color=[&](const wchar_t* key,COLORREF c) {
        wchar_t hex[8];
        swprintf_s(hex,L"#%02x%02x%02x",GetRValue(c),GetGValue(c),GetBValue(c));
        css+=Text(L"|")+key+L"="+hex;
    };
    color(L"canvas",p.canvas);color(L"surface",p.surface);color(L"text",p.text);color(L"muted",p.muted);
    color(L"line",p.border);color(L"accent",p.accent);color(L"on",p.onAccent);
    color(L"positive",p.positive);color(L"error",p.error);
    send(css);
}
void layout() {
    RECT rc{};
    GetClientRect(win,&rc);
    int row=context.px(ui::metrics::toolbarRow),size=context.px(ui::metrics::toolbarButton);
    int pad=(row-size)/2;
    MoveWindow(settings,rc.right-size-pad,pad,size,size,TRUE);
    MoveWindow(refresh,rc.right-2*size-pad,pad,size,size,TRUE);
    rc.top=row;
    if(controller && rc.bottom>=row) controller->put_Bounds(rc);
}
void openPath(const Text& path) {
    if(reinterpret_cast<INT_PTR>(ShellExecute(win,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
        send(L"error|경로를 열 수 없습니다. 설치 상태를 확인하세요.");
}
void task(Text action) {
    if(busy) return;
    busy=true;
    EnableWindow(refresh,FALSE);
    send(action==L"models"?L"busy|모델 목록 확인 중":action.starts_with(L"convert ")?L"busy|모델 변환 준비 중":L"busy|상태 확인 중");
    std::thread([action] {
        auto post=[](Text msg,int done=0) {
            auto s=new Text(std::move(msg));
            if(!PostMessage(win,update,done,reinterpret_cast<LPARAM>(s))) delete s;
        };
        auto report=[&](int percent,const Text& stage,const Text& detail){
            post(L"progress|"+std::to_wstring(percent)+L"|"+stage+L"|"+detail);
        };
        Text message;
        bool launch=false;
        try {
            if(action!=L"ready" && !(action==L"scan" && !installed())) {
                auto preset=action==L"preset-cpu"?Preset::cpu:Preset::automatic;
                bool first=action.starts_with(L"preset-");
                message=perform(first?L"open":action==L"models"?L"catalog":action,report,preset);
                if(action==L"models") {
                    post(L"models|"+message);
                    message=message.empty()?L"지원하는 SDXL 원본을 checkpoints 폴더에 넣고 목록을 새로 고치세요.":L"원본과 같은 폴더에 변환본을 저장합니다.";
                }
                if(action.starts_with(L"convert ")) message=L"변환 완료 · "+message;
                launch=first || action==L"open";
                if(launch) {
                    report(100,L"ComfyUI",L"전용 창 여는 중");
                    if(openComfyWindow()) message=L"중지를 누르면 ComfyUI 서버와 전용 창이 함께 닫힙니다.";
                    else {launch=false;message=L"error|서버 실행 중 · 전용 창을 확인할 수 없습니다. 수동 접속 주소 127.0.0.1:8188";}
                }
            }
        } catch(const Text& e) {message=L"error|"+e;}
          catch(...) {message=L"error|파일 작업 실패 · 문서 폴더와 디스크 공간을 확인하세요.";}
        if(action.starts_with(L"convert ")) {
            try {post(L"models|"+perform(L"catalog",report));} catch(...) {}
        }
        try {
            bool ok=platform(),installedNow=installed(),live=launch || (installedNow && ok && running());
            Text state=Text(L"state|")+(ok?L"1":L"0")+(installedNow?L"|1":L"|0")+(live?L"|1":L"|0");
            if(installedNow) for(auto& id:apps()) state+=L"|"+id;
            post(state);
            if(message.empty()) {
                if(!ok) message=L"Windows 가상 머신 플랫폼을 켜고 재시작한 뒤 프리셋을 선택하세요.";
                else if(!installedNow) message=L"프리셋을 선택하면 설치 후 바로 실행합니다. 이미지 생성 모델은 별도입니다.";
                else message=live?L"ComfyUI 실행 중 · 127.0.0.1:8188":L"앱을 선택하면 실행 옵션과 설정을 확인할 수 있습니다.";
            }
        } catch(...) {message=L"error|FW3-WSL2 등록 경로를 확인하세요.";}
        post(message.starts_with(L"error|")?message:L"info|"+message,launch?2:action.starts_with(L"run ") && !message.starts_with(L"error|")?3:1);
    }).detach();
}
void menu() {
    HMENU m=CreatePopupMenu();
    auto item=[&](UINT id,const wchar_t* name,bool check=false,bool enabled=true) {
        AppendMenu(m,MF_STRING|(check?MF_CHECKED:0)|(enabled?0:MF_GRAYED),id,name);
    };
    item(10,L"밝은 테마",theme==ui::Theme::light);
    item(11,L"어두운 테마",theme==ui::Theme::dark);
    AppendMenu(m,MF_SEPARATOR,0,nullptr);
    item(16,L"데이터 폴더");
    item(17,L"실행 로그",false,GetFileAttributes((home()/L"launcher.log").c_str())!=INVALID_FILE_ATTRIBUTES);
    item(18,L"WebView2 라이선스");
    RECT r{};GetWindowRect(settings,&r);
    auto id=ui::track_popup_menu(context,m,TPM_RIGHTALIGN|TPM_RETURNCMD,r.right,r.bottom,win,
        {{16,ui::ToolIcon::folder}},settings);
    DestroyMenu(m);
    if(id==10 || id==11) {
        theme=id==10?ui::Theme::light:ui::Theme::dark;
        fw3::data::write(group,L"theme",&theme,sizeof(theme));
        appearance();
    } else if(id==16) openPath(home().wstring());
    else if(id==17) {
        auto log=home()/L"launcher.log";
        if(GetFileAttributes(log.c_str())==INVALID_FILE_ATTRIBUTES) send(L"info|아직 실행 기록이 없습니다.");
        else openPath(log.wstring());
    }
    else if(id==18) MessageBox(win,resource(103).c_str(),L"WebView2",MB_OK);

}
void command(const Text& s) {
    if(busy) return;
    if(s==L"ready") {appearance();sendIcons();task(s);return;}
    if(s.starts_with(L"select ")) {
        auto id=s.substr(7);
        auto list=apps();
        if(id==L"comfyui" || std::find(list.begin(),list.end(),id)!=list.end()) {
            selected=id;
            showMode();
        }
        return;
    }
    if(s==L"minimize 0" || s==L"minimize 1") {
        DWORD value=s.back()==L'1';
        if(!fw3::data::write(group,minimizeKey().c_str(),&value,sizeof(value))) send(L"error|설정을 저장할 수 없습니다.");
        showMode();
        return;
    }
    if(selected!=L"comfyui") {
        if(s==L"run "+selected) task(s);
        return;
    }
    if(s==L"preset-auto" || s==L"preset-cpu" || s==L"open") {task(s);return;}
    if(!ready) return;
    if(s==L"device auto" || s==L"device cpu" || s==L"mode fast" || s==L"mode standard") {
        const bool useCpu=s==L"device cpu";
        const DWORD fast=s==L"mode fast";
        const bool saved=s.starts_with(L"device ")?fw3::data::write(group,L"cpu",&useCpu,sizeof(useCpu)):
            fw3::data::write(group,L"fast",&fast,sizeof(fast));
        if(saved && s.starts_with(L"device ")) cpu=useCpu;
        showMode();
        send(saved?L"info|다음 ComfyUI 시작부터 적용됩니다. 실행 중이면 중지 후 다시 실행하세요.":L"error|설정을 저장할 수 없습니다.");
    } else if(s==L"folder-models" || s==L"folder-output" || s==L"folder-checkpoints") {
        openPath(Text(L"\\\\wsl.localhost\\FW3-WSL2\\home\\fw3\\ComfyUI\\")+
            (s==L"folder-output"?L"output":s==L"folder-models"?L"models":L"models\\checkpoints"));
    } else if(s==L"stop" || s==L"repair" || s==L"models" || s.starts_with(L"convert ")) task(s);
}
HRESULT webError() {
    MessageBox(win,L"Microsoft Edge WebView2 Runtime을 확인하세요.",group,MB_ICONERROR);
    PostMessage(win,WM_CLOSE,0,0);
    return E_FAIL;
}
HRESULT initView(HRESULT hr,ICoreWebView2Controller* view) {
    if(FAILED(hr) || !view) return webError();
    controller=view;
    controller->put_IsVisible(TRUE);
    if(FAILED(view->get_CoreWebView2(&web))) return webError();
    ComPtr<ICoreWebView2Settings> prefs;
    web->get_Settings(&prefs);
    prefs->put_AreDefaultContextMenusEnabled(FALSE);
    prefs->put_AreDevToolsEnabled(FALSE);
    prefs->put_IsZoomControlEnabled(FALSE);
    EventRegistrationToken token{};
    web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* a)->HRESULT {
            LPWSTR uri=nullptr;
            a->get_Uri(&uri);
            static bool initial=true;
            bool local=uri && (!wcscmp(uri,L"about:blank") || std::wstring_view(uri).starts_with(L"data:text/html"));
            a->put_Cancel(!initial || !local);
            initial=false;
            CoTaskMemFree(uri);
            return S_OK;
        }).Get(),&token);
    web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs* a)->HRESULT {
            LPWSTR raw=nullptr;
            if(FAILED(a->TryGetWebMessageAsString(&raw))) return S_OK;
            Text s=raw;CoTaskMemFree(raw);
            command(s);
            return S_OK;
        }).Get(),&token);
    layout();
    return web->NavigateToString(resource(102).c_str());
}
void startWeb() {
    auto dir=home()/L"WebView2";
    if(FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr,dir.c_str(),nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT hr,ICoreWebView2Environment* env)->HRESULT {
                if(FAILED(hr) || !env) return webError();
                return env->CreateCoreWebView2Controller(win,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(initView).Get());
            }).Get()))) webError();
}
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_CREATE: {
        win=hwnd;
        auto tool=[&](INT_PTR id,const wchar_t* label) {
            auto b=CreateWindow(L"BUTTON",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,0,0,hwnd,
                                reinterpret_cast<HMENU>(id),GetModuleHandle(nullptr),nullptr);
            ui::add_tooltip(b,label);
            return b;
        };
        refresh=tool(1,L"Linux 앱 새로 고침");
        settings=tool(2,L"설정");
        appearance();layout();startWeb();return 0;
    }
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={context.px(550),context.px(440)};return 0;
    case WM_DPICHANGED:
        appearance();ui::apply_dpi_rect(hwnd,*reinterpret_cast<RECT*>(lp));layout();return 0;
    case WM_SIZE:
        if(controller) controller->put_IsVisible(wp!=SIZE_MINIMIZED);
        layout();return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};auto dc=BeginPaint(hwnd,&ps);
        RECT r{};GetClientRect(hwnd,&r);
        ui::fill(dc,r,context.colors().canvas);
        r.bottom=context.px(ui::metrics::toolbarRow);
        ui::paint_toolbar(dc,r,context,{});
        r.left=context.px(ui::space::md);
        context.text(dc,r,L"앱 라이브러리",ui::Type::strong,context.colors().text);
        EndPaint(hwnd,&ps);return 0;
    }
    case WM_COMMAND:
        if(LOWORD(wp)==1) task(L"scan");
        if(LOWORD(wp)==2) menu();
        return 0;
    case update: {
        std::unique_ptr<Text> s(reinterpret_cast<Text*>(lp));
        if(s->starts_with(L"state|")) ready=s->starts_with(L"state|1|1|");
        if(wp) {
            busy=false;EnableWindow(refresh,TRUE);
            DWORD n=sizeof(cpu);fw3::data::read(group,L"cpu",&cpu,n);
            showMode();
        }
        send(*s);
        if((wp==2 || wp==3) && minimizeOnLaunch()) ShowWindow(hwnd,SW_MINIMIZE);
        return 0;
    }
    case WM_CLOSE:
        if(busy) {ShowWindow(hwnd,SW_MINIMIZE);return 0;}
        if(controller) controller->Close();
        web.Reset();controller.Reset();DestroyWindow(hwnd);return 0;
    case WM_DESTROY: PostQuitMessage(0);return 0;
    }
    return DefWindowProc(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    if(auto old=FindWindow(L"FW3WSL2Window",group)) {
        ShowWindow(old,SW_RESTORE);SetForegroundWindow(old);return 0;
    }
    (void)ui::enable_per_monitor_dpi();
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    InitCommonControls();
    DWORD n=sizeof(theme);
    fw3::data::read(group,L"theme",&theme,n);
    n=sizeof(cpu);fw3::data::read(group,L"cpu",&cpu,n);
    WNDCLASS wc{};
    wc.hInstance=instance;wc.lpszClassName=L"FW3WSL2Window";wc.lpfnWndProc=proc;
    wc.hIcon=LoadIcon(instance,MAKEINTRESOURCE(101));wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
    RegisterClass(&wc);
    auto dpi=GetDpiForSystem();
    auto hwnd=CreateWindow(wc.lpszClassName,group,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        CW_USEDEFAULT,CW_USEDEFAULT,ui::scale(952,dpi),ui::scale(720,dpi),nullptr,nullptr,instance,nullptr);
    if(!hwnd) return 1;
    ui::show_window(hwnd, group, show);
    MSG msg{};
    while(GetMessage(&msg,nullptr,0,0)>0) {TranslateMessage(&msg);DispatchMessage(&msg);}
    CoUninitialize();
    return 0;
}
