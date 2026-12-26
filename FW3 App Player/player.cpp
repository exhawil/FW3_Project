#include "Fw3Data.hpp"
#include "settings.hpp"
#include <fstream>
#include <iostream>
#include <algorithm>
#include <vector>
#include <cstdio>
#include <cwctype>
#include <string_view>
#include <shellapi.h>

namespace fs=std::filesystem;
using S=std::wstring;
fs::path root,sdk,adb,emu;
constexpr auto serial=L"emulator-5576";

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
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags=STARTF_USESTDHANDLES;si.hStdInput=log.h;
    si.hStdOutput=si.hStdError=timeout?wr.h:log.h;
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,root.c_str(),&si,&pi))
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
            if(r.text.size()<1048576)r.text.append(buf,n);
        }else if(WaitForSingleObject(child.h,25)==WAIT_OBJECT_0){
            if(!PeekNamedPipe(rd.h,nullptr,0,nullptr,&available,nullptr)||!available)break;
        }
        if(GetTickCount64()-start>timeout){TerminateProcess(child.h,1);fail("명령 대기 시간이 초과됐습니다.");}
    }
    GetExitCodeProcess(child.h,&r.code);return r;
}
Result device(const S& args,DWORD timeout=8000){
    return exec(adb,S(L"-P 5047 -s ")+serial+L" "+args,timeout);
}
bool owned(){
    auto r=device(L"emu avd name");
    return !r.code&&r.text.starts_with("FW3")&&r.text.find_first_of("\r\n")==3;
}
bool booted(){
    auto r=device(L"shell getprop sys.boot_completed");
    return !r.code&&r.text.starts_with("1");
}
void start(){
    if(!owned()){
        auto list=exec(adb,L"-P 5047 devices");
        if(list.code||list.text.find("emulator-5576")!=std::string::npos)
            fail("가상 기기가 시작 중이거나 포트 5576이 사용 중입니다.");
        Device d;d.load(root);d.resolve(FindWindowW(L"FW3AppPlayer",nullptr));
        if(!d.apply(root))fail("기기 설정을 저장하지 못했습니다.");
        exec(emu,L"-avd FW3 -port 5576 -gpu host -accel on -no-snapshot -feature -QuickbootFileBacked -no-boot-anim -no-metrics",0);
    }
    for(int i=0;i<120;++i){
        if(booted()&&owned())return;
        Sleep(900);
    }
    fail("Android 부팅을 확인할 수 없습니다. WHPX와 그래픽 드라이버를 확인하세요.");
}
void check(Result r){
    if(r.code||r.text.find("Error:")!=std::string::npos||r.text.find("Failure [")!=std::string::npos)
        throw std::runtime_error(r.text.empty()?"Android 명령 실패":r.text);
    std::cout<<r.text;
}
void launch(const S& pkg){
    auto r=device(L"shell cmd package resolve-activity --brief -a android.intent.action.MAIN -c android.intent.category.LAUNCHER "+pkg);
    std::istringstream lines(r.text);
    std::string line;
    while(!r.code && std::getline(lines,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(!S(line.begin(),line.end()).starts_with(pkg+L"/")||
           line.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._$/")!=std::string::npos)continue;
        check(device(L"shell am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n '"+S(line.begin(),line.end())+L"'"));
        return;
    }
    fail("앱이 설치되지 않았거나 실행 가능한 시작 화면이 없습니다.");
}
void env(const wchar_t* name,const fs::path& path){SetEnvironmentVariableW(name,path.c_str());}
void init(){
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

int wmain(int argc,wchar_t** argv){
    for(auto id:{STD_INPUT_HANDLE,STD_OUTPUT_HANDLE,STD_ERROR_HANDLE})
        SetHandleInformation(GetStdHandle(id),HANDLE_FLAG_INHERIT,0);
    SetConsoleOutputCP(CP_UTF8);
    try{
        S op=argc>1?argv[1]:L"--help";
        if(op==L"--help"){
            std::cout<<"fw3player start | play | install <file.apk> | run <package> | list | status | stop | accel | setup --accept-sdk-license\n"
              "apps | home | back | recent | rotate | louder | quieter | mute | config [auto|fhd|qhd|custom width height dpi cores ramMB fps]\n"
              "start/play/run/install open the FW3 Android 15 device. Setup terms: https://developer.android.com/studio/terms\n";return 0;
        }
        init();
        Handle mutex{CreateMutexW(nullptr,FALSE,L"Local\\FW3AppPlayerCommand")};
        if(!mutex.h||WaitForSingleObject(mutex.h,0)==WAIT_TIMEOUT)fail("다른 작업이 진행 중입니다.");
        if(op==L"setup"&&argc==3&&S(argv[2])==L"--accept-sdk-license"){setup();return 0;}
        if(op==L"config"){
            Device d;d.load(root);
            if(argc>2){
                S mode=argv[2];
                d.mode=mode==L"auto"?0:mode==L"fhd"?1:mode==L"qhd"?2:mode==L"custom"?3:-1;
                if(d.mode<0||(argc!=9&&(argc!=3||d.mode==3)))fail("fw3player --help");
                for(int i=1;argc==9&&i<7;i++){
                    wchar_t* end{};auto value=wcstol(argv[i+2],&end,10);
                    if(*end||value<Device::low[i]||value>Device::high[i])fail("설정 범위를 확인하세요.");
                    d.field(i)=value;
                }
                if(!d.save(root))fail("설정 저장 실패");
            }
            d.resolve(FindWindowW(L"FW3AppPlayer",nullptr));
            std::cout<<d.mode<<" "<<d.width<<"x"<<d.height<<" dpi="<<d.dpi<<" cores="<<d.cpu<<" ramMB="<<d.ram<<" fps="<<d.fps<<"\n";return 0;
        }
        if(!fs::exists(emu)||!fs::exists(adb)||!fs::exists(root/L"avd/FW3.ini"))fail("Android 도구 설치가 필요합니다.");
        if(op==L"accel"){check(exec(sdk/L"emulator/emulator-check.exe",L"accel"));return 0;}
        if(argc==2&&(op==L"apps"||op==L"rotate"||op==L"back"||op==L"home"||op==L"recent"||op==L"louder"||op==L"quieter"||op==L"mute")){
            if(!owned()||!booted())fail("Android를 먼저 시작하세요.");
            if(op==L"apps"){
                auto r=device(L"shell wm size");
                int x=0,y=0;
                auto pos=r.text.rfind("size: ");
                if(pos==std::string::npos||sscanf_s(r.text.c_str()+pos,"size: %dx%d",&x,&y)!=2)fail("화면 크기 확인 실패");
                auto orient=device(L"shell dumpsys display | grep -m1 mCurrentOrientation").text;
                if(orient.find("Orientation=1")!=std::string::npos||orient.find("Orientation=3")!=std::string::npos)std::swap(x,y);
                auto mid=std::to_wstring(x/2);
                check(device(L"shell \"input keyevent HOME; sleep 0.4; input swipe "+mid+L" "+std::to_wstring(y*3/4)+L" "+mid+L" "+std::to_wstring(y/6)+L" 220\""));
            }else if(op==L"rotate"){
                check(device(L"emu rotate"));
            }else{
                auto key=op==L"back"?L"BACK":op==L"recent"?L"APP_SWITCH":op==L"home"?L"HOME":op==L"louder"?L"VOLUME_UP":op==L"quieter"?L"VOLUME_DOWN":L"VOLUME_MUTE";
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
                exec(adb,L"-P 5047 kill-server");
            }else if(op==L"list")check(device(L"shell pm list packages -3"));
            else std::cout<<(booted()?"ready\n":"booting\n");
            return 0;
        }
        if(op==L"install"&&argc==3){
            fs::path apk=fs::absolute(argv[2]);
            if(!fs::is_regular_file(apk)||_wcsicmp(apk.extension().c_str(),L".apk"))fail("APK 파일을 선택하세요.");
            start();check(device(L"install -r "+quote(apk),300000));return 0;
        }
        if(op==L"run"&&argc==3){
            S pkg=argv[2];
            if(pkg.empty()||pkg.size()>255||pkg.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._")!=S::npos)
                fail("패키지 이름을 확인하세요.");
            start();launch(pkg);return 0;
        }
        if((op==L"start"||op==L"play")&&argc==2){
            start();
            if(op==L"play")launch(L"com.android.vending");
            else check(device(L"shell input keyevent KEYCODE_HOME"));
            return 0;
        }
        fail("fw3player --help");
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
