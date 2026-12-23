#include "runtime.hpp"
#include <bcrypt.h>
#include <winhttp.h>
#include <winsvc.h>
#include <fstream>
#include <algorithm>
#include <memory>
#include <sstream>
#include <array>
#include <cstdlib>

namespace fs = std::filesystem;
static bool reachable();
namespace {
struct Handle {
    HANDLE h;
    ~Handle() { if(h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
Text systemTool(const wchar_t* tool) {
    wchar_t dir[MAX_PATH]{};
    GetSystemDirectory(dir,MAX_PATH);
    return Text(dir) + L"\\" + tool;
}
Text quote(const Text& s) {
    if(!s.empty() && s.find_first_of(L" \t\r\n\"")==Text::npos) return s;
    Text result=L"\"";
    size_t count=0;
    for(auto c:s) {
        if(c==L'\\') { ++count; continue; }
        result.append(c==L'"' ? count*2+1 : count,L'\\');
        result+=c;
        count=0;
    }
    return result.append(count*2,L'\\') + L"\"";
}
// Stage percentages are estimates. pip's raw counters report actual per-file bytes.
struct Packages {
    const Progress& report;
    int first,last;
    Text title;
    unsigned long long expected,received=0;
    Text package;
    ULONGLONG sent=0;
    void line(const std::string& s) {
        if(s.starts_with("Collecting ") && !received) {
            auto name=s.substr(11);
            name=name.substr(0,std::min<size_t>(48,name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")));
            auto now=GetTickCount64();
            if(!name.empty() && now-sent>=500) {
                report(first,title,Text(name.begin(),name.end())+L" 버전 확인 중");
                sent=now;
            }
            return;
        }
        auto pos=s.find("Downloading ");
        if(pos!=std::string::npos) {
            auto name=s.substr(pos+12);
            name=name.substr(0,name.find_first_of(" \r"));
            name.erase(0,name.find_last_of('/')+1);
            name=name.substr(0,std::min<size_t>(48,name.find_first_of("-?%")));
            if(name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._")==std::string::npos)
                package.assign(name.begin(),name.end());
        } else if(s.starts_with("Progress ")) {
            unsigned long long n,total;
            std::string of;
            std::istringstream input(s.substr(9));
            if(!(input>>n>>of>>total) || of!="of" || !total || n>total || total>100000000000ULL) return;
            auto bytes=received+n;
            if(n==total) received+=total;
            auto now=GetTickCount64();
            if(now-sent<300) return;
            sent=now;
            int percent=first+int((last-first-1)*std::min(expected,bytes)/expected);
            auto detail=total<1000000?L" 다운로드":L"  "+std::to_wstring(n/1000000)+L" / "+std::to_wstring(total/1000000)+L" MB";
            report(percent,title,package+detail);
        } else if(s.starts_with("Installing collected packages")) report(last,title,L"다운로드한 패키지 설치 중");
    }
};
DWORD process(const Text& exe, std::initializer_list<Text> args, bool wait=true, bool capture=false,Packages* packages=nullptr,const LineHandler& receive={}) {
    Text command=quote(exe);
    for(auto& arg:args) command+=L" "+quote(arg);
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle input{CreateFile(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr)};
    auto output=[&](const wchar_t* name,bool truncate) {
        return CreateFile((home()/name).c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                          &sa,truncate?CREATE_ALWAYS:OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    };
    Handle log{output(L"launcher.log",false)};
    Handle data{capture?output(L"apps.tmp",true):nullptr};
    Handle reader{},writer{};
    if(receive && (!CreatePipe(&reader.h,&writer.h,&sa,0) ||
                   !SetHandleInformation(reader.h,HANDLE_FLAG_INHERIT,0)))
        throw Text(L"진행률 통신을 준비할 수 없습니다.");
    std::ifstream tail;
    if(packages) tail.open(home()/L"launcher.log",std::ios::binary|std::ios::ate);
    STARTUPINFOW si{};
    si.cb=sizeof(si);
    si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdInput=input.h;
    si.hStdOutput=receive?writer.h:capture?data.h:log.h;
    si.hStdError=log.h;
    PROCESS_INFORMATION pi{};
    if(log.h==INVALID_HANDLE_VALUE || data.h==INVALID_HANDLE_VALUE ||
       !CreateProcess(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,
                      home().c_str(),&si,&pi)) throw Text(L"프로세스를 시작할 수 없습니다. ")+exe;
    Handle thread{pi.hThread}, child{pi.hProcess};
    if(receive) {
        CloseHandle(writer.h); writer.h=nullptr;
        std::string line;
        char block[4096];
        DWORD n=0;
        while(ReadFile(reader.h,block,sizeof(block),&n,nullptr) && n)
            for(DWORD i=0;i<n;i++) {
                if(block[i]=='\n') {receive(line);line.clear();}
                else if(block[i]!='\r' && line.size()<16384) line+=block[i];
            }
    }
    if(!wait) return 0;
    if(tail.is_open()) {
        std::string partial,line;
        DWORD result;
        do {
            result=WaitForSingleObject(child.h,350);
            tail.clear();
            while(std::getline(tail,line)) {
                if(tail.eof()) { partial+=line; break; }
                packages->line(partial+line);
                partial.clear();
            }
        } while(result==WAIT_TIMEOUT);
    } else WaitForSingleObject(child.h,INFINITE);
    DWORD code=1;
    GetExitCodeProcess(child.h,&code);
    return code;
}
DWORD linuxRun(const Text& script,bool root=false,bool wait=true,bool capture=false,Packages* packages=nullptr) {
    return process(systemTool(L"wsl.exe"),{L"-d",distro,L"-u",root?L"root":L"fw3",L"--cd",L"/",
        L"--exec",L"/bin/sh",L"-ec",script},wait,capture,packages);
}
bool registered() {
    HKEY key{};
    if(RegOpenKeyEx(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss",0,KEY_READ,&key)) return false;
    std::unique_ptr<std::remove_pointer_t<HKEY>,decltype(&RegCloseKey)> close(key,RegCloseKey);
    wchar_t id[128],name[256],path[32768];
    for(DWORD i=0;RegEnumKey(key,i,id,128)==ERROR_SUCCESS;++i) {
        DWORD n=sizeof(name),p=sizeof(path),v=0,b=sizeof(v);
        if(RegGetValue(key,id,L"DistributionName",RRF_RT_REG_SZ,nullptr,name,&n) || _wcsicmp(name,distro)) continue;
        if(RegGetValue(key,id,L"BasePath",RRF_RT_REG_SZ,nullptr,path,&p) ||
           RegGetValue(key,id,L"Version",RRF_RT_REG_DWORD,nullptr,&v,&b) || v!=2 ||
           !fs::equivalent(fs::path(path),home()/L"Linux"))
            throw Text(L"다른 환경이 FW3-WSL2 이름을 사용 중입니다.");
        return true;
    }
    return false;
}
bool checkHash(const fs::path& path,std::string_view expected="40748add9f4f6f944f334cbfc286590d6e93f60fb06f6ee7ffa1b894080ad861") {
    BCRYPT_ALG_HANDLE alg{};
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)) return false;
    BCRYPT_HASH_HANDLE hash{};
    bool ok=!BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0);
    std::ifstream file(path,std::ios::binary);
    unsigned char block[65536],digest[32]{};
    while(ok && file) {
        file.read(reinterpret_cast<char*>(block),sizeof(block));
        ok=!BCryptHashData(hash,block,static_cast<ULONG>(file.gcount()),0);
    }
    ok=ok && file.eof() && !BCryptFinishHash(hash,digest,sizeof(digest),0);
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    std::string hex;
    for(auto c:digest) { hex+="0123456789abcdef"[c>>4]; hex+="0123456789abcdef"[c&15]; }
    return ok && hex==expected;
}
constexpr auto owns=LR"sh(cd /home/fw3/ComfyUI
pid=$(cat .fw3.pid 2>/dev/null) || exit 1
case $pid in ''|*[!0-9]*) exit 1;; esac
[ "$(readlink /proc/$pid/cwd)" = "$PWD" ] && grep -azqx main.py /proc/$pid/cmdline || exit 1
)sh";
void setup(const Progress& report,Preset preset,bool repair) {
    if(installed() && !repair) return;
    report(0,L"설치 준비",L"WSL2와 디스크 공간 확인 중");
    bool cpu=preset==Preset::cpu;
    if(repair) {
        if(!installed() || !linuxRun(owns)) throw Text(L"ComfyUI를 중지한 뒤 다시 시도하세요.");
        std::ifstream marker(home()/L"ready");
        std::string version,backend;
        marker>>version>>backend;
        cpu=backend=="cpu";
    }
    if(!repair && fs::space(home()).available < (cpu?5000000000ULL:15000000000ULL))
        throw Text(cpu?L"여유 공간 5 GB를 확보하세요.":L"여유 공간 15 GB를 확보하거나 CPU 프리셋을 선택하세요.");
    if(!registered()) {
        fs::remove(home()/L"ready");
        fs::remove(home()/L"apps.txt");
        report(2,L"Debian Slim",L"기본 파일 다운로드 및 SHA-256 검사 중");
        auto root=home()/L"root.tar.gz";
        if(!checkHash(root) && (process(systemTool(L"curl.exe"),{L"-q",L"-fsSL",L"--retry",L"2",L"-o",root.wstring(),
            L"https://raw.githubusercontent.com/debuerreotype/docker-debian-artifacts/865e49bb5782df1fa4b4c4d8d474e3583b67bfda/trixie/slim/oci/blobs/rootfs.tar.gz"}) || !checkHash(root)))
            throw Text(L"Debian Slim 다운로드 또는 SHA-256 확인 실패");
        report(6,L"WSL2",L"전용 디스크 생성 중");
        auto disk=home()/L"Linux";
        fs::create_directories(disk);
        if(!fs::is_empty(disk)) throw Text(L"기존 Linux 디스크가 남아 있어 설치를 중단했습니다.");
        if(process(systemTool(L"wsl.exe"),{L"--import",distro,disk.wstring(),root.wstring(),L"--version",L"2"}) || !registered())
            throw Text(L"WSL2 등록 실패 · Windows 재시작 및 가상화 설정을 확인하세요.");
    }
    fs::remove(home()/L"root.tar.gz");
    report(10,L"Linux 환경",L"Python과 필수 패키지 준비 중");
    if(linuxRun(LR"sh(if [ -f /etc/fw3-base-v1 ] && [ -x /usr/bin/python3 ] && id fw3 >/dev/null 2>&1; then exit 0; fi
export DEBIAN_FRONTEND=noninteractive
dpkg --configure -a
apt-get -o Acquire::Retries=3 update
apt-get install -y --no-install-recommends python3-venv ca-certificates curl libgl1 libglib2.0-bin libgomp1
apt-get clean
rm -rf /var/lib/apt/lists/*
id fw3 >/dev/null 2>&1 || /usr/sbin/useradd -m -s /bin/bash fw3
printf '[user]\ndefault=fw3\n[interop]\nappendWindowsPath=false\n' > /etc/wsl.conf
touch /etc/fw3-base-v1
)sh",true)) throw Text(L"Linux 패키지 설치 실패");
    report(18,L"ComfyUI 0.48.0",L"소스 검증 및 Python 가상 환경 구성 중");
    if(linuxRun(LR"sh(cd /home/fw3
if [ ! -f ComfyUI/.source-ready ] || [ ! -s ComfyUI/main.py ] || [ ! -s ComfyUI/requirements.txt ]; then
 curl -fsSL --retry 3 https://codeload.github.com/Comfy-Org/ComfyUI/tar.gz/refs/tags/v0.48.0 -o comfy.tar.gz
 echo 'f0d3e71f5b14e497b7eb999597ecbf5fa03200613437133b26b7c9528ed83cbc  comfy.tar.gz' | sha256sum -c -
 mkdir -p ComfyUI
 tar -xzf comfy.tar.gz -C ComfyUI --strip-components=1 --exclude='*/user/*' --exclude='*/output/*'
 rm comfy.tar.gz
 touch ComfyUI/.source-ready
fi
[ -x venv/bin/pip ] || python3 -m venv venv
)sh")) throw Text(L"ComfyUI 소스 또는 Python 환경 설치 실패");
    // A WSL GPU bridge can also represent a non-NVIDIA GPU.
    const Text device=LR"sh(test -e /dev/dxg && test -e /usr/lib/wsl/lib/libcuda.so.1 || exit 1
gpu=$(/usr/lib/wsl/lib/nvidia-smi --query-gpu=driver_version,compute_cap --format=csv,noheader,nounits | head -n1)
driver=$(echo "$gpu" | cut -d. -f1)
arch=$(echo "$gpu" | cut -d, -f2 | cut -d. -f1)
test "$driver" -ge 570 && test "$arch" -ge 7 || exit 1
if test "$driver" -ge 580 && test "$arch" -ge 8; then
    # Query the WSL driver API, independent of any runtime in the previous venv.
    if python3 -c 'import ctypes as c, sys
v=c.c_int()
sys.exit(c.CDLL("libcuda.so.1").cuDriverGetVersion(c.byref(v)) != 0 or v.value < 13020)'; then
        exit 32
    fi
    exit 30
fi
exit 28
)sh";
    DWORD backend=cpu?1:linuxRun(device);
    struct Build {const wchar_t* index; const wchar_t* title; const wchar_t* wheels;};
    const Build selected=backend==32?
        Build{L"cu132",L"PyTorch 2.15 · CUDA 13.2",L"torch==2.15.0+cu132 torchvision==0.29.2+cu132 nvidia-cudnn-cu13==9.26.0.51"}:
        backend==30?
        Build{L"cu130",L"PyTorch 2.13 · CUDA 13.0",L"torch==2.13.0+cu130 torchvision==0.28.0+cu130 nvidia-cudnn-cu13==9.20.0.48"}:
        backend==28?
        Build{L"cu128",L"PyTorch · CUDA 12.8",L"torch==2.8.0+cu128 torchvision==0.23.0+cu128"}:
        Build{L"cpu",L"PyTorch · CPU",L"torch==2.8.0+cpu torchvision==0.23.0+cpu"};
    const Text pip=LR"sh(cd /home/fw3
export PIP_NO_CACHE_DIR=1 PIP_DISABLE_PIP_VERSION_CHECK=1 PIP_NO_INPUT=1
export PIP_TIMEOUT=60 PIP_RETRIES=5 PIP_PROGRESS_BAR=raw PYTHONUNBUFFERED=1
venv/bin/pip install )sh";
    Packages torch{report,25,68,selected.title,Text(selected.index)==L"cpu"?210000000ULL:4000000000ULL};
    report(25,torch.title,L"실행 장치에 맞는 라이브러리 확인 중");
    const bool keepRuntime=repair&&!linuxRun(L"cd /home/fw3 && venv/bin/python -I -c 'import torch, torchvision'");
    if(!keepRuntime&&linuxRun(pip+selected.wheels+L" --index-url https://download.pytorch.org/whl/"+selected.index,
                false,true,false,&torch)) throw Text(L"PyTorch 설치 실패");
    Packages deps{report,73,88,L"ComfyUI 패키지",800000000ULL};
    report(73,deps.title,L"필수 패키지 확인 중");
    if(linuxRun(pip+L"-r ComfyUI/requirements.txt",false,true,false,&deps))
        throw Text(L"ComfyUI 패키지 설치 실패");
    report(91,L"설치 검사",L"패키지 호환성과 실행 환경 확인 중");
    if(linuxRun(LR"sh(cd /home/fw3
venv/bin/pip check
venv/bin/python -c 'import torch, torchvision, aiohttp, comfyui_frontend_package
gpu = torch.cuda.is_available()
print(torch.__version__, gpu)
if gpu:
    x = torch.ones((16, 16), device="cuda")
    assert (x @ x)[0,0].item() == 16'
test -s ComfyUI/main.py
mkdir -p ComfyUI/models/checkpoints ComfyUI/input ComfyUI/output
)sh")) throw Text(L"설치 검사 실패");
    if(!repair && !fw3::data::write(group,L"cpu",&cpu,sizeof(cpu))) throw Text(L"실행 설정 저장 실패");
    if(repair)return;
    std::ofstream marker(home()/L"ready");
    if(!(marker<<"0.48.0\n"<<(cpu?"cpu":"auto")<<"\n"<<std::flush)) throw Text(L"설치 기록 저장 실패");
}
bool valid(const Text& s) {
    return !s.empty() && s.size()<200 && s.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._+-")==Text::npos;
}
void scan() {
    if(linuxRun(LR"sh(for f in /usr/share/applications/*.desktop /home/fw3/.local/share/applications/*.desktop; do
 [ -f "$f" ] || continue
 grep -qx 'Type=Application' "$f" || continue
 grep -Eq '^(Hidden|NoDisplay|Terminal)=true' "$f" && continue
 grep -q '^Exec=' "$f" || continue
 basename "$f" .desktop
done
true)sh",false,true,true)) throw Text(L"Linux 앱 검색 실패");
    fs::rename(home()/L"apps.tmp",home()/L"apps.txt");
}
void launch(const Progress& report) {
    report(96,L"ComfyUI 시작",L"로컬 서버 응답 확인 중");
    if(linuxRun(owns)) {
        if(reachable()) throw Text(L"8188 포트를 다른 서비스가 사용 중입니다.");
        bool cpu=false;
        DWORD n=sizeof(cpu);
        fw3::data::read(group,L"cpu",&cpu,n);
        Text options=cpu?L"mode=cpu\n":fastMode()?L"mode=fast\n":L"mode=standard\n";
        options+=dynamicVram()?L"dynamic=1\n":L"dynamic=0\n";
        linuxRun(options+LR"sh(cd /home/fw3/ComfyUI
echo $$ > .fw3.pid
set --
device=cpu
if [ "$mode" != cpu ]; then
    device=$(../venv/bin/python -c 'import sys, torch
if not torch.cuda.is_available():
    print("cpu")
    sys.exit(0)
ck = False
if sys.argv[1] == "fast" and torch.cuda.get_device_capability() == (12, 0):
    try:
        import comfy_kitchen
        ck = comfy_kitchen.int8_attention_is_available()
    except (ImportError, AttributeError, RuntimeError, OSError):
        pass
print("ck" if ck else "cuda")' "$mode")
fi
if [ "$device" = cpu ]; then
    set -- --cpu
elif [ "$device" = ck ]; then
    set -- --use-ck-attention --fast
elif [ "$mode" = fast ]; then
    set -- --fast
fi
if [ "$device" != cpu ] && [ "$dynamic" = 0 ]; then
    set -- "$@" --disable-dynamic-vram
fi
echo "[FW3] ComfyUI options: $*"
exec ../venv/bin/python -u main.py --listen 127.0.0.1 --port 8188 "$@"
)sh",false,false);
    }
    for(int i=0;i<240;++i) {
        if(running()) return;
        if(i>30 && i%10==0 && linuxRun(owns)) break;
        Sleep(500);
    }
    throw Text(L"ComfyUI가 응답하지 않습니다.");
}
}
DWORD torchAdapter(const Text& script,const Text& argument,const LineHandler& line) {
    return process(systemTool(L"wsl.exe"),{L"-d",distro,L"-u",L"fw3",L"--cd",L"/home/fw3/ComfyUI/models/checkpoints",
        L"--exec",L"/home/fw3/venv/bin/python",L"-I",L"-u",L"-c",script,argument},true,false,nullptr,line);
}
DWORD probeAdapter(const Text& script,const Text& argument,const LineHandler& receive) {
    return process(systemTool(L"wsl.exe"),{L"-d",distro,L"-u",L"fw3",L"--cd",(home()/L"KeywordProbe").wstring(),
        L"--exec",L"/home/fw3/venv/bin/python",L"-I",L"-u",L"-c",script,argument},true,false,nullptr,receive);
}
fs::path home() {
    auto dir=fw3::data::directory(group);
    if(dir.empty()) throw Text(L"문서 폴더를 찾을 수 없습니다.");
    return dir;
}
bool dynamicVram() {
    DWORD value=1,bytes=sizeof(value);
    return !fw3::data::read(group,L"dynamicVram",&value,bytes) || bytes!=sizeof(value) || value!=0;
}
bool fastMode() {
    DWORD value=1,bytes=sizeof(value);
    return !fw3::data::read(group,L"fast",&value,bytes) || bytes!=sizeof(value) || value!=0;
}
bool installed() { return fs::exists(home()/L"ready") && registered(); }
bool platform() {
    auto mgr=OpenSCManager(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!mgr) return false;
    auto svc=OpenService(mgr,L"vmcompute",SERVICE_QUERY_STATUS);
    if(svc) CloseServiceHandle(svc);
    CloseServiceHandle(mgr);
    return svc!=nullptr;
}
static bool reachable() {
    using Http=std::unique_ptr<void,decltype(&WinHttpCloseHandle)>;
    Http session(WinHttpOpen(L"FW3",WINHTTP_ACCESS_TYPE_NO_PROXY,nullptr,nullptr,0),WinHttpCloseHandle);
    WinHttpSetTimeouts(session.get(),400,400,500,500);
    DWORD retries=1; WinHttpSetOption(session.get(),WINHTTP_OPTION_CONNECT_RETRIES,&retries,sizeof(retries));
    Http conn(WinHttpConnect(session.get(),L"127.0.0.1",8188,0),WinHttpCloseHandle);
    Http req(WinHttpOpenRequest(conn.get(),L"GET",L"/system_stats",nullptr,nullptr,nullptr,0),WinHttpCloseHandle);
    DWORD policy=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req.get(),WINHTTP_OPTION_REDIRECT_POLICY,&policy,sizeof(policy));
    char buf[8192]{};
    DWORD got=0;
    return WinHttpSendRequest(req.get(),nullptr,0,nullptr,0,0,0) && WinHttpReceiveResponse(req.get(),nullptr)
        && WinHttpReadData(req.get(),buf,sizeof(buf),&got) && std::string_view(buf,got).find("comfyui_version")!=std::string_view::npos;
}
bool running() {
    return reachable() && installed() && !linuxRun(owns);
}
std::vector<Text> apps() {
    std::vector<Text> list;
    std::wifstream file(home()/L"apps.txt");
    for(Text s;std::getline(file,s);)
        if(valid(s) && s!=L"comfyui" && std::find(list.begin(),list.end(),s)==list.end()) list.push_back(s);
    return list;
}
void prepareLayer(const Progress& report){
    const bool live=running();
    if(!live)launch([&](int,const Text& title,const Text& detail){report(4,title,detail);});
}
#include "updates.hpp"
#include "disk.hpp"
Text perform(const Text& action,const Progress& report,Preset preset) {
    if(action==L"probe-dict")return probeCommand(action,report);
    fs::create_directories(home());
    Handle lock{CreateMutex(nullptr,FALSE,L"Local\\FW3.WSL2.Runtime")};
    if(!lock.h || WaitForSingleObject(lock.h,0)>=WAIT_TIMEOUT) throw Text(L"다른 작업이 진행 중입니다.");
    struct Unlock { HANDLE h; ~Unlock(){ReleaseMutex(h);} } unlock{lock.h};
    if(action.starts_with(L"add-tag ") || action.starts_with(L"alias ") || action.starts_with(L"category "))return probeCommand(action,report);
    if(!platform()) throw Text(L"Windows를 재시작하고 가상 머신 플랫폼을 확인하세요.");
    if(action==L"rollback"||action.starts_with(L"upgrade "))return manageUpdate(action,report);
    if(action==L"install" || action==L"start" || action==L"open" || action==L"repair") {
        setup(report,preset,action==L"repair");
        if(action==L"repair") {report(100,L"검사 완료",L"ComfyUI"); return L"설치 점검 완료";}
        if(action==L"install") {report(100,L"설치 완료",L"ComfyUI"); return L"ComfyUI 설치 완료";}
        launch(report);
        report(100,L"실행 준비 완료",L"ComfyUI");
        return url;
    }
    if(!installed()) throw Text(L"먼저 ComfyUI를 설치하세요.");
    if(action.starts_with(L"disk"))return manageDisk(action,report);
    if(action==L"layer-models")return generationModels();
    if(action==L"layer-sampling")return samplingOptions();
    if(action.starts_with(L"layer ")||action.starts_with(L"layer-view ")){
        return generateLayers(action.substr(action.find(L' ')+1),report,action.starts_with(L"layer-view "));
    }
    if(action==L"probe-list" || action.starts_with(L"probe ")) return probeCommand(action,report);
    if(action==L"models" || action==L"catalog" || action.starts_with(L"convert ")) return modelCommand(action,report);
    if(action==L"stop") {
        if(linuxRun(Text(owns)+LR"sh(kill -TERM $pid
for i in 1 2 3 4 5 6 7 8 9 10; do
 kill -0 $pid 2>/dev/null || exit 0
 sleep 0.5
done
exit 1
)sh")) throw Text(L"종료를 확인할 수 없습니다. 잠시 뒤 새로 고침하세요.");
        closeComfyWindows();
        return L"ComfyUI를 중지했습니다.";
    }
    if(action==L"scan") {scan(); return L"앱 목록을 갱신했습니다.";}
    auto list=apps();
    if(action.starts_with(L"run ") && std::find(list.begin(),list.end(),action.substr(4))!=list.end()) {
        auto id=action.substr(4);
        if(linuxRun(L"cd /home/fw3; f=.local/share/applications/"+id+L".desktop; [ -f $f ] || f=/usr/share/applications/"+id+L".desktop; gio launch $f"))
            throw Text(L"Linux 앱 실행 실패");
        return id;
    }
    throw Text(L"알 수 없는 앱 또는 명령입니다.");
}
