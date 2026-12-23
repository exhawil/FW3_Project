#include "runtime.hpp"
#include "Fw3Ui.hpp"
#include "Fw3Save.hpp"
#include "Fw3WebControls.hpp"
#include "Fw3Tabs.hpp"
#include <shellapi.h>
#include <wrl.h>
#include "Fw3WebView.hpp"
#include <thread>
#include <fstream>
#include <sstream>
#include <wincrypt.h>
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
bool ready=false,probing=false,generating=false;
Text selected=L"comfyui";
Text minimizeKey() {return L"minimize-"+selected;}
bool minimizeOnLaunch() {
    DWORD value=0,n=sizeof(value);
    return fw3::data::read(group,minimizeKey().c_str(),&value,n) && value==1;
}
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> web;
constexpr UINT update=WM_APP+5;
constexpr UINT finishClose=WM_APP+6;
constexpr UINT_PTR closeTimeout=516;
constexpr DWORD maxSettings=2*1024*1024;
constexpr wchar_t layerKey[]=L"layer-ui";
Text lastSettings;
bool closing=false;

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
ui::Tabs toolTabs{&ui::Palette::surface};
constexpr const wchar_t* toolLabels[]={L"생성 이력",L"프리셋",L"비교",L"UNet 반응도 검사기"};
void placeToolTabs(const Text& value){
    int x,y,width,index;
    if(swscanf_s(value.c_str(),L"%d %d %d %d",&x,&y,&width,&index)!=4||
        index<0||index>=int(std::size(toolLabels))||width<=0||!controller){
        if(toolTabs.window())ShowWindow(toolTabs.window(),SW_HIDE);
        return;
    }
    if(!toolTabs.window()){
        if(!toolTabs.create(win,GetModuleHandle(nullptr),402,context,ui::TabKind::sections))return;
        for(int i=0;i<int(std::size(toolLabels));++i)toolTabs.insert(i,toolLabels[i]);
    }
    RECT rc{};
    controller->get_Bounds(&rc);
    const auto tabs=toolTabs.window();
    toolTabs.select(index);
    const int h=toolTabs.height();
    SetWindowPos(tabs,HWND_TOP,rc.left+x,rc.top+y,width,h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    const int height=toolTabs.height();
    if(height!=h)SetWindowPos(tabs,nullptr,0,0,width,height,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOZORDER);
    send(L"tool-height|"+std::to_wstring(height)+L"|"+std::to_wstring(toolTabs.face_height()));
}
void saveLayerSettings(const Text& value) {
    if(value==lastSettings||value.empty()||value.front()!=L'{'||value.back()!=L'}'||value.size()>maxSettings/sizeof(wchar_t))return;
    if(fw3::data::write(group,layerKey,value.data(),DWORD(value.size()*sizeof(wchar_t))))lastSettings=value;
    else send(L"layer-settings-error");
}
// Keep WebView glyphs in sync with the native FW3 toolbar at every DPI.
void sendIcons() {
    using I=ui::ToolIcon;
    const struct {const wchar_t* name; I glyph;} icons[]={
        {L"remove",I::remove},{L"close",I::close},{L"copy",I::clipboard},{L"play",I::play},{L"stop",I::stop},{L"open",I::externalLink},
        {L"device",I::graphicsCard},{L"fast",I::sparkles},{L"mini",I::minimize},
        {L"convert",I::layerMerge},{L"source",I::files},{L"recipe",I::settings},
        {L"folder",I::folder},{L"output",I::picture},{L"checkpoints",I::database},
        {L"repair",I::shield},{L"reload",I::refresh},{L"install",I::download},
        {L"cpu",I::processor},{L"done",I::apply},{L"down",I::chevronDown},
        {L"guide",I::wand},{L"layers",I::layerAdd},{L"weight",I::strokeWidth},
        {L"opacity",I::opacity},{L"resolution",I::imageResize},{L"steps",I::playlist},
        {L"cfg",I::exposure},{L"rescale",I::toneCurve},{L"seed",I::pin},
        {L"batch",I::tiles},{L"negative",I::hide},
        {L"system",I::terminal},{L"probe",I::histogram},{L"back",I::previous},{L"next",I::next},{L"search",I::search},{L"history",I::history},{L"filter",I::filter}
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
    send(Text(L"mode|")+(cpu?L"cpu":L"auto")+(fastMode()?L"|fast":L"|standard")+(minimizeOnLaunch()?L"|1":L"|0")+(dynamicVram()?L"|1":L"|0"));
}
void appearance() {
    (void)context.update_resources(GetDpiForWindow(win),theme);
    context.apply_window_theme(win);
    context.set_font(refresh);
    context.set_font(settings);
    (void)ui::style_tool_button(refresh,context,ui::ToolIcon::refresh,ui::ToolLabel::iconOnly);
    (void)ui::style_tool_button(settings,context,ui::ToolIcon::settings,ui::ToolLabel::iconOnly);
    if(toolTabs.window())toolTabs.appearance();
    context.release_previous_fonts();
    InvalidateRect(win,nullptr,TRUE);
    const auto& p=context.colors();
    Text css=L"theme|body="+std::to_wstring(context.body_text_size())+L"px|title="+std::to_wstring(ui::metrics::titleText)+L"px";
    auto color=[&](const wchar_t* key,COLORREF c) {
        wchar_t hex[8];
        swprintf_s(hex,L"#%02x%02x%02x",GetRValue(c),GetGValue(c),GetBValue(c));
        css+=Text(L"|")+key+L"="+hex;
    };
    css+=context.theme()==ui::Theme::dark ? L"|scheme=dark" : L"|scheme=light";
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
    generating=action.starts_with(L"layer-view ");
    if(generating){
        resetLayers();
        // Transfer focus while the launcher's own input thread is still foreground.
        // Only the current follow process can own the destination window.
        if(GetForegroundWindow()==win)EnumWindows([](HWND target,LPARAM)->BOOL{
            DWORD pid{};
            GetWindowThreadProcessId(target,&pid);
            if(!layerViewer(pid)||!IsWindowVisible(target))return TRUE;
            wchar_t cls[64]{};
            if(!GetClassName(target,cls,64)||wcscmp(cls,L"FW3ImageView"))return TRUE;
            if(IsIconic(target))ShowWindowAsync(target,SW_RESTORE);
            SetForegroundWindow(target);
            return FALSE;
        },0);
    }
    probing=action.starts_with(L"probe ");
    EnableWindow(refresh,FALSE);
    send(probing?L"busy|분석 준비 중":action==L"probe-dict"?L"busy|태그 사전 읽는 중":action==L"models"?L"busy|모델 목록 확인 중":action.starts_with(L"convert ")?L"busy|모델 변환 준비 중":L"busy|상태 확인 중");
    std::thread([action] {
        auto post=[](Text msg,int done=0) {
            auto s=new Text(std::move(msg));
            if(!PostMessage(win,update,done,reinterpret_cast<LPARAM>(s))) delete s;
        };
        auto report=[&](int percent,const Text& stage,const Text& detail){
            if(action.starts_with(L"layer-view ") && percent==100)post(L"layer-done|"+detail);
            post(L"progress|"+std::to_wstring(percent)+L"|"+stage+L"|"+detail);
        };
        Text message;
        bool launch=false;
        try {
            if(action.starts_with(L"probe-read ")) {
                post(L"probe-result|"+probeResult(action.substr(11)));
                message=L"저장된 분석 결과를 열었습니다.";
            } else if(action!=L"ready" && !(action==L"scan" && !installed())) {
                auto preset=action==L"preset-cpu"?Preset::cpu:Preset::automatic;
                bool first=action.starts_with(L"preset-");
                if(action==L"probe-dict" || action==L"probe-refresh") {
                    auto publish=[&](Text data){post(L"probe-dict|"+std::move(data));};
                    auto fresh=probeDictionary(action==L"probe-refresh",publish);
                    if(!fresh.empty())publish(std::move(fresh));
                    post(L"probe-models|"+perform(L"models",report));
                    post(L"probe-history|"+probeIndex());
                    message=L"사전 빈도는 Autocomplete Plus의 집계이며 학습 횟수와 다릅니다.";
                }else message=perform(first?L"open":action==L"models"?L"catalog":action,report,preset);
                if(action.starts_with(L"probe inspect|")||action.starts_with(L"probe inspect-build|")) {
                    post(L"studio-inspected|"+message);
                    message=L"UNet 반응도 검사 완료";
                }else if(action.starts_with(L"probe prompt|")) {
                    post(L"studio-measured|"+probeResult(message));
                    message=L"현재 프롬프트 재측정 완료";
                }else if(action.starts_with(L"probe ")) {
                    post(L"probe-history|"+probeIndex());
                    post(L"probe-result|"+probeResult(message));
                    message=L"분석 완료 · CSV와 JSON을 결과 폴더에 저장했습니다.";
                }
                if(action.starts_with(L"disk")){
                    post(L"disk|"+message);
                    message=action==L"disk-clean"?L"패키지 캐시 정리 완료 · 실제 공간 회수에는 압축이 필요할 수 있습니다.":action==L"disk-compact-ui"?L"압축 완료 · FW3-WSL2는 다음 앱 실행 시 다시 시작합니다.":L"회수 예상치는 실제 압축 결과와 다를 수 있습니다.";
                }
                if(action==L"layer-models"){
                    post(L"layer-models|"+message);
                    bool offline=false;
                    try{post(L"layer-sampling|"+samplingOptions());}
                    catch(const Text&){offline=true;}
                    try{
                        auto publish=[&](Text data){post(L"layer-tags|"+std::move(data));};
                        auto fresh=probeDictionary(false,publish);
                        if(!fresh.empty())publish(std::move(fresh));
                    }catch(...){post(L"layer-tags|[]");}
                    message=message.empty()?L"ComfyUI에 체크포인트를 추가하세요.":offline?L"저장된 샘플링 목록 사용 중 · 서버 실행 후 새로 고침할 수 있습니다.":L"체크포인트와 샘플링 목록을 갱신했습니다.";
                }
                if(action.starts_with(L"layer-view "))message=message.empty()?L"생성을 중지했습니다.":L"저장 완료 · "+message;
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
        if(action.starts_with(L"add-tag ")){
            if(message.starts_with(L"error|"))post(L"probe-save-error|"+message.substr(6));
            else {post(L"studio-added|"+message);message=L"사용자 사전에 추가했습니다.";}
            post(message.starts_with(L"error|")?message:L"info|"+message,1);return;
        }
        if(action.starts_with(L"probe")){post(message.starts_with(L"error|")?message:L"info|"+message,1);return;}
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
    item(19,L"UNet 강조 기준…");
    item(20,L"이미지 저장 폴더 지정…",false,!busy);
    item(21,L"이미지 저장 폴더 기본값 복원",false,!busy);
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
    else if((id==20||id==21)&&!busy)try{
        std::filesystem::path next;
        if(id==20){
            std::filesystem::path initial;
            try{initial=imageFolder();}catch(...){}
            auto hr=ui::choose_folder(win,L"이미지 저장 폴더 지정",initial,next);
            if(hr==S_FALSE)return;
            if(FAILED(hr)||next.empty())throw Text(L"폴더 선택 창을 열 수 없습니다.");
        }
        setImageFolder(next);
        send(L"image-folder|"+imageFolder().native());
    }catch(const Text& e){send(L"error|"+e);}
    catch(...){send(L"error|이미지 저장 폴더를 확인하세요.");}
    else if(id==19) send(L"edit-unet-threshold");
    else if(id==18) MessageBox(win,resource(103).c_str(),L"WebView2",MB_OK);

}
HWND studioViewer{};
bool outputName(const Text& file){
    return file.size()<240&&file.starts_with(L"FW3_")&&file.ends_with(L".png")&&
           file.find_first_not_of(L"FW3_HRV0123456789.png")==Text::npos;
}
// History reads ComfyUI's text chunks before IDAT, never the compressed pixel stream.
Text pngHeader(const std::filesystem::path& dir,const Text& name){
    if(!outputName(name))return {};
    const auto path=dir/name;
    if(GetFileAttributesW(path.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)return {};
    std::ifstream in(path,std::ios::binary);
    std::string bytes(8,0);
    if(!in.read(bytes.data(),8)||bytes!="\x89PNG\r\n\x1a\n")return {};
    unsigned char h[8];
    for(int i=0;i<256&&in.read(reinterpret_cast<char*>(h),8);++i){
        auto n=DWORD(h[0])<<24|DWORD(h[1])<<16|DWORD(h[2])<<8|h[3];
        std::string_view type(reinterpret_cast<char*>(h+4),4);
        if(type=="IDAT"||type=="IEND"||n>32000000)break;
        if(type!="tEXt"&&type!="iTXt"){in.seekg(n+4,std::ios::cur);continue;}
        if(bytes.size()+12+n>2000000)break;
        bytes.append(reinterpret_cast<char*>(h),8);
        const auto start=bytes.size();
        bytes.resize(start+n+4);
        if(!in.read(bytes.data()+start,n+4))return {};
    }
    if(bytes.size()==8)return {};
    DWORD len{},flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    auto data=reinterpret_cast<const BYTE*>(bytes.data());
    if(!CryptBinaryToStringW(data,DWORD(bytes.size()),flags,nullptr,&len))return {};
    Text result(len,0);
    if(!CryptBinaryToStringW(data,DWORD(bytes.size()),flags,result.data(),&len))return {};
    result.resize(len);
    return result;
}
Text studioData(const Text& query){
    namespace fs=std::filesystem;
    auto dir=imageFolder();
    if(query.starts_with(L"preset")){
        auto folder=home()/L"GenerationPresets";
        fs::create_directories(folder);
        if(query==L"presets"){
            Text list;
            for(auto& e:fs::directory_iterator(folder)){
                auto p=e.path();
                if(p.extension()==L".json"&&p.stem().wstring().starts_with(L"FW3-")&&e.is_regular_file()&&!e.is_symlink())
                    list+=p.stem().wstring().substr(4)+L"\n";
            }
            return list;
        }
        if(query==L"preset-folder"){
            ShellExecute(nullptr,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);return {};
        }
        auto end=query.find(L'|');
        auto name=query.substr(7,end-7);
        if(name.empty()||name.size()>80||name.find_first_of(L"\\/:*?\"<>|\r\n")!=Text::npos)throw Text(L"프리셋 이름을 확인하세요.");
        auto p=folder/(L"FW3-"+name+L".json");
        if(end==Text::npos){
            if(fs::is_symlink(p)||fs::file_size(p)>4000000)throw Text(L"설정 파일을 확인하세요.");
            std::ifstream in(p,std::ios::binary);
            std::string data((std::istreambuf_iterator<char>(in)),{});
            Text out(data.size(),0);
            out.resize(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,data.data(),int(data.size()),out.data(),int(out.size())));
            return out;
        }
        auto json=query.substr(end+1);
        if(json.empty()||json.front()!=L'{'||json.size()>maxSettings/2)throw Text(L"설정 파일 크기를 확인하세요.");
        std::string bytes(json.size()*4,0);
        bytes.resize(WideCharToMultiByte(CP_UTF8,0,json.data(),int(json.size()),bytes.data(),int(bytes.size()),nullptr,nullptr));
        auto temp=p.wstring()+L"."+std::to_wstring(GetTickCount64())+L".tmp";
        auto handle=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(handle==INVALID_HANDLE_VALUE)throw Text(L"설정 파일을 만들 수 없습니다.");
        DWORD n{};
        bool ok=WriteFile(handle,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size();
        CloseHandle(handle);
        if(!ok||!MoveFileExW(temp.c_str(),p.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            DeleteFileW(temp.c_str());throw Text(L"설정 저장 실패");
        }
        return name;
    }
    if(query==L"history"){
        std::vector<std::pair<fs::file_time_type,Text>> list;
        if(fs::exists(dir))for(auto& entry:fs::directory_iterator(dir)){
            auto name=entry.path().filename().wstring();
            std::error_code ec;
            if(outputName(name)&&entry.is_regular_file(ec)&&!entry.is_symlink(ec))
                list.emplace_back(entry.last_write_time(ec),name);
        }
        std::sort(list.rbegin(),list.rend());
        Text lines;
        for(auto& item:list)lines+=item.second+L"\t"+std::to_wstring(item.first.time_since_epoch().count())+L"\n";
        return lines;
    }
    if(query.starts_with(L"headers ")){
        Text headers;
        std::wistringstream files(query.substr(8));
        Text name;
        while(files>>name && headers.size()<2000000)headers+=pngHeader(dir,name)+L"\n";
        return headers;
    }
    if(query==L"index")return probeIndex();
    if(query.starts_with(L"probe "))return probeResult(query.substr(6));
    bool preview=query.starts_with(L"preview ");
    auto file=query.substr(query.find(L' ')+1);
    if(!outputName(file))throw Text(L"파일 이름을 확인하세요.");
    auto path=dir/file;
    if((GetFileAttributesW(path.c_str())&FILE_ATTRIBUTE_REPARSE_POINT))throw Text(L"결과 파일이 없습니다.");
    std::ifstream f(path,std::ios::binary);
    if(!f)throw Text(L"파일을 읽을 수 없습니다.");
    auto size=fs::file_size(path);
    if(size>32000000)throw Text(L"파일이 너무 큽니다.");
    std::vector<BYTE> bytes(size_t(preview?size:std::min<uintmax_t>(size,2000000)),0);
    if(!f.read(reinterpret_cast<char*>(bytes.data()),bytes.size()))throw Text(L"파일 읽기 실패");
    DWORD len=0,flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    if(!CryptBinaryToStringW(bytes.data(),DWORD(bytes.size()),flags,nullptr,&len))throw Text(L"데이터 변환 실패");
    Text encoded(len,0);
    if(!CryptBinaryToStringW(bytes.data(),DWORD(bytes.size()),flags,encoded.data(),&len))throw Text(L"데이터 변환 실패");
    encoded.resize(len);return encoded;
}
void studioCommand(const Text& s){
    if(s.starts_with(L"studio-toast|")){
        DWORD pid{};
        GetWindowThreadProcessId(studioViewer,&pid);
        if(layerViewer(pid)&&s.size()<1024){
            COPYDATASTRUCT data{0x46573342,DWORD((s.size()-13)*sizeof(wchar_t)),const_cast<wchar_t*>(s.data()+13)};
            SendMessageTimeoutW(studioViewer,WM_COPYDATA,WPARAM(win),LPARAM(&data),SMTO_ABORTIFHUNG,100,nullptr);
        }
        return;
    }
    auto pos=s.find(L'|',7);
    if(pos==Text::npos||pos>20||s.size()>maxSettings/2+128)return;
    std::thread([id=s.substr(7,pos-7),query=s.substr(pos+1)]{
        Text reply=L"studio-data|"+id+L"|";
        try{reply+=L"ok|"+studioData(query);}
        catch(const Text& error){reply+=L"error|"+error;}
        catch(...){reply+=L"error|작업 데이터를 읽지 못했습니다.";}
        auto msg=new Text(std::move(reply));
        if(!PostMessage(win,update,0,reinterpret_cast<LPARAM>(msg)))delete msg;
    }).detach();
}
void command(const Text& s) {
    if(s.starts_with(L"tool-tabs ")){placeToolTabs(s.substr(10));return;}
    if(s==L"tool-focus"){if(IsWindowVisible(toolTabs.window()))SetFocus(toolTabs.window());return;}
    if(s.starts_with(L"studio-")){studioCommand(s);return;}
    if(s==L"updates"){
        std::thread([]{
            Text reply=L"updates|";
            try{reply+=checkUpdates();}
            catch(const Text& e){reply=L"updates-error|"+e;}
            catch(...){reply=L"updates-error|업데이트 정보를 가져오지 못했습니다.";}
            auto msg=new Text(std::move(reply));
            if(!PostMessage(win,update,0,reinterpret_cast<LPARAM>(msg)))delete msg;
        }).detach();
        return;
    }
    if(s.starts_with(L"layer-text|")){if(generating)updateLayerText(s.substr(11));return;}
    if(s.starts_with(L"unet-threshold ")){
        auto text=s.substr(15);
        if(text.empty()||text.size()>4||text.find_first_not_of(L"0123456789")!=Text::npos)return;
        DWORD v=std::stoul(text);
        if(!fw3::data::write(group,L"unetThreshold",&v,sizeof(v)))send(L"error|UNet 강조 기준을 저장하지 못했습니다.");
        else send(L"unet-threshold|"+std::to_wstring(v));
        return;
    }
    if(s.starts_with(L"save-layer|")){saveLayerSettings(s.substr(11));return;}
    if(generating && s==L"layer-stop"){stopLayers();return;}
    if(selected==L"@layer" && s==L"layer-folder"){
        try{
            auto folder=imageFolder();
            std::filesystem::create_directories(folder);openPath(folder.native());
        }catch(...){send(L"error|결과 폴더를 열 수 없습니다.");}
        return;
    }
    if(selected==L"@probe" && s.starts_with(L"copy-tag ") && s.size()>9 && s.size()<2048){
        auto tag=s.substr(9);
        send(ui::copy_text(win,tag)?L"probe-copied|"+tag:L"probe-copied|");
        return;
    }
    if(selected==L"@probe" && (s.starts_with(L"alias ") || s.starts_with(L"category "))){
        if(busy){send(L"probe-save-error|작업이 끝난 뒤 저장하세요.");return;}
        try{send((s.starts_with(L"category ")?L"probe-category|":L"probe-alias|")+perform(s,[](int,const Text&,const Text&){}));}
        catch(const Text& e){send(L"probe-save-error|"+e);}
        catch(...){send(L"probe-save-error|태그 변경을 저장할 수 없습니다.");}
        return;
    }
    if(busy) {
        if(probing && s==L"probe-cancel") {
            try {cancelProbe();send(L"busy|다음 연산 배치에서 취소합니다.");}
            catch(...) {send(L"busy|분석 준비가 끝난 뒤 다시 취소하세요.");}
        }
        return;
    }
    if(s==L"ready") {
        DWORD threshold=80,thresholdBytes=sizeof(threshold);
        if(fw3::data::read(group,L"unetThreshold",&threshold,thresholdBytes)&&threshold<=9999)
            send(L"unet-threshold|"+std::to_wstring(threshold));
        appearance();sendIcons();
        DWORD bytes=0;
        if(fw3::data::read(group,layerKey,nullptr,bytes)&&bytes&&bytes<=maxSettings&&bytes%sizeof(wchar_t)==0){
            Text value(bytes/sizeof(wchar_t),0);
            if(fw3::data::read(group,layerKey,value.data(),bytes))lastSettings=std::move(value);
        }
        send(L"layer-settings|"+lastSettings);
        try{send(L"image-folder|"+imageFolder().native());}catch(...){send(L"error|이미지 저장 위치를 다시 지정하세요.");}
        DWORD value=1,n=sizeof(value);
        fw3::data::read(group,L"tagSpaces",&value,n);
        send(value?L"probe-spaces|1":L"probe-spaces|0");
        task(s);return;
    }
    if(s.starts_with(L"select ")) {
        auto id=s.substr(7);
        auto list=apps();
        if(id==L"comfyui" || id==L"@layer" || id==L"@probe" || id==L"@disk" || std::find(list.begin(),list.end(),id)!=list.end()) {
            selected=id;
            showMode();
        }
        return;
    }
    if(selected==L"@disk"){if(s==L"disk"||s==L"disk-clean"||s==L"disk-compact-ui")task(s);return;}
    if(selected==L"@layer"){
        if(s.starts_with(L"add-tag ")){task(s);return;}
        if(s.starts_with(L"probe prompt|")||s.starts_with(L"probe inspect|")||s.starts_with(L"probe inspect-build|")){task(s);return;}
        if(s==L"layer-models"||s.starts_with(L"layer-view ")||s==L"stop")task(s);
        else if(s.starts_with(L"layer-show ")){
            auto name=s.substr(11);
            if(name.starts_with(L"FW3_")&&name.ends_with(L".png")&&name.find_first_not_of(L"FW3_HRV0123456789.png")==Text::npos){
                try{if(!viewLayer(imageFolder()/name))send(L"error|ImageView를 열 수 없습니다.");}
                catch(...){send(L"error|결과 파일을 찾을 수 없습니다.");}
            }
        }
        return;
    }
    if(selected==L"@probe") {
        if(s==L"tag-spaces 0" || s==L"tag-spaces 1"){
            DWORD value=s.back()==L'1';
            if(fw3::data::write(group,L"tagSpaces",&value,sizeof(value)))send(value?L"probe-spaces|1":L"probe-spaces|0");
            else send(L"error|복사 설정을 저장하지 못했습니다.");
        }
        else if(s==L"probe-folder")openPath((home()/L"KeywordProbe").wstring());
        else if(s==L"probe-refresh" || s==L"probe-dict" || s.starts_with(L"probe ") || s.starts_with(L"probe-read "))task(s);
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
    if(s==L"rollback"||s.starts_with(L"upgrade ")){task(s);return;}
    if(s==L"vram 0" || s==L"vram 1"){
        DWORD value=s.back()==L'1';
        const bool saved=fw3::data::write(group,L"dynamicVram",&value,sizeof(value));
        showMode();
        send(saved?L"info|다음 ComfyUI 시작부터 적용됩니다. 실행 중이면 중지 후 다시 실행하세요.":L"error|설정을 저장할 수 없습니다.");
        return;
    }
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
    auto page=resource(102);
    ui::install_web_controls(page);
    return web->NavigateToString(page.c_str());
}
void startWeb() {
    auto dir=home()/L"WebView2";
    if(FAILED(ui::create_webview_environment(dir.c_str(),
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
        layerWindow(hwnd);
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
    case WM_COPYDATA:{
        auto data=reinterpret_cast<const COPYDATASTRUCT*>(lp);
        DWORD pid{};GetWindowThreadProcessId(HWND(wp),&pid);
        if(!data||data->dwData!=0x46573341||!layerViewer(pid)||data->cbData>512||data->cbData<10||!data->lpData)return FALSE;
        Text key(static_cast<const wchar_t*>(data->lpData),data->cbData/sizeof(wchar_t));
        if(key[1]!=L'|'||Text(L"SFRUI").find(key[0])==Text::npos||!outputName(key.substr(2)))return FALSE;
        studioViewer=HWND(wp);
        if(key[0]==L'S')PostMessage(hwnd,WM_APP+57,pid,0);
        send(L"studio-key|"+key);return TRUE;
    }
    case WM_APP+57:
        if(layerViewer(DWORD(wp))){
            if(generating){interruptLayer();send(L"layer-interrupt");}
            if(IsIconic(hwnd))ShowWindow(hwnd,SW_RESTORE);
            SetForegroundWindow(hwnd);
            if(controller)controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            send(L"layer-return");
        }
        return 0;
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
    case WM_NOTIFY:{
        const auto header=reinterpret_cast<const NMHDR*>(lp);
        if(header&&header->hwndFrom==toolTabs.window()&&header->code==TCN_SELCHANGE){
            send(L"tool-page|"+std::to_wstring(toolTabs.selected()));return 0;
        }
        break;
    }
    case WM_COMMAND:
        if(LOWORD(wp)==1) task(L"scan");
        if(LOWORD(wp)==2) menu();
        return 0;
    case update: {
        std::unique_ptr<Text> s(reinterpret_cast<Text*>(lp));
        if(s->starts_with(L"state|")) ready=s->starts_with(L"state|1|1|");
        if(wp) {
            busy=false;probing=false;generating=false;EnableWindow(refresh,TRUE);
            DWORD n=sizeof(cpu);fw3::data::read(group,L"cpu",&cpu,n);
            showMode();
        }
        send(*s);
        if((wp==2 || wp==3) && minimizeOnLaunch()) ShowWindow(hwnd,SW_MINIMIZE);
        return 0;
    }
    case WM_CLOSE:
        if(busy) {ShowWindow(hwnd,SW_MINIMIZE);return 0;}
        if(closing)return 0;
        if(web){
            closing=true;
            // Flush edits even if the web form's debounce timer hasn't fired yet.
            if(SUCCEEDED(web->ExecuteScript(L"window.layerSnapshot?.()",
                Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [hwnd](HRESULT hr,LPCWSTR json)->HRESULT{
                        if(IsWindow(hwnd)){
                            if(SUCCEEDED(hr)&&json)saveLayerSettings(json);
                            PostMessage(hwnd,finishClose,0,0);
                        }
                        return S_OK;
                    }).Get()))){
                SetTimer(hwnd,closeTimeout,1200,nullptr);
                return 0;
            }
        }
        [[fallthrough]];
    case finishClose:
        KillTimer(hwnd,closeTimeout);
        if(controller) controller->Close();
        web.Reset();controller.Reset();DestroyWindow(hwnd);return 0;
    case WM_TIMER:
        if(wp==closeTimeout&&closing){PostMessage(hwnd,finishClose,0,0);return 0;}
        break;
    case WM_DESTROY: PostQuitMessage(0);return 0;
    }
    return DefWindowProc(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR args,int show) {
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
    // Reconnect an existing generation result after upgrading both apps.
    const Text resume=L"--resume-layer ";
    if(args && Text(args).starts_with(resume)){
        selected=L"@layer";
        command(L"layer-show "+Text(args+resume.size()));
    }
    MSG msg{};
    while(GetMessage(&msg,nullptr,0,0)>0) {
        if(msg.hwnd && msg.hwnd==toolTabs.window() && msg.message==WM_KEYDOWN &&
           (msg.wParam==VK_ESCAPE||msg.wParam==VK_TAB)){
            controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            send(msg.wParam==VK_ESCAPE?L"tool-close":L"tool-content");continue;
        }
        TranslateMessage(&msg);DispatchMessage(&msg);}
    CoUninitialize();
    return 0;
}
