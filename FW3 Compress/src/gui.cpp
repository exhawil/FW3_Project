#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <shlobj.h>
#include <string>
#include <string_view>
#include <algorithm>
#include "progress.h"
#include "ui.h"
#include "Fw3Data.hpp"
static std::wstring operation;
static bool marquee=true;
static DWORD workerExitCode=1;
int run_viewer(HINSTANCE,int,const std::wstring&);
static HANDLE child=nullptr, mapping=nullptr,resultFile=INVALID_HANDLE_VALUE;static SharedProgress* state=nullptr;static HWND label=nullptr,bar=nullptr,button=nullptr;
static bool dragExtraction=false,verifying=false;
static void revealResults(){if(dragExtraction)return;if(resultFile==INVALID_HANDLE_VALUE)return;LARGE_INTEGER zero{};if(!SetFilePointerEx(resultFile,zero,nullptr,FILE_BEGIN))return;DWORD n=0,count=0;if(!ReadFile(resultFile,&count,4,&n,nullptr)||n!=4||count>10000)return;const HRESULT apartment=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);for(DWORD i=0;i<count;i++){DWORD kind=0,len=0;if(!ReadFile(resultFile,&kind,4,&n,nullptr)||n!=4||!ReadFile(resultFile,&len,4,&n,nullptr)||n!=4||len>32767)break;std::wstring path(len,L'\0');if(!ReadFile(resultFile,path.data(),len*2,&n,nullptr)||n!=len*2)break;if(kind==1)ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);else{PIDLIST_ABSOLUTE id=nullptr;if(SUCCEEDED(SHParseDisplayName(path.c_str(),nullptr,&id,0,nullptr))){SHOpenFolderAndSelectItems(id,0,nullptr,0);CoTaskMemFree(id);}}}if(SUCCEEDED(apartment))CoUninitialize();}
#include "command_line.h"

static DWORD WINAPI recover_viewer_work(void*) {
    try {
        const auto root=fw3::data::directory(L"FW3 Compress");
        if(root.empty())return 0;
        WIN32_FIND_DATAW found{};
        const auto scan=FindFirstFileW((root/L"Interrupted"/L"*.fw3job").c_str(),&found);
        if(scan==INVALID_HANDLE_VALUE)return 0;
        FindClose(scan);
        wchar_t path[32768];
        const auto length=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));
        if(!length || length>=std::size(path))return 0;
        const auto engine=(std::filesystem::path(path).parent_path()/L"fw3.exe").wstring();
        auto args=quote_argument(engine)+L" cleanup-interrupted";
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION process{};
        if(CreateProcessW(engine.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)) {
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }catch(...){}
    return 0;
}
static void cancel(){if(state){InterlockedExchange(&state->cancelled,1);SetWindowTextW(label,L"취소하는 중입니다...");EnableWindow(button,FALSE);}}
static ui::Context progressUi;
static ui::Theme progressTheme;

