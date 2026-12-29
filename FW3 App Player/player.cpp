#include "Fw3Data.hpp"
#include "Fw3AppLaunch.hpp"
#include "settings.hpp"
#include <fstream>
#include <iostream>
#include <algorithm>
#include <vector>
#include <map>
#include <cstdio>
#include <cwctype>
#include <string_view>
#include <shellapi.h>

namespace fs=std::filesystem;
using S=std::wstring;
fs::path root,sdk,adb,emu;
// Android tools use an isolated profile. Shell links must resolve against
// the signed-in Windows user's actual Desktop and Programs folders.
struct AndroidEnvironment {
    LPWCH block{};
    ~AndroidEnvironment(){if(block)FreeEnvironmentStringsW(block);}
} androidEnvironment;
#include "lab/wheel_data.hpp"

void fail(const char* msg){throw std::runtime_error(msg);}
S quote(const fs::path& p){return L"\""+p.native()+L"\"";}
struct Handle {
    HANDLE h=nullptr;
    ~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}
};
struct Result { DWORD code; std::string text; };
Result exec(const fs::path& exe,const S& args,DWORD timeout=8000){
    auto cmd=quote(exe)+L" "+args;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle log{CreateFileW(L"NUL",GENERIC_WRITE|GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr)};
    Handle rd,wr;
    if(timeout&&(!CreatePipe(&rd.h,&wr.h,&sa,0)||!SetHandleInformation(rd.h,HANDLE_FLAG_INHERIT,0)))fail("Pipe failed");
    const auto output=timeout?wr.h:log.h;
    PROCESS_INFORMATION pi{};
    if(log.h==INVALID_HANDLE_VALUE || !fw3::app::launch_cli_command(exe,std::move(cmd),log.h,output,output,
            pi,CREATE_NO_WINDOW,root.c_str(),androidEnvironment.block))
        fail("도구 실행 실패. FW3 App Player의 SDK 경로를 확인하세요.");
    CloseHandle(pi.hThread);Handle child{pi.hProcess};
    if(!timeout)return {0,{}};
    CloseHandle(wr.h);wr.h=nullptr;
    auto start=GetTickCount64();
    Result r{};
    for(;;){
        DWORD available=0,n=0;
        char buf[8192];
        if(PeekNamedPipe(rd.h,nullptr,0,nullptr,&available,nullptr)&&available&&ReadFile(rd.h,buf,sizeof(buf),&n,nullptr)){
            if(r.text.size()<16*1024*1024)r.text.append(buf,n);
        }else if(WaitForSingleObject(child.h,25)==WAIT_OBJECT_0){
            if(!PeekNamedPipe(rd.h,nullptr,0,nullptr,&available,nullptr)||!available)break;
        }
        if(GetTickCount64()-start>timeout){TerminateProcess(child.h,1);fail("명령 대기 시간이 초과됐습니다.");}
    }
    GetExitCodeProcess(child.h,&r.code);return r;
}
Result device(const S& args,DWORD timeout=8000){
    return exec(adb,S(L"-P 5047 -s ")+serial()+L" "+args,timeout);
}
bool owned(){
    auto r=device(L"emu avd name");
    return !r.code&&r.text.substr(0,r.text.find_first_of("\r\n"))==(lab?"FW3Lab":"FW3");
}
void reportBoot(BootStep step){
    if(lab)if(auto w=FindWindowW(playerClass(),nullptr))
        PostMessageW(w,bootProgressMessage,static_cast<WPARAM>(step),0);
}
bool booted(bool starting=false){
    auto r=device(L"shell getprop sys.boot_completed");
    if(starting&&!r.code)reportBoot(BootStep::system);
    return !r.code&&r.text.starts_with("1");
}
void labInput(){
    const auto bridge=profile(root)/L"wheel.jar";
    if(device(L"shell sha256sum /data/local/tmp/fw3-wheel.jar").text.starts_with(FW3_WHEEL_SHA256))return;
    std::ofstream stream(bridge,std::ios::binary);
    stream.write(reinterpret_cast<const char*>(wheelJar),sizeof(wheelJar));
    stream.close();
    if(!stream||device(L"push "+quote(bridge)+L" /data/local/tmp/fw3-wheel.new").code||
       device(L"shell \"chmod 444 /data/local/tmp/fw3-wheel.new && mv /data/local/tmp/fw3-wheel.new /data/local/tmp/fw3-wheel.jar\"").code)
        fail("AOSP 입력 도구 설치 실패");
}
bool pausedLab(){
    return lab&&device(L"emu avd status").text.find("stopped")!=std::string::npos;
}
void applyKeyboard(const Device& d){
    const auto result=device(d.screenKeyboard?
        L"shell settings put secure show_ime_with_hard_keyboard 1":
        L"shell settings put secure show_ime_with_hard_keyboard 0");
    if(result.code||!result.text.empty())fail("화면 키보드 설정 적용 실패");
}
// Android can report sys.boot_completed=1 before the display can take
// focus. Check both sides of the window/input handoff, without reading pixels.
bool displayReady(){
    const auto probe=device(L"shell \"dumpsys -t 2 window displays 2>/dev/null | grep -q 'mCurrentFocus=Window{' && "
        L"dumpsys -t 2 input 2>/dev/null | grep -A1 'FocusedWindows:' | grep -q 'displayId=0, name=' && "
        L"dumpsys -t 2 SurfaceFlinger --list 2>/dev/null | grep -q . && echo ready\"",8500);
    return !probe.code&&probe.text.starts_with("ready");
}
bool waitDisplay(){
    const auto deadline=GetTickCount64()+5000;
    do{
        if(displayReady())return true;
        Sleep(350);
    }while(GetTickCount64()<deadline);
    return false;
}
void recoverDisplay(const char* stage){
    if(!lab||!owned())fail("AOSP 연결을 확인하세요.");
    std::ofstream log(profile(root)/L"last-display-recovery.log",std::ios::trunc);
    log<<"stage="<<stage<<"\nreboot requested"<<std::endl;
    auto id=device(L"shell cat /proc/sys/kernel/random/boot_id");
    if(id.code||id.text.size()<36||device(L"reboot").code)fail("AOSP 화면 복구를 시작하지 못했습니다.");
    auto until=GetTickCount64()+90000;
    while(GetTickCount64()<until){
        Sleep(500);
        auto next=device(L"shell cat /proc/sys/kernel/random/boot_id");
        if(!next.code&&next.text.size()>=36&&next.text!=id.text&&booted()&&owned()&&waitDisplay()){
            log<<"display ready\n";
            return;
        }
    }
    fail("Android 재시작 후에도 화면이 준비되지 않았습니다.");
}
bool start(bool freshIfStopped=false,bool provisioning=false){
    const bool cold=!owned();
    const bool resume=!cold&&pausedLab();
    if(cold){
        auto list=exec(adb,L"-P 5047 devices");
        if(list.code||list.text.find(lab?"emulator-5578":"emulator-5576")!=std::string::npos)
            fail("가상 기기가 시작 중이거나 지정 포트가 사용 중입니다.");
        Device d;d.load(profile(root));d.resolve(FindWindowW(playerClass(),nullptr));
        if(!d.apply(root))fail("기기 설정을 저장하지 못했습니다.");
        reportBoot(BootStep::emulator);
        S args=L"-avd FW3 -port 5576 -no-snapshot -feature -QuickbootFileBacked";
        if(lab){
            std::ifstream config(root/L"avd/FW3Lab.avd/config.ini");
            std::string line;
            fs::path image;
            while(std::getline(config,line)){
                if(!line.starts_with("image.sysdir.1"))continue;
                const auto equal=line.find('=');
                if(equal==std::string::npos)continue;
                const auto begin=line.find_first_not_of(" \t",equal+1);
                if(begin==std::string::npos)break;
                const auto end=line.find_last_not_of(" \t\r");
                image=sdk/fs::path(std::u8string(line.begin()+begin,line.begin()+end+1));
                break;
            }
            bool minigbm=false;
            if(!image.empty()){
                std::ifstream features(image/L"advancedFeatures.ini");
                while(std::getline(features,line)){
                    std::erase_if(line,[](char c){return c==' '||c=='\t'||c=='\r';});
                    if(line=="Minigbm=on"){minigbm=true;break;}
                }
            }
            args=L"-avd FW3Lab -port 5578 -no-snapshot -systemui-renderer skiavk";
            if(minigbm){
                args+=L" -feature Vulkan,Minigbm,-VulkanSnapshots";
            }else{
                // The legacy ranchu allocator leaves some Vulkan HWUI frames blank.
                args+=L" -append-userspace-opt androidboot.debug.hwui.renderer=skiagl"
                      L" -feature Vulkan,-VulkanSnapshots,-VulkanVirtualQueue,-GLDirectMem,-VulkanUseDedicatedAhbMemoryType";
            }
        }
        if(provisioning)args+=L" -qt-hide-window";
        exec(emu,args+L" -gpu host -accel on -no-boot-anim -no-metrics",0);
    }else if(resume&&device(L"emu avd start").code)fail("가상 기기 재개 실패");
    const auto deadline=GetTickCount64()+120000;
    // Wait on the ADB transport instead of launching a new client every
    // 90 ms while the emulator restores RAM and graphics.
    if(cold&&lab&&device(L"wait-for-device",120000).code)
        fail("AOSP 기기 연결 실패");
    while(GetTickCount64()<deadline){
        if(booted(true)&&owned()){
            bool checkTransition=lab&&cold&&!freshIfStopped;
            if(checkTransition&&!waitDisplay()){
                recoverDisplay("boot");
                checkTransition=false;
            }
            if(cold||resume){
                Device d;d.load(profile(root));
                applyKeyboard(d);
            }
            if(lab){
                reportBoot(BootStep::input);
                labInput();
                reportBoot(BootStep::finish);
            }
            return checkTransition;
        }
        Sleep(lab?90:900);
    }
    fail("Android 부팅을 확인할 수 없습니다. WHPX와 그래픽 드라이버를 확인하세요.");
    return false;
}
void check(Result r){
    if(r.code||r.text.find("Error:")!=std::string::npos||r.text.find("Failure [")!=std::string::npos)
        throw std::runtime_error(r.text.empty()?"Android 명령 실패":r.text);
    std::cout<<r.text;
}
void prepareNewAosp(){
    const auto avd=root/L"avd/FW3Lab.avd";
    const auto pending=avd/L"fw3-provision-pending";
    if(owned())fail("신규 기기를 준비하려면 AOSP를 먼저 종료하세요.");
    if(!fs::exists(pending)){
        if(fs::exists(avd/L"userdata-qemu.img")||fs::exists(avd/L"userdata-qemu.img.qcow2")){
            std::cout<<"existing-data\n";
            return;
        }
        std::ofstream marker(pending);
        if(!marker)fail("기기 준비 상태를 저장하지 못했습니다.");
    }
    try{
        start(true,true);
        if(!waitDisplay())fail("Android 홈 화면 준비를 확인하지 못했습니다.");
        const auto home=device(L"shell cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.HOME");
        if(home.code||home.text.find("com.fw3.home/android.app.NativeActivity")==std::string::npos)
            fail("기본 FW3 홈이 준비되지 않았습니다.");
        const auto sync=device(L"shell sync",30000);
        if(sync.code||device(L"emu kill").code)fail("Android 데이터 저장 또는 종료에 실패했습니다.");
        const auto deadline=GetTickCount64()+45000;
        while(GetTickCount64()<deadline){
            const auto list=exec(adb,L"-P 5047 devices");
            if(!list.code&&list.text.find("emulator-5578")==std::string::npos){
                fs::remove(pending);
                std::cout<<"prepared\n";
                return;
            }
            Sleep(200);
        }
        fail("준비한 Android 기기의 종료를 확인하지 못했습니다.");
    }catch(...){
        if(owned())device(L"emu kill");
        throw;
    }
}
void launch(const S& pkg,bool dedicated=false){
    auto r=device(L"shell cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.LAUNCHER "+pkg);
    std::istringstream lines(r.text);
    std::string line;
    while(!r.code && std::getline(lines,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(!S(line.begin(),line.end()).starts_with(pkg+L"/")||
           line.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._$/")!=std::string::npos)continue;
        S command=dedicated?L"shell am start -W -f 0x10200000":L"shell am start";
        check(device(command+L" -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n '"+S(line.begin(),line.end())+L"'",dedicated?30000:8000));
        return;
    }
    fail("앱이 설치되지 않았거나 실행 가능한 시작 화면이 없습니다.");
}
void env(const wchar_t* name,const fs::path& path){SetEnvironmentVariableW(name,path.c_str());}
void init(){
    wchar_t original[32768]{};
    GetEnvironmentVariableW(L"USERPROFILE",original,32768);
    root=fw3::data::directory(L"FW3 App Player");
    if(root.empty())fail("문서 폴더를 찾지 못했습니다.");
    sdk=root/L"sdk";emu=sdk/L"emulator/emulator.exe";adb=sdk/L"platform-tools/adb.exe";
    fs::create_directories(root/L"temp");
    env(L"ANDROID_HOME",sdk);env(L"ANDROID_SDK_ROOT",sdk);
    env(L"ANDROID_USER_HOME",root/L".android");env(L"ANDROID_EMULATOR_HOME",root/L".android");
    env(L"ANDROID_AVD_HOME",root/L"avd");env(L"ANDROID_SDK_HOME",root);
    env(L"ANDROID_PREFS_ROOT",root);env(L"USERPROFILE",root);env(L"HOME",root);
    env(L"TEMP",root/L"temp");env(L"TMP",root/L"temp");
    env(L"ANDROID_ADB_SERVER_PORT",L"5047");env(L"ADB_MDNS_AUTO_CONNECT",L"0");
    SetEnvironmentVariableW(L"ADB_SERVER_SOCKET",nullptr);
    SetEnvironmentVariableW(L"ANDROID_SERIAL",nullptr);
    androidEnvironment.block=GetEnvironmentStringsW();
    SetEnvironmentVariableW(L"USERPROFILE",*original?original:nullptr);
    if(!androidEnvironment.block)fail("Android 환경 준비 실패");
}
#include <bcrypt.h>
#include <array>
#include <iomanip>
#include <sstream>
std::string checksum(const fs::path& f){
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_HASH_HANDLE hash{};
    struct Close {BCRYPT_ALG_HANDLE& alg; BCRYPT_HASH_HANDLE& hash;
        ~Close(){if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);}
    } cleanup{alg,hash};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA1_ALGORITHM,nullptr,0)||BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0))fail("checksum");
    std::ifstream in(f,std::ios::binary);
    std::vector<unsigned char> buf(256*1024);
    while(in.read(reinterpret_cast<char*>(buf.data()),buf.size())||in.gcount())
        if(BCryptHashData(hash,buf.data(),ULONG(in.gcount()),0))fail("checksum");
    unsigned char digest[20];
    if(!in.eof()||BCryptFinishHash(hash,digest,20,0))fail("checksum");
    std::ostringstream hex;for(auto c:digest)hex<<std::hex<<std::setfill('0')<<std::setw(2)<<int(c);
    return hex.str();
}
void setup(){
    wchar_t sys[MAX_PATH]{};GetSystemDirectoryW(sys,MAX_PATH);
    const fs::path system=sys;
    const auto temp=root/L"setup", image=sdk/L"system-images/android-35/google_apis_playstore";
    fs::create_directories(temp);
    auto package=[&](S name,const char* digest,const fs::path& dest,const fs::path& target){
        std::string installed;
        std::ifstream(temp/(target.filename().wstring()+L".ok"))>>installed;
        if(installed==digest&&fs::exists(target)&&fs::exists(target.parent_path()/L"source.properties"))return;
        fs::create_directories(dest);
        const auto file=temp/L"package.zip";
        if(exec(system/L"curl.exe",L"-q -fsSL --proto =https --retry 2 -o "+quote(file)+L" https://dl.google.com/android/repository/"+name,3600000).code)
            fail("Google SDK 다운로드 실패");
        if(checksum(file)!=digest)fail("공식 패키지 검사 실패");
        if(exec(system/L"tar.exe",L"-xf "+quote(file)+L" -C "+quote(dest),600000).code||!fs::exists(target))fail("SDK 압축 해제 실패");
        fs::remove(file);
        std::ofstream(temp/(target.filename().wstring()+L".ok"))<<digest;
    };
    package(L"platform-tools_r37.0.3-win.zip","7fea85bc18d0480bc81d3603952d666f49496e5a",sdk,adb);
    package(L"emulator-windows_x64-16970787.zip","7599293267e61ce67423f87848ff8219da09258b",sdk,emu);
    package(L"sys-img/google_apis_playstore/x86_64-35_r09.zip","2f0054868e6aab3c098acd3decba17a82aed4176",image,image/L"x86_64/system.img");
    for(auto name:{L"aarch64-headless",L"armel-headless",L"i386-headless",L"x86_64-headless",L"aarch64",L"armel",L"i386"})
        fs::remove(sdk/L"emulator/qemu/windows-x86_64"/(S(L"qemu-system-")+name+L".exe"));
    for(auto name:{L"fastboot.exe",L"etc1tool.exe",L"hprof-conv.exe",L"sqlite3.exe"})fs::remove(adb.parent_path()/name);
    const auto avd=root/L"avd/FW3.avd";
    fs::create_directories(avd);fs::create_directories(root/L".android");
    if(!fs::exists(avd/L"config.ini")){
        std::ofstream config(avd/L"config.ini");
        config<<R"cfg(AvdId=FW3
avd.ini.displayname=FW3 App Player
PlayStore.enabled=true
abi.type=x86_64
hw.cpu.arch=x86_64
hw.cpu.ncore=4
hw.ramSize=4096
vm.heapSize=384
hw.lcd.width=1080
hw.lcd.height=2400
hw.lcd.density=420
hw.keyboard=yes
hw.gpu.enabled=yes
hw.gpu.mode=host
hw.camera.back=none
hw.camera.front=none
hw.sdCard=no
showDeviceFrame=no
skin.dynamic=yes
disk.dataPartition.size=8G
image.sysdir.1=system-images/android-35/google_apis_playstore/x86_64/
tag.id=google_apis_playstore
tag.display=Google Play
fastboot.forceColdBoot=yes
fastboot.forceFastBoot=no
)cfg";
        if(!config.flush())fail("가상 기기 설정 저장 실패");
    }
    auto path=avd.u8string();
    std::ofstream index(root/L"avd/FW3.ini");
    index<<"avd.ini.encoding=UTF-8\npath="<<reinterpret_cast<const char*>(path.c_str())<<"\ntarget=android-35\n";
    if(!index.flush())fail("가상 기기 등록 실패");
    exec(system/L"compact.exe",L"/c /i /q /s:"+quote(sdk),600000);
    std::cout<<"ready\n";
}

