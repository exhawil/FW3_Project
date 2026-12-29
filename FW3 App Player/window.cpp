#include <winsock2.h>
#include "settings.hpp"
#include "Fw3Ui.hpp"
#include "Fw3Data.hpp"
#include "Fw3AppLaunch.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <thread>
#include <future>
#include <sstream>
#include <vector>
#include <string>
#include <memory>
#include <algorithm>
#include <commctrl.h>

namespace ui=fw3::ui;
namespace fs=std::filesystem;
using S=std::wstring;
#include "app_identity.hpp"
namespace {
S appPackage,appName;
bool appSeen=false;
constexpr UINT appVisible=WM_APP+35;
constexpr ULONG_PTR switchWindow=0x46573332;
constexpr UINT desktopMenu=0x1A10,playerMenu=0x1A20,fullscreenMenu=0x1A30;
const wchar_t* title=L"FW3 App Player";
constexpr UINT finished=WM_APP+1;
ui::Context ctx;
HWND buttons[14]{},launch{},alternate{};
ui::ToolbarLayout bar;
bool full=false;
WINDOWPLACEMENT saved{sizeof(saved)};
int top=0;
fs::path root,cli;
bool busy=false,bootSplash=false,draggingSize=false,switchingFullscreen=false;
bool closePending=false,stopping=false;
HWND bootBar{};
constexpr unsigned bootCount=static_cast<unsigned>(BootStep::finish);
unsigned bootIndex{};
S bootLast;
void progressStep(HWND w,WPARAM step){
    if(!bootSplash||step<=bootIndex||step>bootCount)return;
    bootIndex=static_cast<unsigned>(step);
    SendMessageW(bootBar,PBM_SETPOS,step,0);
    RECT r{};GetClientRect(w,&r);
    auto mid=(r.bottom+top)/2;
    r.top=mid+ctx.px(62);r.bottom=mid+ctx.px(94);
    InvalidateRect(w,&r,FALSE);
}
HICON bootIcon{};
void updateBootStyle(){
    if(!bootBar)return;
    ui::style_progress(ctx,bootBar,L"FW3 Android 시작 진행률");
    const int size=ctx.px(72);
    bootIcon=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),
        IMAGE_ICON,size,size,LR_SHARED));
}
void paintBoot(HDC dc,const RECT& r){
    const auto mid=(r.top+r.bottom)/2;
    const wchar_t* stages[]={L"",L"기기 준비",L"에뮬레이터 실행",L"Android 연결",L"시스템 부팅",L"입력 준비",bootLast.c_str()};
    auto caption=S(stages[bootIndex])+L"   "+std::to_wstring(bootIndex)+L" / "+std::to_wstring(bootCount);
    ctx.text(dc,{0,mid+ctx.px(63),r.right,mid+ctx.px(91)},caption.c_str(),ui::Type::caption,
        ctx.colors().muted,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
    const int size=ctx.px(72);
    if(bootIcon)DrawIconEx(dc,(r.right-size)/2,mid-ctx.px(76),bootIcon,size,size,0,nullptr,DI_NORMAL);
    ctx.text(dc,{0,mid+ctx.px(5),r.right,mid+ctx.px(39)},L"FW3 Android",
        ui::Type::title,ctx.colors().text,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
}
S status;
bool configured(){
    return fs::exists(root/avdIndex())&&fs::exists(root/L"sdk/platform-tools/adb.exe")&&
        fs::exists(root/L"sdk/emulator/emulator.exe")&&
        (lab||fs::exists(root/L"sdk/system-images/android-35/google_apis_playstore/x86_64/system.img"));
}
#include "host.hpp"
#include "lab/channel.hpp"
#include "fullscreen.hpp"
#include "wheel.hpp"
Device device;
INT_PTR CALLBACK settings(HWND w,UINT m,WPARAM a,LPARAM l){
    if(m==WM_INITDIALOG){
        auto& look=*reinterpret_cast<ui::DialogAppearance*>(l);
        look.apply(w,GetDpiForWindow(w));
        device.load(profile(root));device.resolve(GetParent(w));
        CheckDlgButton(w,309,device.screenKeyboard?BST_CHECKED:BST_UNCHECKED);
        for(auto label:{L"한 칸씩",L"스와이프"})
            SendDlgItemMessageW(w,308,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
        SendDlgItemMessageW(w,308,CB_SETCURSEL,device.discrete?0:1,0);
        for(int value:Device::speeds){
            S label=std::to_wstring(value)+L"%";
            if(value==10)label+=L"  (기본)";
            auto index=SendDlgItemMessageW(w,307,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if(value==device.wheelPercent)SendDlgItemMessageW(w,307,CB_SETCURSEL,index,0);
        }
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
        auto index=SendDlgItemMessageW(w,307,CB_GETCURSEL,0,0);
        device.discrete=SendDlgItemMessageW(w,308,CB_GETCURSEL,0,0)==0;
        if(index>=0&&size_t(index)<std::size(Device::speeds))device.wheelPercent=Device::speeds[index];
        device.screenKeyboard=IsDlgButtonChecked(w,309)==BST_CHECKED;
        if(!device.save(profile(root))){MessageBoxW(w,L"설정 저장 실패",title,MB_ICONERROR);return TRUE;}
        wheel.speed=device.wheelPercent;
        wheel.discrete=device.discrete;
        wheel.filter(wheel.homeActive);
    }else if(LOWORD(a)!=IDCANCEL)return FALSE;
    EndDialog(w,LOWORD(a));return TRUE;
}
void labels(){
    if(!appPackage.empty()){
        ShowWindow(launch,SW_HIDE);ShowWindow(alternate,SW_HIDE);
        for(auto b:buttons)ShowWindow(b,SW_HIDE);
        return;
    }
    bool ready=configured();
    SetWindowTextW(launch,lab?L"AOSP 시작":ready?L"Google Play 시작":L"도구 설치");
    ShowWindow(alternate,host.attached()||busy||(!lab&&!fs::exists(root/L"avd/FW3Lab.ini"))?SW_HIDE:SW_SHOWNA);
    ShowWindow(launch,host.attached()||busy?SW_HIDE:SW_SHOWNA);
    for(int i=0;i<14;i++)EnableWindow(buttons[i],!busy&&(i==0||(ready&&(i<3||i>=12||host.attached()))));
}
void layout(HWND w){
    RECT r{};GetClientRect(w,&r);
    if(!buttons[13]||IsIconic(w))return;
    using namespace ui::metrics;
    int right=MulDiv(r.right,96,GetDpiForWindow(w)),b=toolbarButton,t=(toolbarRow-b)/2;
    if(!full&&appPackage.empty()){
        ui::place(buttons[2],ctx.rect(6,t,6+b,t+b));
        ui::place(buttons[13],ctx.rect(right-6-b,t,right-6,t+b));
        bar.place(ctx.rect(10+b,t,right-b-10,t+b),{
           {{buttons[0],b},{buttons[1],b},{buttons[7],b}},
           {{buttons[4],b},{buttons[5],b},{buttons[6],b}},
           {{buttons[8],b},{buttons[12],b}},
           {{buttons[9],b},{buttons[10],b},{buttons[11],b}},
           {{buttons[3],b}}},6,right-6);
    }
    top=full||!appPackage.empty()?0:ctx.px(toolbarRow*int(bar.rows()));
    r.top=top;
    if(launch){
        int width=ctx.px(160),gap=ctx.px(8),height=ctx.px(36);
        bool pair=alternate&&(GetWindowLongPtrW(alternate,GWL_STYLE)&WS_VISIBLE);
        int x=(r.right-(pair?2*width+gap:width))/2,y=(r.bottom+top)/2-ctx.px(48);
        MoveWindow(launch,x,y,width,height,TRUE);
        if(pair)MoveWindow(alternate,x+width+gap,y,width,height,TRUE);
    }
    if(bootSplash){
        const int width=std::min<int>(ctx.px(212),r.right);
        MoveWindow(bootBar,(r.right-width)/2,(r.top+r.bottom)/2+ctx.px(54),width,ctx.px(6),TRUE);
    }
    host.fit(w,r,bootSplash,draggingSize);
    fullscreenBar.layout(w);
    InvalidateRect(w,nullptr,FALSE);
}
void toggle(HWND w){
    if(!bootSplash)host.beginTransition(w);
    switchingFullscreen=true;
    full=!full;
    for(auto b:buttons)ShowWindow(b,full||!appPackage.empty()?SW_HIDE:SW_SHOWNA);
    if(full){
        GetWindowPlacement(w,&saved);
        MONITORINFO info{sizeof(info)};GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&info);
        auto r=info.rcMonitor;
        SetWindowLongPtrW(w,GWL_STYLE,WS_VISIBLE|WS_POPUP|WS_MINIMIZEBOX|WS_CLIPCHILDREN);
        SetWindowPos(w,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED);
    }else{
        SetWindowLongPtrW(w,GWL_STYLE,WS_VISIBLE|WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN);
        SetWindowPlacement(w,&saved);
        SetWindowPos(w,nullptr,0,0,0,0,SWP_NOZORDER|SWP_NOMOVE|SWP_NOSIZE|SWP_FRAMECHANGED);
    }
    switchingFullscreen=false;
    layout(w);
}
void appearance(HWND w){
    DWORD light=1,len=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&len);
    (void)ctx.update_resources(GetDpiForWindow(w),light?ui::Theme::light:ui::Theme::dark);
    ctx.apply_window_theme(w);
    for(auto b:buttons)if(b)ctx.set_font(b);
    if(launch)ctx.set_font(launch);
    if(alternate)ctx.set_font(alternate);
    updateBootStyle();
    ctx.release_previous_fonts();layout(w);InvalidateRect(w,nullptr,TRUE);
}
S execute(const S& args,S success){
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE rd{},wr{};
    if(!CreatePipe(&rd,&wr,&sa,0))return L"명령을 준비할 수 없습니다.";
    HANDLE input=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
    PROCESS_INFORMATION p{};
    S line=fw3::app::quote(cli.native())+L" "+(lab?L"--lab ":L"")+args;
    bool ok=input!=INVALID_HANDLE_VALUE && SetHandleInformation(rd,HANDLE_FLAG_INHERIT,0) &&
        fw3::app::launch_cli_command(cli,std::move(line),input,wr,wr,p,CREATE_NO_WINDOW,root.c_str());
    if(input!=INVALID_HANDLE_VALUE)CloseHandle(input);
    CloseHandle(wr);
    if(!ok){CloseHandle(rd);return L"fw3player.exe 실행 실패";}
    CloseHandle(p.hThread);
    std::string output;
    constexpr size_t limit=1024*1024;
    char buf[8192];DWORD n=0;
    // Drain even after reaching the diagnostic limit so the child cannot block on a full pipe.
    while(ReadFile(rd,buf,sizeof(buf),&n,nullptr)&&n)
        if(output.size()<limit)output.append(buf,(std::min)(size_t(n),limit-output.size()));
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
    stopping=lab&&args==L"stop";
    // Keep the window alive until the emulator finishes flushing its snapshot.
    HANDLE vm=stopping&&host.attached()?OpenProcess(SYNCHRONIZE,FALSE,host.pid):nullptr;
    busy=true;labels();status=progress;
    bootSplash=lab&&!host.attached()&&(args==L"start"||args.starts_with(L"install ")||args.starts_with(L"run "));
    if(bootSplash){
        layout(w);
        ShowWindow(bootBar,SW_SHOWNA);
        bootLast=args==L"start"?L"홈 진입":args.starts_with(L"install ")?L"APK 설치":L"앱 실행";
        bootIndex=0;
        progressStep(w,static_cast<WPARAM>(BootStep::prepare));
    }
    InvalidateRect(w,nullptr,TRUE);
    std::thread([=]{
        auto message=std::make_unique<S>(execute(args,success));
        if(vm){
            if(*message==success&&WaitForSingleObject(vm,45000)!=WAIT_OBJECT_0)
                *message=L"AOSP 종료를 확인하지 못했습니다. 잠시 후 다시 시도하세요.";
            CloseHandle(vm);
        }
        if(PostMessageW(w,finished,lab&&(args==L"start"||args.starts_with(L"install ")||args.starts_with(L"run ")),reinterpret_cast<LPARAM>(message.get())))message.release();
    }).detach();
}
void install(HWND w,const S& file){
    if(file.empty()||busy)return;
    if(_wcsicmp(fs::path(file).extension().c_str(),L".apk")||file.find(L'"')!=S::npos){
        status=L"APK 파일 한 개를 선택하세요.";InvalidateRect(w,nullptr,TRUE);return;
    }
    run(w,L"install \""+file+L"\"",L"Android에서 APK 설치 중…",lab?L"AOSP에 설치했습니다. 홈 또는 앱 목록에서 실행하세요.":L"Google Play 기기에 설치했습니다. 홈 또는 앱 목록에서 실행하세요.");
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
    if(id==102){
        auto gui=cli.parent_path()/L"FW3AppPlayer.exe";
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(w,L"open",gui.c_str(),lab?L"--play-start":L"--aosp-start",nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(w,L"다른 기기 창을 열 수 없습니다.",title,MB_ICONERROR);
        return;
    }
    if(!configured()){
        if(lab){MessageBoxW(w,L"AOSP 기기를 먼저 준비하세요.",title,MB_ICONINFORMATION);return;}
        if(MessageBoxW(w,L"Google Android SDK 약관에 동의하고 Android 15와 Google Play를 설치하시겠습니까?\n\nhttps://developer.android.com/studio/terms\n\n다운로드 약 2.2GB · 설치 중 여유 공간 7GB 권장",title,MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)==IDYES)
            run(w,L"setup --accept-sdk-license",L"Google Android 도구 다운로드 및 설치 중…",L"설치 완료");
        return;
    }
    if(id==3){choose(w);return;}

    if(id==13){toggle(w);return;}
    if(id==14){
        ui::DialogAppearance look(ctx.theme());
        if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(201),w,settings,reinterpret_cast<LPARAM>(&look))==IDOK&&host.attached())
            run(w,L"keyboard apply",L"",L"");
        return;
    }
    const wchar_t* ops[]={L"start",lab?L"run com.android.settings":L"play",L"",L"stop",L"back",L"home",L"recent",L"apps",L"rotate",L"quieter",L"mute",L"louder"};
    if(lab&&(id==5||id==6||id==8||(id>=10&&id<=12))){
        S op=ops[id-1];
        std::string cmd;
        for(auto c:op)cmd+=char(c);
        if(channel.write(cmd))return;
    }
    if(id>=1&&id<=12)run(w,ops[id-1],L"Android 연결 중…",id==4?L"기기가 꺼졌습니다.":L"");
}
// Some overlays already own Alt+F10. Only intercept that chord while playing.
HHOOK homeHook{};
HWND homeOwner{};
bool homePressed=false;
LRESULT CALLBACK homeKey(int code,WPARAM msg,LPARAM data){
    if(code==HC_ACTION&&homeOwner&&host.attached()&&GetForegroundWindow()==homeOwner){
        const auto& key=*reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        if(key.vkCode==VK_F10){
            if(homePressed){
                if(key.flags&LLKHF_UP)homePressed=false;
                return 1;
            }
            if(msg==WM_SYSKEYDOWN&&(key.flags&LLKHF_ALTDOWN)&&
               !((GetAsyncKeyState(VK_CONTROL)|GetAsyncKeyState(VK_SHIFT)|
                  GetAsyncKeyState(VK_LWIN)|GetAsyncKeyState(VK_RWIN))&0x8000)){
                homePressed=true;
                PostMessageW(homeOwner,WM_HOTKEY,2,MAKELPARAM(MOD_ALT,VK_F10));
                return 1;
            }
        }
    }
    return CallNextHookEx(nullptr,code,msg,data);
}
void releaseKeys(HWND w){
    UnregisterHotKey(w,1);
    UnregisterHotKey(w,2);
    if(homeHook)UnhookWindowsHookEx(homeHook);
    homeHook=nullptr;homeOwner=nullptr;homePressed=false;
}
void openPlayer(HWND w){
    auto exe=cli.parent_path()/L"FW3AppPlayer.exe";
    if(reinterpret_cast<INT_PTR>(ShellExecuteW(w,L"open",exe.c_str(),L"--aosp",nullptr,SW_SHOWNORMAL))<=32)
        MessageBoxW(w,L"App Player를 열지 못했습니다.",title,MB_ICONERROR);
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:{
        if(!appPackage.empty()){
            auto menu=GetSystemMenu(w,FALSE);
            InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,desktopMenu,L"바탕 화면에 바로가기 만들기");
            InsertMenuW(menu,1,MF_BYPOSITION|MF_STRING,playerMenu,L"FW3 App Player로 전환");
            InsertMenuW(menu,2,MF_BYPOSITION|MF_STRING,fullscreenMenu,L"전체 화면 전환\tF11");
            InsertMenuW(menu,3,MF_BYPOSITION|MF_SEPARATOR,0,nullptr);
        }
        device.load(profile(root));wheel.speed=device.wheelPercent;wheel.discrete=device.discrete;
        const wchar_t* names[]={lab?L"AOSP 시작":L"Google Play 시작",lab?L"Android 설정":L"Play 스토어",L"APK 설치",L"기기 끄기",L"뒤로",L"홈",L"최근 앱",L"앱 목록",L"화면 회전",L"음량 줄이기",L"음소거 전환",L"음량 높이기",L"전체 화면 (F11)",L"기기 설정"};
        using I=ui::ToolIcon;
        const I icons[]={I::play,I::externalLink,I::download,I::stop,I::previous,I::home,I::tiles,I::grid,I::rotateRight,I::minimize,I::volumeMuted,I::add,I::fullscreen,I::settings};
        appearance(w);
        for(int i=0;i<14;i++){
            auto b=buttons[i]=CreateWindowW(L"BUTTON",names[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_PUSHBUTTON,0,0,0,0,w,
                reinterpret_cast<HMENU>(INT_PTR(i+1)),GetModuleHandleW(nullptr),nullptr);
            if(!b||!ui::style_tool_button(b,ctx,icons[i],ui::ToolLabel::iconOnly))return -1;
            ctx.set_font(b);ui::add_tooltip(b,i==5?L"홈 (Alt + F10)":names[i]);
        }
        launch=CreateWindowW(L"BUTTON",L"Android 시작",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,w,
            reinterpret_cast<HMENU>(101),GetModuleHandleW(nullptr),nullptr);
        if(!launch||!ui::style_button(launch,ui::Button::primary,I::play))return -1;
        alternate=CreateWindowW(L"BUTTON",lab?L"Google Play 시작":L"AOSP 시작",WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,w,
            reinterpret_cast<HMENU>(102),GetModuleHandleW(nullptr),nullptr);
        if(!alternate||!ui::style_button(alternate,ui::Button::secondary,I::play))return -1;
        ctx.set_font(alternate);
        ui::add_tooltip(alternate,lab?L"별도 창에서 Google Play 기기 시작":L"별도 창에서 AOSP 기기 시작");
        ctx.set_font(launch);
        if(lab){
            bootBar=CreateWindowW(PROGRESS_CLASSW,L"FW3 Android 시작 중",WS_CHILD|PBS_SMOOTH,
                0,0,0,0,w,reinterpret_cast<HMENU>(103),GetModuleHandleW(nullptr),nullptr);
            if(!bootBar)return -1;
            SendMessageW(bootBar,PBM_SETRANGE32,0,bootCount);
            updateBootStyle();
        }
        bar.attach_file(w,ctx,(profile(root)/L"toolbar.dat").c_str());
        DragAcceptFiles(w,TRUE);labels();layout(w);
        status=configured()?L"APK 파일을 여기에 끌어 놓으세요.":L"시작 버튼을 눌러 Android 도구를 설치하세요.";
        SetTimer(w,1,500,nullptr);
        return 0;
    }
    case bootProgressMessage:progressStep(w,wp);return 0;
    case WM_APP+31:
        if(!appPackage.empty()){
            if(!busy)run(w,L"run "+appPackage+L" --dedicated",L"앱 실행 중…",L"");
        }else if(!host.attached()&&!busy&&!FindWindowW(nullptr,emulatorTitle()))command(w,1);
        return 0;
    case WM_SYSCOMMAND:
        if((wp&0xfff0)==fullscreenMenu){toggle(w);return 0;}
        if(!bootSplash&&!full&&(((wp&0xfff0)==SC_MAXIMIZE&&!IsZoomed(w))||
                                ((wp&0xfff0)==SC_RESTORE&&IsZoomed(w))))
            host.beginTransition(w);
        if(!appPackage.empty()&&(wp&0xfff0)==desktopMenu){
            run(w,L"shortcuts desktop "+appPackage,L"",L"바탕 화면에 바로가기를 만들었습니다.");return 0;
        }
        if(!appPackage.empty()&&(wp&0xfff0)==playerMenu){openPlayer(w);return 0;}
        break;
    case WM_COPYDATA:{
        auto data=reinterpret_cast<const COPYDATASTRUCT*>(lp);
        // Hand the one emulated display to the next window without stopping Android.
        if(lab&&data&&data->dwData==switchWindow&&data->lpData&&data->cbData>=2&&data->cbData<=402&&data->cbData%2==0){
            S requested(static_cast<const wchar_t*>(data->lpData),data->cbData/2-1);
            if(requested==appPackage)return 1;
            if(busy||closePending||!IsWindowEnabled(w)||(!requested.empty()&&!androidApp::valid(requested)))return 0;
            if(full)toggle(w);
            releaseKeys(w);wheel.stop();host.detach();DestroyWindow(w);return 2;
        }
        if(!lab||!data||data->dwData!=LabChannel::protocol||!data->lpData||!data->cbData||data->cbData>96)return FALSE;
        std::string cmd(static_cast<const char*>(data->lpData),data->cbData);
        return LabChannel::valid(cmd)&&channel.write(cmd);
    }
    case LauncherWheel::ready:
        if(lab&&wp==wheel.generation&&wheel.input){
            wheel.inputReady=true;
            channel.connectGuest(wheel.input);
        }
        return 0;
    case LauncherWheel::pipeStatus:
        if(wp==wheel.generation){
            wheel.inputReady=lp!=0;
            wheel.remainder=0;
        }
        return 0;
    case LauncherWheel::overview:
        if(wp==wheel.generation&&host.attached()&&!busy)command(w,7);
        return 0;
    case LauncherWheel::request:{
        std::unique_ptr<S> args(reinterpret_cast<S*>(lp));
        if(wp==wheel.generation&&host.attached())
            run(w,*args,L"",L"");
        return 0;
    }
    case LauncherWheel::geometry:
        if(wp==wheel.generation){wheel.width=LOWORD(lp);wheel.height=HIWORD(lp);}
        return 0;
    case LauncherWheel::ack:
        if(wp==wheel.generation&&wheel.pendingWrites>0)--wheel.pendingWrites;
        return 0;
    case LauncherWheel::scroll:wheel.send(int(wp),lp);return 0;
    case appVisible:
        if(wp==wheel.generation)appSeen=true;
        return 0;
    case LauncherWheel::changed:
        if(wp==wheel.generation&&lp&&appSeen&&!busy&&!closePending){
            appSeen=false;openPlayer(w);
        }
        if(wp==wheel.generation)wheel.filter(lp&&host.attached());
        return 0;
    case Host::locationChanged:
        if(reinterpret_cast<HWND>(wp)==host.screen&&!bootSplash&&!draggingSize&&!switchingFullscreen)
            host.center(w,top);
        return 0;
    case WM_TIMER:if(wp==Host::revealTimer){
        if(!bootSplash&&!draggingSize&&!switchingFullscreen)host.center(w,top);
        host.endTransition();
        return 0;
    }
    if(wp==1){
        if(stopping)return 0;
        if(!host.screen&&!busy&&!FindWindowW(nullptr,emulatorTitle()))return 0;
        bool was=host.attached();
        if(!was){
            bool lost=host.screen!=nullptr;
            if(lost)wheel.stop();
            host.attach(w);
            if(host.attached())progressStep(w,static_cast<WPARAM>(BootStep::connect));
            if(host.attached()||lost){if(lost&&full)toggle(w);labels();layout(w);}
        }else{
            if(IsWindowVisible(host.tools))host.hideTools();
            if(!bootSplash&&!draggingSize)host.center(w,top);
        }
        if(host.attached())wheel.watch(w);
        return 0;
    }break;
    case WM_ACTIVATE:
        if(LOWORD(wp)==WA_INACTIVE){
            fullscreenBar.hide();
            releaseKeys(w);
        }else if(!homeOwner){
            homeOwner=w;
            RegisterHotKey(w,1,MOD_NOREPEAT,VK_F11);
            if(!RegisterHotKey(w,2,MOD_ALT|MOD_NOREPEAT,VK_F10))
                homeHook=SetWindowsHookExW(WH_KEYBOARD_LL,homeKey,GetModuleHandleW(nullptr),0);
        }
        break;
    case WM_HOTKEY:
        if(wp==1)toggle(w);
        else if(wp==2&&host.attached()&&GetForegroundWindow()==w)command(w,6);
        return 0;
    case WM_GETMINMAXINFO:{
        auto p=reinterpret_cast<MINMAXINFO*>(lp);
        p->ptMinTrackSize={ctx.px(360),ctx.px(260)};
        if(!full&&host.attached()&&wheel.width>0&&wheel.height>0){
            int width=wheel.width,height=wheel.height;
            RECT screen{};
            if(GetWindowRect(host.screen,&screen)&&
               ((screen.right-screen.left>screen.bottom-screen.top)!=(width>height)))
                std::swap(width,height);
            // Qt clamps its scale to 20% in logical pixels. The Win32
            // tracking bounds include the current DPI and the player chrome.
            RECT minimum{0,0,ctx.px((width+4)/5+2),ctx.px((height+4)/5+2)+top};
            AdjustWindowRectExForDpi(&minimum,DWORD(GetWindowLongPtrW(w,GWL_STYLE)),FALSE,
                DWORD(GetWindowLongPtrW(w,GWL_EXSTYLE)),GetDpiForWindow(w));
            MONITORINFO monitor{sizeof(monitor)};
            if(GetMonitorInfoW(MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST),&monitor)){
                p->ptMinTrackSize.x=std::max(p->ptMinTrackSize.x,
                    std::min(minimum.right-minimum.left,monitor.rcWork.right-monitor.rcWork.left));
                p->ptMinTrackSize.y=std::max(p->ptMinTrackSize.y,
                    std::min(minimum.bottom-minimum.top,monitor.rcWork.bottom-monitor.rcWork.top));
            }
        }
        return 0;
    }
    case WM_ENTERSIZEMOVE:draggingSize=true;return 0;
    case WM_EXITSIZEMOVE:
        if(host.resizePending&&!bootSplash)host.beginTransition(w);
        draggingSize=false;layout(w);return 0;
    case WM_APPCOMMAND:
        if(GET_APPCOMMAND_LPARAM(lp)==APPCOMMAND_BROWSER_BACKWARD&&host.attached()){
            command(w,5);return TRUE;
        }
        break;
    case WM_CLOSE:
        if(full)toggle(w);
        if(lab){
            closePending=true;
            if(busy)return 0;
            if(!host.attached())host.attach(w);
            if(host.attached()){
                wheel.stop();
                run(w,L"stop",L"AOSP 종료 중…",L"");
                return 0;
            }
        }
        releaseKeys(w);wheel.stop();host.detach();DestroyWindow(w);return 0;
    case WM_COMMAND:if(HIWORD(wp)==BN_CLICKED)command(w,LOWORD(wp)==101?1:LOWORD(wp));return 0;
    case WM_DROPFILES:{
        auto drop=reinterpret_cast<HDROP>(wp);wchar_t path[32768]{};
        if(DragQueryFileW(drop,0xffffffff,nullptr,0)==1)DragQueryFileW(drop,0,path,32768);
        DragFinish(drop);install(w,path);return 0;
    }
    case finished:{
        std::unique_ptr<S> text(reinterpret_cast<S*>(lp));status=*text;busy=false;
        const bool stopped=stopping;
        stopping=false;
        if(closePending&&stopped){
            closePending=false;
            if(status.empty()&&!host.attached()){
                releaseKeys(w);wheel.stop();DestroyWindow(w);return 0;
            }
            if(status.empty())status=L"AOSP 기기가 아직 실행 중입니다.";
            labels();layout(w);
            MessageBoxW(w,status.c_str(),title,MB_ICONWARNING);
            return 0;
        }
        if(bootSplash){
            bootSplash=false;
            ShowWindow(bootBar,SW_HIDE);
            if(!host.attached())host.attach(w);
        }
        if(wp&&host.attached()&&!channel.state){wheel.stop();wheel.watch(w);}
        if(closePending){PostMessageW(w,WM_CLOSE,0,0);return 0;}
        labels();layout(w);InvalidateRect(w,nullptr,TRUE);
        if((host.attached()&&!status.empty())||status.size()>62||status.find(L'\n')!=S::npos)MessageBoxW(w,status.c_str(),title,MB_OK|MB_ICONINFORMATION);
        return 0;
    }
    case WM_DRAWITEM:if(ui::draw_button(ctx,*reinterpret_cast<DRAWITEMSTRUCT*>(lp)))return TRUE;break;
    case WM_SETTINGCHANGE:case WM_THEMECHANGED:appearance(w);return 0;
    case WM_DPICHANGED:{
        auto r=reinterpret_cast<RECT*>(lp);SetWindowPos(w,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);appearance(w);return 0;
    }
    case ui::toolbar_rows_changed:case WM_SIZE:
        if(!switchingFullscreen)layout(w);
        else if(host.cover){
            RECT r{};
            GetClientRect(w,&r);
            r.top=full||!appPackage.empty()?0:ctx.px(ui::metrics::toolbarRow*int(bar.rows()));
            host.placeFrame(r);
        }
        return 0;
    case WM_PAINT:{
        PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);
        auto& c=ctx.colors();ui::fill(dc,ps.rcPaint,c.surface);SetBkMode(dc,TRANSPARENT);
        RECT r{};GetClientRect(w,&r);r.bottom=top;
        if(top){ui::paint_toolbar(dc,r,ctx,{});bar.paint(dc);}
        GetClientRect(w,&r);r.top=top;
        if(!busy)r.top+=ctx.px(30);
        if(bootSplash)paintBoot(dc,r);
        else if(!host.attached())ctx.text(dc,r,status.c_str(),ui::Type::body,c.muted,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        EndPaint(w,&ps);return 0;
    }
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE h,HINSTANCE,PWSTR args,int show){
    if(std::wstring_view(args).starts_with(L"--aosp-app ")){
        appPackage=args+11;
        if(!androidApp::valid(appPackage))return 1;
    }
    bool startNow=!appPackage.empty()||!wcscmp(args,L"--aosp-start")||!wcscmp(args,L"--play-start");
    lab=!appPackage.empty()||!wcscmp(args,L"--lab")||!wcscmp(args,L"--aosp")||!wcscmp(args,L"--aosp-start");
    title=lab?L"FW3 App Player · AOSP":L"FW3 App Player · Google Play";
    const S appId=appPackage.empty()?S(lab?L"FW3.AppPlayer.AOSP":L"FW3.AppPlayer.Play"):androidApp::id(appPackage);
    SetCurrentProcessExplicitAppUserModelID(appId.c_str());
    (void)ui::enable_per_monitor_dpi();CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);InitCommonControls();
    root=fw3::data::directory(L"FW3 App Player");
    if(root.empty())return 1;
    if(!appPackage.empty()){
        appName=androidApp::read(androidApp::file(root,appPackage,L".name"));
        if(appName.empty())appName=appPackage;
        title=appName.c_str();
    }
    HANDLE startup=CreateMutexW(nullptr,FALSE,lab?L"Local\\FW3AospWindowStart":L"Local\\FW3PlayWindowStart");
    if(!startup||WaitForSingleObject(startup,5000)==WAIT_TIMEOUT)return 1;
    if(auto old=FindWindowW(playerClass(),nullptr)){
        DWORD_PTR action=1;
        if(lab){
            COPYDATASTRUCT transfer{switchWindow,DWORD((appPackage.size()+1)*sizeof(wchar_t)),appPackage.data()};
            if(!SendMessageTimeoutW(old,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&transfer),SMTO_ABORTIFHUNG,3000,&action)||!action){
                MessageBoxW(nullptr,L"진행 중인 작업이 끝난 후 앱을 다시 열어 주세요.",title,MB_ICONINFORMATION);return 1;
            }
        }
        if(action!=2){
            if(IsIconic(old))ShowWindow(old,SW_RESTORE);
            SetForegroundWindow(old);if(startNow)PostMessageW(old,WM_APP+31,0,0);return 0;
        }
    }
    fs::create_directories(profile(root));
    wchar_t file[32768]{};GetModuleFileNameW(nullptr,file,32768);
    cli=fs::path(file).parent_path()/L"fw3player.exe";
    WNDCLASSW cls{};cls.hInstance=h;cls.lpszClassName=playerClass();cls.lpfnWndProc=proc;
    if(!appPackage.empty())cls.hIcon=static_cast<HICON>(LoadImageW(nullptr,androidApp::file(root,appPackage,L".ico").c_str(),IMAGE_ICON,0,0,LR_LOADFROMFILE|LR_DEFAULTSIZE));
    if(!cls.hIcon)cls.hIcon=LoadIconW(h,MAKEINTRESOURCEW(101));
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
    auto dpi=GetDpiForSystem();constexpr DWORD style=WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN;
    RECT r{0,0,ui::scale(960,dpi),ui::scale(576,dpi)};AdjustWindowRectExForDpi(&r,style,FALSE,0,dpi);
    auto w=CreateWindowW(cls.lpszClassName,title,style,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,h,nullptr);
    if(!w)return 1;
    ReleaseMutex(startup);CloseHandle(startup);
    const S placement=appPackage.empty()?(lab?L"FW3 App Player - AOSP Lab":L"FW3 App Player - Android")
        :L"FW3 App Player\\Lab\\Apps\\"+appId;
    ui::show_window(w,placement.c_str(),show);
    if(startNow)PostMessageW(w,WM_APP+31,0,0);
    MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0)if(!IsDialogMessageW(w,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    CoUninitialize();return 0;
}