static void show_progress(OperationPhase phase,LONG64 done,LONG64 total) {
    const bool finished=phase==OperationPhase::complete;
    const bool determinate=finished || (phase!=OperationPhase::preparing && total>0);
    if(marquee==determinate) {
        if(determinate)SendMessageW(bar,PBM_SETMARQUEE,FALSE,0);
        auto style=GetWindowLongPtrW(bar,GWL_STYLE);
        if(determinate)style&=~PBS_MARQUEE;
        else style|=PBS_MARQUEE;
        SetWindowLongPtrW(bar,GWL_STYLE,style);
        if(!determinate)SendMessageW(bar,PBM_SETMARQUEE,TRUE,40);
        marquee=!determinate;
    }
    const int position=finished?1000:determinate?
        static_cast<int>(std::clamp(1000.0*static_cast<double>(done)/static_cast<double>(total),0.0,999.0)):0;
    if(determinate)SendMessageW(bar,PBM_SETPOS,position,0);
    std::wstring text;
    switch(phase) {
    case OperationPhase::preparing:text=L"준비 중…";break;
    case OperationPhase::processing:
        text=determinate?L"처리 중 · "+std::to_wstring(position/10)+L"%":L"처리 중…";
        break;
    case OperationPhase::finalizing:text=L"마무리 중…";break;
    case OperationPhase::complete:text=L"완료 · 100%";break;
    }
    SetWindowTextW(label,text.c_str());
}
static void layoutProgress() {
    ui::place(label, progressUi.rect(24, 72, 392, 95));
    ui::place(bar, progressUi.rect(24, 103, 392, 111));
    ui::place(button, progressUi.rect(300, 128, 392, 160));
}
static bool styleProgress(HWND window, UINT dpi) {
    if (!progressUi.update_resources(dpi, progressTheme)) return false;
    progressUi.apply_window_theme(window);
    progressUi.set_font(label);
    progressUi.set_font(button, ui::Type::strong);
    ui::style_progress(progressUi, bar);
    progressUi.release_previous_fonts();
    layoutProgress();
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    return true;
}
static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b) {
    switch(m) {
    case WM_CREATE:
        label=CreateWindowW(WC_STATICW,L"준비 중…",WS_CHILD|WS_VISIBLE|SS_CENTERIMAGE,0,0,0,0,w,nullptr,nullptr,nullptr);
        bar=CreateWindowW(PROGRESS_CLASSW,L"",WS_CHILD|WS_VISIBLE|PBS_SMOOTH|PBS_MARQUEE,0,0,0,0,w,nullptr,nullptr,nullptr);
        button=CreateWindowW(WC_BUTTONW,L"취소",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,w,
                             reinterpret_cast<HMENU>(1),nullptr,nullptr);
        if (!label || !bar || !button || !ui::style_button(button,ui::Button::secondary) ||
            !styleProgress(w,GetDpiForWindow(w))) return -1;
        SendMessageW(bar,PBM_SETRANGE32,0,1000);
        SendMessageW(bar,PBM_SETMARQUEE,TRUE,40);
        SetTimer(w,1,100,nullptr);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLORSTATIC: {
        const auto dc=reinterpret_cast<HDC>(a);
        const auto& c=progressUi.colors();
        SetTextColor(dc,c.muted);
        SetBkColor(dc,c.canvas);
        SetDCBrushColor(dc,c.canvas);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_DRAWITEM:
        if (ui::draw_button(progressUi,*reinterpret_cast<DRAWITEMSTRUCT*>(b))) return TRUE;
        break;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(w,&paint);
        RECT client{};
        GetClientRect(w,&client);
        const auto& c=progressUi.colors();
        ui::fill(dc,client,c.canvas);
        ui::fill(dc,{0,0,client.right,progressUi.px(57)},c.surface);
        ui::fill(dc,{0,progressUi.px(56),client.right,progressUi.px(57)},c.line);
        const auto icon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));
        const int size=progressUi.px(24);
        DrawIconEx(dc,progressUi.px(24),progressUi.px(16),icon,size,size,0,nullptr,DI_NORMAL);
        progressUi.text(dc,progressUi.rect(60,0,392,56),operation.c_str(),ui::Type::title,c.text);
        EndPaint(w,&paint);
        return 0;
    }
    case WM_DPICHANGED:
        styleProgress(w,HIWORD(a));
        ui::apply_dpi_rect(w,*reinterpret_cast<const RECT*>(b));
        return 0;
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
        if (button) styleProgress(w,GetDpiForWindow(w));
        break;
    case WM_COMMAND: if(LOWORD(a)==1) cancel(); return 0;
    case WM_TIMER: {
        if(!child) return 0;
        DWORD code=STILL_ACTIVE;
        if(!GetExitCodeProcess(child,&code))code=1;
        if(code==STILL_ACTIVE) {
            if(!InterlockedCompareExchange(&state->cancelled,0,0)) {
                const auto phase=static_cast<OperationPhase>(InterlockedCompareExchange(&state->phase,0,0));
                const auto total=InterlockedCompareExchange64(&state->total,0,0);
                const auto done=InterlockedCompareExchange64(&state->done,0,0);
                show_progress(phase==OperationPhase::complete?OperationPhase::finalizing:phase,done,total);
            }
        }else {
            workerExitCode=code;
            KillTimer(w,1);
            CloseHandle(child);
            child=nullptr;
            if(code==0){show_progress(OperationPhase::complete,0,0);UpdateWindow(label);UpdateWindow(bar);}
            if(code==0 && verifying)MessageBoxW(w,L"압축 파일의 무결성 검사를 통과했습니다.",L"FW3 Compress",MB_OK|MB_ICONINFORMATION);
            else if(code==0)revealResults();
            if(resultFile!=INVALID_HANDLE_VALUE) {
                CloseHandle(resultFile);
                resultFile=INVALID_HANDLE_VALUE;
            }
            if(code!=0 && code!=2) {
                ShowWindow(w,SW_HIDE);
                std::wstring message=state->error[0]?state->error:L"압축 엔진이 예기치 않게 종료되었습니다. 종료 코드 "+std::to_wstring(code);
                MessageBoxW(w,message.c_str(),L"FW3 Compress · 작업 실패",MB_OK|MB_ICONERROR);
            }
            DestroyWindow(w);
        }
        return 0;
    }
    case WM_CLOSE: cancel(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w,m,a,b);
}
struct SplitOptions {
    bool seven=false,settings=false;
    DWORD incremental=0,changed=0,repair=0;
    UINT mib=4095;
    DWORD zipLevel=1,sevenLevel=1;
    ui::DialogAppearance appearance{ui::Theme::light};