#include "tasks.hpp"
#include "shortcuts.hpp"
void updateShortcuts(){
    if(!lab)return;
    try {androidApp::sync();}
    catch(const std::exception& ex){std::cerr<<"바로가기: "<<ex.what()<<"\n";}
}
#include "lab/trim.hpp"
void directCommand(int argc,wchar_t** argv){
    if(!lab||argc<3)fail("fw3player --lab direct <command>");
    S command=argv[2];
    if(argc==6&&command==L"wheel")command=S(argv[3])+L" "+argv[4]+L" "+argv[5];
    else if(argc==4&&command==L"key")command=S(L"key ")+argv[3];
    else if(argc!=3||command==L"wheel")fail("fw3player --help");
    std::string bytes;
    for(auto ch:command){if(ch>127)fail("ASCII input required");bytes+=char(ch);}
    if(bytes.empty()||bytes.size()>96)fail("invalid command");
    HWND target=FindWindowW(playerClass(),nullptr);
    COPYDATASTRUCT data{0x46573331,DWORD(bytes.size()),bytes.data()};
    DWORD_PTR result{};
    if(!target||!SendMessageTimeoutW(target,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),
          SMTO_ABORTIFHUNG|SMTO_BLOCK,1000,&result)||!result)
        fail("FW3 Lab 직접 연결이 없거나 명령이 잘못되었습니다.");
    std::cout<<"sent\n";
}
int wmain(int argc,wchar_t** argv){
    for(auto id:{STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE})
        SetHandleInformation(GetStdHandle(id),HANDLE_FLAG_INHERIT,0);
    SetConsoleOutputCP(CP_UTF8);
    try{
        if(argc>1&&(S(argv[1])==L"--lab"||S(argv[1])==L"--aosp")){lab=true;--argc;++argv;}
        S op=argc>1?argv[1]:L"--help";
        if(op==L"--help"){
            std::cout<<"fw3player [--aosp | --lab] start | play | install <file.apk> | run <package> | list | status | stop | accel | setup --accept-sdk-license\n"
              "fw3player --aosp run <package> --window | shortcuts sync | shortcuts desktop <package>\n"
              "fw3player --aosp prepare  Prepare the data of a newly configured device and shut it down\n"
              "fw3player [--aosp] keyboard [on | off | apply]\n"
              "fw3player --lab direct home | back | apps | louder | quieter | mute | wheel <x> <y> <steps>\n"
              "fw3player --lab direct key left|right|up|down|enter|tab|esc|space|pgup|pgdn|backspace\n"
              "fw3player --lab suspend | resume | trim | restore-services\n"
              "apps | home | back | recent | rotate | louder | quieter | mute | config [auto|fhd|qhd|custom width height dpi cores ramMB fps]\n"
              "catalog | tasks | close-task --id <id> <package> | focus-task --id <id> <package>\n"
              "start/play/run/install open the FW3 Android 15 device. Setup terms: https://developer.android.com/studio/terms\n";return 0;
        }
        if(op==L"direct"){directCommand(argc,argv);return 0;}
        if(lab&&op==L"run"&&argc==4&&S(argv[3])==L"--window"){
            S pkg=argv[2];
            if(!androidApp::valid(pkg))fail("패키지 이름을 확인하세요.");
            auto exe=androidApp::gui();
            auto cmd=quote(exe)+L" --aosp-app "+pkg;
            STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
            if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi))
                fail("전용 창 실행 실패");
            CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return 0;
        }
        init();
        if(lab){fs::create_directories(profile(root));if(op==L"setup"||op==L"play")fail("AOSP 실험판은 Play 스토어를 사용하지 않습니다.");}
        Handle mutex{CreateMutexW(nullptr,FALSE,lab?L"Local\\FW3AppPlayerAospCommand":L"Local\\FW3AppPlayerCommand")};
        if(!mutex.h||WaitForSingleObject(mutex.h,op.ends_with(L"-task")?2000:0)==WAIT_TIMEOUT)fail("다른 작업이 진행 중입니다.");
        if(op==L"setup"&&argc==3&&S(argv[2])==L"--accept-sdk-license"){setup();return 0;}
        if(op==L"keyboard"){
            Device d;d.load(profile(root));
            if(argc==2){std::cout<<(d.screenKeyboard?"on\n":"off\n");return 0;}
            if(argc!=3)fail("fw3player --help");
            const S mode=argv[2];
            if(mode==L"on"||mode==L"off"){
                d.screenKeyboard=mode==L"on";
                if(!d.save(profile(root)))fail("설정 저장 실패");
            }else if(mode!=L"apply")fail("fw3player --help");
            if(owned()&&!pausedLab()&&booted())applyKeyboard(d);
            else if(mode==L"apply")fail("다음 기기 시작 시 화면 키보드 설정이 적용됩니다.");
            return 0;
        }
        if(lab&&op==L"shortcuts"&&argc>=3){
            S action=argv[2];
            if(action==L"sync"&&argc==3){
                if(!owned()||pausedLab()||!booted())fail("AOSP를 먼저 시작하세요.");
                labInput();androidApp::sync();
            }else if(action==L"desktop"&&argc==4&&androidApp::valid(argv[3])){
                androidApp::Apartment apartment;androidApp::shortcut(argv[3],true);
            }else if(action==L"clean"&&argc==3){
                androidApp::Apartment apartment;androidApp::prune({});
            }else fail("fw3player --help");
            return 0;
        }
        if(op==L"config"){
            Device d;d.load(profile(root));
            if(argc>2){
                S mode=argv[2];
                d.mode=mode==L"auto"?0:mode==L"fhd"?1:mode==L"qhd"?2:mode==L"custom"?3:-1;
                if(d.mode<0||(argc!=9&&(argc!=3||d.mode==3)))fail("fw3player --help");
                for(int i=1;argc==9&&i<7;i++){
                    wchar_t* end{};auto value=wcstol(argv[i+2],&end,10);
                    if(*end||value<Device::low[i]||value>Device::high[i])fail("설정 범위를 확인하세요.");
                    d.field(i)=value;
                }
                if(!d.save(profile(root)))fail("설정 저장 실패");
            }
            d.resolve(FindWindowW(playerClass(),nullptr));
            std::cout<<d.mode<<" "<<d.width<<"x"<<d.height<<" dpi="<<d.dpi<<" cores="<<d.cpu<<" ramMB="<<d.ram<<" fps="<<d.fps<<"\n";return 0;
        }
        if(!fs::exists(emu)||!fs::exists(adb)||!fs::exists(root/avdIndex()))fail("Android 도구 설치가 필요합니다.");
        if(lab&&argc==2&&op==L"prepare"){prepareNewAosp();return 0;}
        if(lab&&argc==2&&(op==L"suspend"||op==L"resume")){
            if(!owned())fail("FW3Lab을 먼저 시작하세요.");
            check(device(op==L"suspend"?L"emu avd stop":L"emu avd start"));
            if(op==L"resume"&&booted()){
                Device d;d.load(profile(root));applyKeyboard(d);
            }
            return 0;
        }
        if(lab&&argc==2&&(op==L"trim"||op==L"restore-services")){configureLab(op==L"restore-services");return 0;}
        if(op==L"accel"){check(exec(sdk/L"emulator/emulator-check.exe",L"accel"));return 0;}
        if((argc==2&&op==L"recent")||op==L"catalog"||op==L"tasks"||op==L"close-task"||op==L"focus-task"){
            if(op.ends_with(L"-task")&&(argc!=5||(S(argv[2])!=L"--id"&&!(op==L"close-task"&&S(argv[2])==L"--picker"))))fail("fw3player --help");
            pickerCommand(op,argc,argv);return 0;
        }
        if(argc==2&&(op==L"apps"||op==L"rotate"||op==L"back"||op==L"home"||op==L"louder"||op==L"quieter"||op==L"mute")){
            if(!owned()||!booted())fail("Android를 먼저 시작하세요.");
            if(op==L"apps"){
                check(device(L"shell am start -f 0x10008000 -n com.fw3.home/.Picker"));
            }else if(op==L"rotate"){
                check(device(L"emu rotate"));
            }else{
                auto key=op==L"back"?L"BACK":op==L"home"?L"HOME":op==L"louder"?L"VOLUME_UP":op==L"quieter"?L"VOLUME_DOWN":L"VOLUME_MUTE";
                check(device(S(L"shell input keyevent ")+key));
            }
            return 0;
        }
        if(op==L"status"||op==L"stop"||op==L"list"){
            if(!owned()){
                if(op==L"list")fail("Android가 실행 중이 아닙니다.");
                std::cout<<"stopped\n";return 0;
            }
            if(op==L"stop"){
                check(device(L"emu kill"));
                // The other AVD may still be using this ADB server.
            }else if(op==L"list")check(device(L"shell pm list packages -3"));
            else std::cout<<(pausedLab()?"suspended\n":booted()?"ready\n":"booting\n");
            return 0;
        }
        if(op==L"install"&&argc==3){
            fs::path apk=fs::absolute(argv[2]);
            if(!fs::is_regular_file(apk)||_wcsicmp(apk.extension().c_str(),L".apk"))fail("APK 파일을 선택하세요.");
            start();
            check(device(L"install -r "+quote(apk),300000));
            updateShortcuts();
            // Re-delivering HOME to the foreground singleTask activity triggers
            // onResume's catalog refresh without bringing a background app forward.
            device(L"shell \"if dumpsys window | grep mCurrentFocus | grep -Fq com.fw3.home/android.app.NativeActivity; then "
                   L"am start -W -a android.intent.action.MAIN -c android.intent.category.HOME -n com.fw3.home/android.app.NativeActivity; fi\"");
            return 0;
        }
        if(op==L"run"&&(argc==3||(lab&&argc==4&&(S(argv[3])==L"--fresh-if-stopped"||S(argv[3])==L"--dedicated")))){
            S pkg=argv[2];
            if(pkg.empty()||pkg.size()>255||pkg.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._")!=S::npos)
                fail("패키지 이름을 확인하세요.");
            const bool dedicated=argc==4;
            const bool checkTransition=start(dedicated&&S(argv[3])==L"--fresh-if-stopped");
            if(!dedicated||!checkTransition){launch(pkg,dedicated);return 0;}
            // A task transition can be the first operation to block on
            // captureLayersSync. Don't reboot for a normal app launch error.
            bool launchFailed=false;
            try{launch(pkg,true);}
            catch(const std::runtime_error&){
                if(waitDisplay())throw;
                launchFailed=true;
            }
            if(!launchFailed&&waitDisplay())return 0;
            recoverDisplay(launchFailed?"launch-error":"transition");
            Device d;d.load(profile(root));applyKeyboard(d);labInput();
            launch(pkg,true);
            return 0;
        }
        if((op==L"start"||op==L"play")&&argc==2){
            start();
            if(op==L"play")launch(L"com.android.vending");
            else {check(device(L"shell input keyevent KEYCODE_HOME"));updateShortcuts();}
            return 0;
        }
        fail("fw3player --help");
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
