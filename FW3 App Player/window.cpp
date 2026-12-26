#include "settings.hpp"
#include "Fw3Ui.hpp"
#include "Fw3Data.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <thread>
#include <string>
#include <memory>
#include <algorithm>
#include <commctrl.h>

namespace ui=fw3::ui;
namespace fs=std::filesystem;
using S=std::wstring;
namespace {
constexpr wchar_t title[]=L"FW3 App Player";
constexpr UINT finished=WM_APP+1;
ui::Context ctx;
HWND buttons[14]{},launch{};
ui::ToolbarLayout bar;
bool full=false;
WINDOWPLACEMENT saved{sizeof(saved)};
int top=0;
fs::path root,cli;
bool busy=false;
S status;
bool configured(){
    return fs::exists(root/L"avd/FW3.ini")&&fs::exists(root/L"sdk/platform-tools/adb.exe")&&
        fs::exists(root/L"sdk/emulator/emulator.exe")&&
        fs::exists(root/L"sdk/system-images/android-35/google_apis_playstore/x86_64/system.img");
}
#include "host.hpp"
Device device;
INT_PTR CALLBACK settings(HWND w,UINT m,WPARAM a,LPARAM l){
    if(m==WM_INITDIALOG){
        auto& look=*reinterpret_cast<ui::DialogAppearance*>(l);
        look.apply(w,GetDpiForWindow(w));
        device.load(root);device.resolve(GetParent(w));
        for(auto name:{L"모니터에 맞춤",L"FHD  ·  1920 × 1080",L"QHD  ·  2560 × 1440",L"사용자 지정"})
            SendDlgItemMessageW(w,300,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
        SendDlgItemMessageW(w,300,CB_SETCURSEL,device.mode,0);
        for(int i=1;i<=6;i++){
            SetDlgItemInt(w,300+i,device.field(i),FALSE);
            ui::style_dialog_number(GetDlgItem(w,300+i),look.core,L"",Device::low[i],Device::high[i]);
            if(i<=2)EnableWindow(GetDlgItem(w,300+i),device.mode==3);
        }
        return TRUE;
    }
    if(m!=WM_COMMAND)return FALSE;
    if(LOWORD(a)==300&&HIWORD(a)==CBN_SELCHANGE){
        device.mode=int(SendDlgItemMessageW(w,300,CB_GETCURSEL,0,0));
        device.resolve(GetParent(w));
        for(int i=1;i<=2;i++){
            EnableWindow(GetDlgItem(w,300+i),device.mode==3);
            SetDlgItemInt(w,300+i,device.field(i),FALSE);
        }
        return TRUE;
    }
    if(LOWORD(a)==IDOK){
        for(int i=1;i<=6;i++){
            int v=int(GetDlgItemInt(w,300+i,nullptr,FALSE));
            if(v<Device::low[i]||v>Device::high[i]){
                S msg=std::to_wstring(Device::low[i])+L" ~ "+std::to_wstring(Device::high[i])+L" 범위로 입력하세요.";
                MessageBoxW(w,msg.c_str(),title,MB_ICONWARNING);SetFocus(GetDlgItem(w,300+i));return TRUE;
            }
            device.field(i)=v;
        }
        if(!device.save(root)){MessageBoxW(w,L"설정 저장 실패",title,MB_ICONERROR);return TRUE;}
    }else if(LOWORD(a)!=IDCANCEL)return FALSE;
    EndDialog(w,LOWORD(a));return TRUE;
}
void labels(){
    bool ready=configured();
    SetWindowTextW(launch,ready?L"Android 시작":L"도구 설치");
    ShowWindow(launch,host.attached()||busy?SW_HIDE:SW_SHOWNA);
    for(int i=0;i<14;i++)EnableWindow(buttons[i],!busy&&(i==0||(ready&&(i<3||i>=12||host.attached()))));
}
void layout(HWND w){
    RECT r{};GetClientRect(w,&r);
    if(!buttons[13]||IsIconic(w))return;
    using namespace ui::metrics;
    int right=MulDiv(r.right,96,GetDpiForWindow(w)),b=toolbarButton,t=(toolbarRow-b)/2;
    if(!full){
        ui::place(buttons[2],ctx.rect(6,t,6+b,t+b));
        ui::place(buttons[13],ctx.rect(right-6-b,t,right-6,t+b));
        bar.place(ctx.rect(10+b,t,right-b-10,t+b),{
           {{buttons[0],b},{buttons[1],b},{buttons[7],b}},
           {{buttons[4],b},{buttons[5],b},{buttons[6],b}},
           {{buttons[8],b},{buttons[12],b}},
           {{buttons[9],b},{buttons[10],b},{buttons[11],b}},
           {{buttons[3],b}}},6,right-6);
    }
    top=full?0:ctx.px(toolbarRow*int(bar.rows()));
    r.top=top;
    if(launch){
        int x=(r.right-ctx.px(164))/2,y=(r.bottom+top)/2-ctx.px(48);
        MoveWindow(launch,x,y,ctx.px(164),ctx.px(36),TRUE);
    }
    host.fit(r);
    InvalidateRect(w,nullptr,FALSE);
}
void toggle(HWND w){
    full=!full;
    for(auto b:buttons)ShowWindow(b,full?SW_HIDE:SW_SHOWNA);
    if(full){
        GetWindowPlacement(w,&saved);
        MONITORINFO info{sizeof(info)};GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&info);
        auto r=info.rcMonitor;
        SetWindowLongPtrW(w,GWL_STYLE,WS_VISIBLE|WS_POPUP|WS_CLIPCHILDREN);
        SetWindowPos(w,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED);
    }else{
        SetWindowLongPtrW(w,GWL_STYLE,WS_VISIBLE|WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN);
        SetWindowPlacement(w,&saved);
        SetWindowPos(w,nullptr,0,0,0,0,SWP_NOZORDER|SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED);
    }
    layout(w);
}
void appearance(HWND w){
    DWORD light=1,len=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&len);
    (void)ctx.update_resources(GetDpiForWindow(w),light?ui::Theme::light:ui::Theme::dark);
    ctx.apply_window_theme(w);
    for(auto b:buttons)if(b)ctx.set_font(b);
    if(launch)ctx.set_font(launch);
    ctx.release_previous_fonts();layout(w);InvalidateRect(w,nullptr,TRUE);
}
S execute(const S& args,S success){
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE rd{},wr{};
    if(!CreatePipe(&rd,&wr,&sa,0))return L"명령을 준비할 수 없습니다.";
    SetHandleInformation(rd,HANDLE_FLAG_INHERIT,0);
    STARTUPINFOW si{sizeof(si)};si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdOutput=si.hStdError=wr;
    PROCESS_INFORMATION p{};
    S line=L"\""+cli.native()+L"\" "+args;
    bool ok=CreateProcessW(cli.c_str(),line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,root.c_str(),&si,&p)!=FALSE;
    CloseHandle(wr);
    if(!ok){CloseHandle(rd);return L"fw3player.exe 실행 실패";}
    CloseHandle(p.hThread);
    std::string output;
    char buf[512];DWORD n=0;
    while(ReadFile(rd,buf,sizeof(buf),&n,nullptr)&&n)if(output.size()<8192)output.append(buf,n);
    CloseHandle(rd);
    WaitForSingleObject(p.hProcess,INFINITE);
    DWORD result=1;GetExitCodeProcess(p.hProcess,&result);CloseHandle(p.hProcess);
    if(!result)return success;
    S text(output.size(),0);
    text.resize(MultiByteToWideChar(CP_UTF8,0,output.data(),int(output.size()),text.data(),int(text.size())));
    while(!text.empty()&&iswspace(text.back()))text.pop_back();
    return text.empty()?L"Android 명령 실패":text;
}
void run(HWND w,S args,S progress,S success){
    if(busy)return;
    busy=true;labels();status=progress;InvalidateRect(w,nullptr,TRUE);
    std::thread([=]{
        auto message=std::make_unique<S>(execute(args,success));
        if(PostMessageW(w,finished,0,reinterpret_cast<LPARAM>(message.get())))message.release();
    }).detach();
}
void install(HWND w,const S& file){
    if(file.empty()||busy)return;
    if(_wcsicmp(fs::path(file).extension().c_str(),L".apk")||file.find(L'"')!=S::npos){
        status=L"APK 파일 한 개를 선택하세요.";InvalidateRect(w,nullptr,TRUE);return;
    }
    run(w,L"install \""+file+L"\"",L"Android에서 APK 설치 중…",L"설치 완료 · Android 앱 목록에서 실행하세요.");
}
void choose(HWND w){
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg))))return;
    const COMDLG_FILTERSPEC filter{L"Android 앱 패키지",L"*.apk"};
    dlg->SetFileTypes(1,&filter);dlg->SetTitle(L"APK 설치");
    dlg->SetOptions(FOS_FILEMUSTEXIST|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR);
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR path{};
    if(SUCCEEDED(dlg->Show(w))&&SUCCEEDED(dlg->GetResult(&item))&&SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){
        S file(path);CoTaskMemFree(path);install(w,file);
    }
}
void command(HWND w,int id){
    if(busy)return;
    if(!configured()){
        if(MessageBoxW(w,L"Google Android SDK 약관에 동의하고 Android 15와 Google Play를 설치하시겠습니까?\n\nhttps://developer.android.com/studio/terms\n\n다운로드 약 2.2GB · 설치 중 여유 공간 7GB 권장",title,MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)==IDYES)
            run(w,L"setup --accept-sdk-license",L"Google Android 도구 다운로드 및 설치 중…",L"설치 완료");
        return;
    }
    if(id==3){choose(w);return;}
    if(id==13){toggle(w);return;}
    if(id==14){
        ui::DialogAppearance look(ctx.theme());
        DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(201),w,settings,reinterpret_cast<LPARAM>(&look));
        return;
    }
    const wchar_t* ops[]={L"start",L"play",L"",L"stop",L"back",L"home",L"recent",L"apps",L"rotate",L"quieter",L"mute",L"louder"};
    if(id>=1&&id<=12)run(w,ops[id-1],L"Android 연결 중…",id==4?L"기기가 꺼졌습니다.":L"");
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:{
        const wchar_t* names[]={L"Android 시작",L"Play 스토어",L"APK 설치",L"기기 끄기",L"뒤로",L"홈",L"최근 앱",L"앱 목록",L"화면 회전",L"음량 줄이기",L"음소거 전환",L"음량 높이기",L"전체 화면 (F11)",L"기기 설정"};
        using I=ui::ToolIcon;
        const I icons[]={I::play,I::externalLink,I::download,I::stop,I::previous,I::home,I::tiles,I::grid,I::rotateRight,I::minimize,I::volumeMuted,I::add,I::fullscreen,I::settings};
        appearance(w);
        for(int i=0;i<14;i++){
            auto b=buttons[i]=CreateWindowW(L"BUTTON",names[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,0,0,0,0,w,
                reinterpret_cast<HMENU>(INT_PTR(i+1)),GetModuleHandleW(nullptr),nullptr);
            if(!b||!ui::style_tool_button(b,ctx,icons[i],ui::ToolLabel::iconOnly))return -1;
            ctx.set_font(b);ui::add_tooltip(b,names[i]);
        }
        launch=CreateWindowW(L"BUTTON",L"Android 시작",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,w,
            reinterpret_cast<HMENU>(101),GetModuleHandleW(nullptr),nullptr);
        if(!launch||!ui::style_button(launch,ui::Button::primary,I::play))return -1;
        ctx.set_font(launch);
        bar.attach_file(w,ctx,(root/L"toolbar.dat").c_str());
        DragAcceptFiles(w,TRUE);layout(w);labels();
        status=configured()?L"APK 파일을 여기에 끌어 놓으세요.":L"시작 버튼을 눌러 Android 도구를 설치하세요.";
        SetTimer(w,1,500,nullptr);
        return 0;
    }
    case WM_TIMER:if(wp==1){
        if(!host.screen&&!busy&&!FindWindowW(nullptr,L"Android Emulator - FW3:5576"))return 0;
        bool was=host.attached();
        if(!was){
            bool lost=host.screen!=nullptr;
            host.attach(w);
            if(host.attached()||lost){if(lost&&full)toggle(w);layout(w);labels();}
        }else{
            if(IsWindowVisible(host.tools))host.hideTools();
            host.center(w,top);
        }
        return 0;
    }break;
    case WM_ACTIVATE:
        if(LOWORD(wp)==WA_INACTIVE)UnregisterHotKey(w,1);
        else RegisterHotKey(w,1,MOD_NOREPEAT,VK_F11);
        break;
    case WM_HOTKEY:if(wp==1)toggle(w);return 0;
    case WM_GETMINMAXINFO:{
        auto p=reinterpret_cast<MINMAXINFO*>(lp);p->ptMinTrackSize={ctx.px(360),ctx.px(260)};return 0;
    }
    case WM_CLOSE:
        if(full)toggle(w);
        UnregisterHotKey(w,1);host.detach();DestroyWindow(w);return 0;
    case WM_COMMAND:if(HIWORD(wp)==BN_CLICKED)command(w,LOWORD(wp)==101?1:LOWORD(wp));return 0;
    case WM_DROPFILES:{
        auto drop=reinterpret_cast<HDROP>(wp);wchar_t path[32768]{};
        if(DragQueryFileW(drop,0xffffffff,nullptr,0)==1)DragQueryFileW(drop,0,path,32768);
        DragFinish(drop);install(w,path);return 0;
    }
    case finished:{
        std::unique_ptr<S> text(reinterpret_cast<S*>(lp));status=*text;busy=false;
        labels();InvalidateRect(w,nullptr,TRUE);
        if((host.attached()&&!status.empty())||status.size()>62||status.find(L'\n')!=S::npos)MessageBoxW(w,status.c_str(),title,MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    case WM_DRAWITEM:if(ui::draw_button(ctx,*reinterpret_cast<DRAWITEMSTRUCT*>(lp)))return TRUE;break;
    case WM_SETTINGCHANGE:case WM_THEMECHANGED:appearance(w);return 0;
    case WM_DPICHANGED:{
        auto r=reinterpret_cast<RECT*>(lp);SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);appearance(w);return 0;
    }
    case ui::toolbar_rows_changed:case WM_SIZE:layout(w);return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);
        auto& c=ctx.colors();ui::fill(dc,ps.rcPaint,c.surface);SetBkMode(dc,TRANSPARENT);
        RECT r{};GetClientRect(w,&r);r.bottom=top;
        if(top){ui::paint_toolbar(dc,r,ctx,{});bar.paint(dc);}
        GetClientRect(w,&r);r.top=top;
        if(!busy)r.top+=ctx.px(30);
        if(!host.attached())ctx.text(dc,r,status.c_str(),ui::Type::body,c.muted,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        EndPaint(w,&ps);return 0;
    }
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE h,HINSTANCE,PWSTR,int show){
    (void)ui::enable_per_monitor_dpi();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);InitCommonControls();
    if(auto old=FindWindowW(L"FW3AppPlayer",nullptr)){ShowWindow(old,SW_RESTORE);SetForegroundWindow(old);return 0;}
    root=fw3::data::directory(title);
    if(root.empty())return 1;
    fs::create_directories(root);
    wchar_t file[32768]{};GetModuleFileNameW(nullptr,file,32768);
    cli=fs::path(file).parent_path()/L"fw3player.exe";
    WNDCLASSW cls{};cls.hInstance=h;cls.lpszClassName=L"FW3AppPlayer";cls.lpfnWndProc=proc;
    cls.hIcon=LoadIconW(h,MAKEINTRESOURCEW(101));cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
    auto dpi=GetDpiForSystem();constexpr DWORD style=WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN;
    RECT r{0,0,ui::scale(960,dpi),ui::scale(576,dpi)};AdjustWindowRectExForDpi(&r,style,FALSE,0,dpi);
    auto w=CreateWindowW(cls.lpszClassName,title,style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,h,nullptr);
    if(!w)return 1;
    ui::show_window(w,L"FW3 App Player - Android",show);
    MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0)if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    CoUninitialize();return 0;
}