    static DWORD readLevel(const wchar_t* name) {
        DWORD level=compress_ui::setting(name,1);
        return level<=9?level:1;
    }
    void load() {
        using compress_ui::setting;
        zipLevel=readLevel(L"ZipLevel");
        sevenLevel=readLevel(L"SevenLevel");
        changed=setting(L"ChangedOnly");
        repair=setting(L"Recovery");
        incremental=setting(L"Incremental");
        if(DWORD size=setting(L"VolumeMiB"))mib=size;
        seven=setting(L"Volume7z")==1;
        appearance.theme=compress_ui::saved_theme();
    }
    bool save() const {
        struct Setting { const wchar_t* name; DWORD value; };
        const Setting settings[]{{L"ZipLevel",zipLevel},{L"SevenLevel",sevenLevel},{L"ChangedOnly",changed},
            {L"Recovery",repair},{L"Incremental",incremental},{L"VolumeMiB",mib},{L"Volume7z",seven},
            {L"Theme",appearance.theme==ui::Theme::dark ? 1u : 0u}};
        for (const auto& item : settings)
            if (!ui::write_setting(compress_ui::settingsKey,item.name,item.value)) return false;
        return true;
    }
};
static INT_PTR CALLBACK splitDialog(HWND w,UINT m,WPARAM a,LPARAM b) {
    if(m==WM_INITDIALOG) {
        SetWindowLongPtrW(w,DWLP_USER,b);
        SendDlgItemMessageW(w,511,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"ZIP"));
        SendDlgItemMessageW(w,511,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"7z"));
        auto options=reinterpret_cast<SplitOptions*>(b);
        options->appearance.apply(w,GetDpiForWindow(w));
        SendDlgItemMessageW(w,511,CB_SETCURSEL,options->seven?1:0,0);
        for(int id:{516,517}) {
            for(int level=0;level<=9;++level) {
                auto label=std::to_wstring(level);
                if(level==0)label+=L" · 무압축";
                if(level==1)label+=L" · 빠르게 (기본값)";
                if(level==9)label+=L" · 최대 압축";
                SendDlgItemMessageW(w,id,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            }
            SendDlgItemMessageW(w,id,CB_SETCURSEL,id==516?options->zipLevel:options->sevenLevel,0);
            EnableWindow(GetDlgItem(w,id),options->settings || (id==517)==options->seven);
        }
        ShowWindow(GetDlgItem(w,513),options->settings?SW_SHOW:SW_HIDE);
        ShowWindow(GetDlgItem(w,514),options->settings?SW_SHOW:SW_HIDE);
        CheckDlgButton(w,514,options->changed?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(w,515,options->repair?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(w,513,options->incremental?BST_CHECKED:BST_UNCHECKED);
        if(options->settings) {
            SetWindowTextW(w,L"FW3 Compress · 옵션");
            SetDlgItemTextW(w,IDOK,L"적용");
            SendDlgItemMessageW(w,520,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"밝은 테마"));
            SendDlgItemMessageW(w,520,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"어두운 테마"));
            SendDlgItemMessageW(w,520,CB_SETCURSEL,options->appearance.theme==ui::Theme::dark?1:0,0);
        } else {
            ShowWindow(GetDlgItem(w,519),SW_HIDE);
            ShowWindow(GetDlgItem(w,520),SW_HIDE);
        }
        SetDlgItemInt(w,512,options->mib,FALSE);return TRUE;
    }
    if(m==WM_COMMAND && LOWORD(a)==511 && HIWORD(a)==CBN_SELCHANGE) {
        auto opt=reinterpret_cast<SplitOptions*>(GetWindowLongPtrW(w,DWLP_USER));
        if(!opt->settings) {
            bool seven=SendDlgItemMessageW(w,511,CB_GETCURSEL,0,0)==1;
            EnableWindow(GetDlgItem(w,516),!seven);
            EnableWindow(GetDlgItem(w,517),seven);
        }
        return TRUE;
    }
    if(m==WM_COMMAND && LOWORD(a)==IDOK) {
        BOOL valid=FALSE;
        UINT size=GetDlgItemInt(w,512,&valid,FALSE);
        if(!valid || !size){MessageBoxW(w,L"1 이상의 분할 크기를 입력하세요.",L"나눠 압축하기",MB_ICONINFORMATION);return TRUE;}
        auto opt=reinterpret_cast<SplitOptions*>(GetWindowLongPtrW(w,DWLP_USER));
        if(opt->settings)opt->incremental=IsDlgButtonChecked(w,513)==BST_CHECKED;
        opt->repair=IsDlgButtonChecked(w,515)==BST_CHECKED;
        if(opt->settings) {
            opt->changed=IsDlgButtonChecked(w,514)==BST_CHECKED;
            opt->appearance.theme=SendDlgItemMessageW(w,520,CB_GETCURSEL,0,0)==1?ui::Theme::dark:ui::Theme::light;
        }
        opt->zipLevel=static_cast<DWORD>(SendDlgItemMessageW(w,516,CB_GETCURSEL,0,0));
        opt->sevenLevel=static_cast<DWORD>(SendDlgItemMessageW(w,517,CB_GETCURSEL,0,0));
        opt->mib=size;opt->seven=SendDlgItemMessageW(w,511,CB_GETCURSEL,0,0)==1;
        EndDialog(w,IDOK);return TRUE;
    }
    if(m==WM_CLOSE || (m==WM_COMMAND && LOWORD(a)==IDCANCEL)){EndDialog(w,IDCANCEL);return TRUE;}
    if(auto* options=reinterpret_cast<SplitOptions*>(GetWindowLongPtrW(w,DWLP_USER)))
        compress_ui::apply_dialog_dpi(options->appearance,w,m,a);
    return FALSE;
}
static INT_PTR CALLBACK formatDialog(HWND w,UINT msg,WPARAM a,LPARAM b) {
    if(msg==WM_INITDIALOG) {
        auto* options=reinterpret_cast<SplitOptions*>(b);
        SetWindowLongPtrW(w,DWLP_USER,b);
        options->appearance.apply(w,GetDpiForWindow(w));
        for(bool seven:{false,true}) {
            auto label=std::wstring(seven?L"7z":L"ZIP")+L" · 레벨 "+std::to_wstring(seven?options->sevenLevel:options->zipLevel);
            SendDlgItemMessageW(w,511,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
        }
        SendDlgItemMessageW(w,511,CB_SETCURSEL,0,0);
        return TRUE;
    }
    if(msg==WM_COMMAND && LOWORD(a)==IDOK) {
        auto* options=reinterpret_cast<SplitOptions*>(GetWindowLongPtrW(w,DWLP_USER));
        options->seven=SendDlgItemMessageW(w,511,CB_GETCURSEL,0,0)==1;
        EndDialog(w,IDOK);return TRUE;
    }
    if(msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(a)==IDCANCEL)){EndDialog(w,IDCANCEL);return TRUE;}
    if(auto* options=reinterpret_cast<SplitOptions*>(GetWindowLongPtrW(w,DWLP_USER)))
        compress_ui::apply_dialog_dpi(options->appearance,w,msg,a);
    return FALSE;
}
bool showSplitSettings(HWND owner) {
    SplitOptions options;
    options.load();
    options.settings=true;
    if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(510),owner,splitDialog,
                       reinterpret_cast<LPARAM>(&options))!=IDOK) return false;
    if(options.save()) return true;
    MessageBoxW(owner,L"옵션을 저장할 수 없습니다.",L"FW3 Compress",MB_ICONERROR);
    return false;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show) {
    (void)ui::enable_per_monitor_dpi();
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv) return 1;
    if(argc==2 || (argc==3 && std::wstring(argv[1])==L"view")) {
        std::wstring target=argc==2?argv[1]:argv[2];
        LocalFree(argv);
        QueueUserWorkItem(recover_viewer_work,nullptr,WT_EXECUTEDEFAULT);
        return run_viewer(instance,show,target);
    }
    bool split=argc>=3 && std::wstring(argv[1])==L"split";
    SplitOptions options;
for(int i=2;i<argc;++i)if(std::wstring(argv[i])==L"--drag-selection")dragExtraction=true;
if(argc==1){LocalFree(argv);QueueUserWorkItem(recover_viewer_work,nullptr,WT_EXECUTEDEFAULT);return run_viewer(instance,show,L"");}
options.load();
bool chooseFormat=argc>=3 && std::wstring(argv[1])==L"choose-format";
bool compressing=argc>=3 && (chooseFormat || std::wstring(argv[1])==L"compress");
if(compressing)options.seven=false;
if(chooseFormat && DialogBoxParamW(instance,MAKEINTRESOURCEW(518),nullptr,formatDialog,reinterpret_cast<LPARAM>(&options))!=IDOK){LocalFree(argv);return 2;}
if(split && DialogBoxParamW(instance,MAKEINTRESOURCEW(510),nullptr,splitDialog,reinterpret_cast<LPARAM>(&options))!=IDOK){LocalFree(argv);return 2;}
 verifying=argc>=3 && std::wstring_view(argv[1])==L"test";
if(argc>=3)operation=std::wstring_view(argv[1])==L"update"?L"ZIP 변경 저장 중":std::wstring_view(argv[1])==L"protect"?L"ZIP 비밀번호 추가 중":verifying?L"무결성 검사 중":std::wstring(argv[1])==L"repair"?L"분할 파일 복구 중":std::wstring(argv[1])==L"extract"?L"압축 푸는 중":(split?L"나눠 압축하는 중":options.seven?L"7z로 압축하는 중":L"ZIP으로 압축하는 중");if(argc<3){MessageBoxW(nullptr,L"사용법: FW3Compress.exe extract|compress 경로",L"FW3 Compress",MB_OK);return 1;}SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(SharedProgress),nullptr);if(!mapping)return 1;state=(SharedProgress*)MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedProgress));if(!state)return 1;ZeroMemory(state,sizeof(*state));wchar_t tempDir[MAX_PATH],tempName[MAX_PATH];if(!GetTempPathW(MAX_PATH,tempDir)||!GetTempFileNameW(tempDir,L"fw3",0,tempName))return 1;resultFile=CreateFileW(tempName,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,&sa,OPEN_EXISTING,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);if(resultFile==INVALID_HANDLE_VALUE){DeleteFileW(tempName);return 1;}wchar_t path[32768];GetModuleFileNameW(nullptr,path,32768);std::wstring exe(path);exe=exe.substr(0,exe.find_last_of(L"\\/")+1)+L"fw3.exe";std::wstring command=quote_argument(exe);if(split){command+=L" compress --volume-size "+std::to_wstring(uint64_t(options.mib)*1024*1024)+L" --output "+quote_argument(std::wstring(argv[2])+(options.seven?L".7z":L".zip"));}
if(compressing) {
    command+=L" compress";
    if(options.seven)command+=L" --output "+quote_argument(std::wstring(argv[2])+L".7z");
}
if(split || compressing)command+=L" --level "+std::to_wstring(options.seven?options.sevenLevel:options.zipLevel);
for(int i=split || compressing?2:1;i<argc;i++)command+=L" "+quote_argument(argv[i]);
if(split && options.repair)command+=L" --recovery";
if(!split && options.changed && std::wstring(argv[1])==L"extract")command+=L" --changed-only";
if(compressing && !options.seven && options.incremental)command+=L" --incremental";
command+=L" --ipc-handle "+std::to_wstring((uintptr_t)mapping)+L" --result-handle "+std::to_wstring((uintptr_t)resultFile);
LocalFree(argv);
STARTUPINFOW si{};
si.cb=sizeof(si);
PROCESS_INFORMATION pi{};
if(!CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)) {
    MessageBoxW(nullptr,L"fw3.exe를 실행할 수 없습니다.",L"FW3 Compress",MB_OK|MB_ICONERROR);
    return 1;
}
CloseHandle(pi.hThread);
child=pi.hProcess;
progressTheme=options.appearance.theme;
WNDCLASSW wc{};
wc.lpfnWndProc=proc;
wc.hInstance=instance;
wc.lpszClassName=L"FW3CompressWindow";
wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
RegisterClassW(&wc);
const auto window=CreateWindowW(wc.lpszClassName,L"FW3 Compress",WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN,
                                CW_USEDEFAULT,CW_USEDEFAULT,0,0,nullptr,nullptr,instance,nullptr);
if(!window) {
    InterlockedExchange(&state->cancelled,1);
    CloseHandle(child);
    CloseHandle(resultFile);
    UnmapViewOfFile(state);
    CloseHandle(mapping);
    return 1;
}
const auto size=ui::window_size(window,GetDpiForWindow(window),416,184);
SetWindowPos(window,nullptr,0,0,size.cx,size.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
ui::show_window(window,nullptr,show);
MSG msg{};
while(GetMessageW(&msg,nullptr,0,0)>0) {
    if(IsDialogMessageW(window,&msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
}
UnmapViewOfFile(state);
CloseHandle(mapping);
return static_cast<int>(workerExitCode);
}
