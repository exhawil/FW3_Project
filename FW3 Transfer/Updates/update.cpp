#include "packages.hpp"
#include <shlobj.h>

namespace {
using namespace fw3::packages;
bool per_user(const App& app) { return std::string_view(app.id)=="FW3Guard"; }
std::string installed(const App& app) {
    const auto context=per_user(app)?MSIINSTALLCONTEXT_USERUNMANAGED:MSIINSTALLCONTEXT_MACHINE;
    wchar_t code[39]{};
    std::string found;
    for (DWORD i=0;;++i) {
        const auto status = MsiEnumRelatedProductsW(app.upgrade,0,i,code);
        if (status==ERROR_NO_MORE_ITEMS) break;
        require(status==ERROR_SUCCESS,"Cannot enumerate installed products");
        wchar_t value[128]{};
        DWORD size=static_cast<DWORD>(std::size(value));
        auto rc=MsiGetProductInfoExW(code,nullptr,context,INSTALLPROPERTY_VERSIONSTRING,value,&size);
        if (rc==ERROR_UNKNOWN_PRODUCT) continue;
        require(rc==ERROR_SUCCESS && found.empty(),"Ambiguous installation");
        for (DWORD j=0;j<size;++j) {
            require(value[j]<=127,"Invalid installed version");
            found.push_back(static_cast<char>(value[j]));
        }
        size=static_cast<DWORD>(std::size(value));
        require(MsiGetProductInfoExW(code,nullptr,context,INSTALLPROPERTY_INSTALLEDPRODUCTNAME,value,&size)==ERROR_SUCCESS &&
            std::wstring_view(value)==app.name,"Installed product mismatch");
    }
    return found;
}

std::vector<Handle> pending;
bool busy(const std::set<std::wstring>& files) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0),CloseHandle);
    PROCESSENTRY32W item{sizeof item};
    require(snapshot.get()!=INVALID_HANDLE_VALUE && Process32FirstW(snapshot.get(),&item),"Cannot check running apps");
    do {
        for (const auto& name : files) if (!_wcsicmp(name.c_str(),item.szExeFile)) {
            if (pending.size()<MAXIMUM_WAIT_OBJECTS-3) {
                Handle process(OpenProcess(SYNCHRONIZE,FALSE,item.th32ProcessID),CloseHandle);
                if (process) pending.push_back(std::move(process));
            }
            return true;
        }
    } while (Process32NextW(snapshot.get(),&item));
    return GetLastError()!=ERROR_NO_MORE_FILES;
}

HANDLE stopEvent{};
SERVICE_STATUS_HANDLE service{};
bool stopping() { return stopEvent && WaitForSingleObject(stopEvent,0)==WAIT_OBJECT_0; }
void log(const std::string& line, bool error=false) {
    if (!service) { std::fprintf(error ? stderr : stdout,"%s\n",line.c_str()); return; }
    const auto source=RegisterEventSourceW(nullptr,serviceName);
    if (!source) return;
    auto text=wide(line);
    LPCWSTR messages[]{text.c_str()};
    ReportEventW(source,error?EVENTLOG_WARNING_TYPE:EVENTLOG_INFORMATION_TYPE,0,error?2:1,nullptr,1,0,messages,nullptr);
    DeregisterEventSource(source);
}
fs::path folder() {
    wchar_t path[MAX_PATH]{};
    const auto n=GetModuleFileNameW(nullptr,path,MAX_PATH);
    require(n && n<MAX_PATH,"Invalid installation path");
    return fs::path(path).parent_path();
}
DWORD install(const fs::path& package) {
    wchar_t system[MAX_PATH]{};
    require(GetSystemDirectoryW(system,MAX_PATH)>0,"Missing system directory");
    const auto exe=fs::path(system)/L"msiexec.exe";
    auto cmd=L"\""+exe.wstring()+L"\" /i \""+package.wstring()+
        L"\" /qn /norestart REBOOT=ReallySuppress MSIRESTARTMANAGERCONTROL=DisableShutdown";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,system,&si,&pi),
            "Windows Installer launch failed");
    CloseHandle(pi.hThread);
    Handle proc(pi.hProcess,CloseHandle);
    // Upgrading Transfer stops this service. Windows Installer owns the transaction.
    HANDLE waits[]{proc.get(),stopEvent};
    if (WaitForMultipleObjects(stopEvent?2:1,waits,FALSE,INFINITE)!=WAIT_OBJECT_0) return ERROR_CANCELLED;
    DWORD code{};
    require(GetExitCodeProcess(proc.get(),&code),"Installer result unavailable");
    return code;
}
struct Temp {
    fs::path path;
    ~Temp() { std::error_code ec; if (!path.empty()) fs::remove(path,ec); }
};
// A local, random receipt ID is independent from deployment and signing permissions.
std::string observer(bool machine) {
    PWSTR raw{};
    require(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents,KF_FLAG_CREATE,nullptr,&raw)),"No data directory");
    const auto root=fs::path(raw)/L"FW3 Data"/L"FW3 Transfer";
    CoTaskMemFree(raw);
    fs::create_directories(root);
    const auto path=root/(machine?L"machine-report.bin":L"user-report.bin");
    std::string secret;
    DATA_BLOB out{};
    if(!fs::exists(path)) {
        BYTE random[32];
        require(BCryptGenRandom(nullptr,random,sizeof random,BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0,"Random");
        DATA_BLOB input{sizeof random,random};
        require(CryptProtectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out),"DPAPI");
        std::unique_ptr<void,decltype(&LocalFree)> owner(out.pbData,LocalFree);
        save(path,Bytes(out.pbData,out.pbData+out.cbData));
        secret=hash(random,sizeof random);
    } else {
        auto data=read(path,4096);
        DATA_BLOB input{static_cast<DWORD>(data.size()),data.data()};
        require(CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out),"Receipt identity");
        std::unique_ptr<void,decltype(&LocalFree)> owner(out.pbData,LocalFree);
        secret=hash(out.pbData,out.cbData);
    }
    wchar_t host[64]{};
    DWORD length=64;
    require(GetComputerNameW(host,&length)!=0,"Host");
    std::string name;
    for(auto c:std::wstring_view(host)) name+=c<128 && (isalnum(c) || c=='-')?char(c):'_';
    return secret+" "+name+(machine?" pc ":" user ");
}
enum class Action {check,verifyAll,background,user};
int run(Action action) {
    const bool machine=action==Action::background;
    const bool user=action==Action::user;
    const bool apply=machine || user;
    require(!machine || service,"Only the installed service may apply machine updates");
    if (user) {
        TOKEN_ELEVATION elevation{};
        DWORD size{};
        require(GetTokenInformation(GetCurrentProcessToken(),TokenElevation,&elevation,sizeof elevation,&size) &&
                !elevation.TokenIsElevated,"User updates require a standard user token");
    }
    pending.clear();
    Client client;
    auto identity=apply?observer(machine):"";
    auto blob=apply?client.post("observer\nfetch "+identity+"-\n\n"):client.get(L"/catalog.p7m",65536);
    auto list=parse(authenticate(blob));
    auto receipt="observer\nreport "+identity+hash(blob.data(),blob.size())+"\n";
    bool paused=false;
    // Transfer goes last because its MSI replaces the updater.
    const auto self=std::ranges::find_if(list,[](const Release& r){return std::string_view(r.app->id)=="FW3Transfer";});
    std::rotate(self,self+1,list.end());
    int failed=0;
    for (const auto& r : list) {
        if (stopping()) break;
        if (apply && per_user(*r.app)==machine) continue;
        const std::string id=r.app->id;
        std::string actual="-";
        auto record=[&](std::string state){receipt+=id+" "+actual+" "+state+"\n";};
        try {
            // MSI starts our replacement before it commits the new product registration.
            // Never launch or delete the installer that is currently starting this binary.
            const auto target=version(r.number);
            const bool alreadyRunning=machine && id=="FW3Transfer" && target<=version(FW3_TRANSFER_APP_VERSION);
            const auto current=installed(*r.app);
            if(!current.empty()) actual=current;
            const bool newer=!alreadyRunning && !current.empty() && version(current)<target;
            const auto status=id+" "+(current.empty()?"not-installed":current)+" -> "+r.number;
            auto path=folder()/(L"FW3Update-"+wide(id)+L".msi");
            if (action==Action::check) { log(status+(newer?" update":" skip")); continue; }
            if (apply && !newer) {
                if(machine && !alreadyRunning) fs::remove(path);
                record(current.empty()?"missing":version(current)<target?"waiting":"ok");
                continue;
            }
            if(apply && busy_session()) {paused=true;record("busy");continue;}
            Temp scratch;
            if (!machine) {
                GUID guid{};
                wchar_t text[39]{};
                require(SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid,text,39),"Temporary file name failed");
                scratch.path=path=fs::temp_directory_path()/(std::wstring(text)+L".msi");
            }
            std::unique_ptr<Image> locked;
            if(machine && fs::exists(path)) {
                if(fs::file_size(path)==r.bytes) {
                    locked=std::make_unique<Image>(path);
                    if(locked->digest()!=r.digest) locked.reset();
                }
                if(!locked) fs::remove(path);
            }
            if(!locked) {
                auto data=client.get(L"/"+wide(r.digest)+L".msi",r.bytes,0,{},apply);
                require(data.size()==r.bytes,"Truncated");
                save(path,data);
                locked=std::make_unique<Image>(path);
                require(locked->digest()==r.digest,"Package digest mismatch");
            }
            const auto names=Database(path).validate(r);
            if (!apply) { log(status+" verified"); continue; }
            if (stopping()) break;
            if(busy_session()) {paused=true;record("busy");continue;}
            if (busy(names) || installed(*r.app)!=current) { record("waiting");log(status+" deferred"); continue; }
            const auto rc=install(path);
            if (stopping()) break;
            require(rc==ERROR_SUCCESS || rc==ERROR_SUCCESS_REBOOT_REQUIRED,("MSI error "+std::to_string(rc)).c_str());
            require(installed(*r.app)==r.number,"Installed version check failed");
            actual=r.number;
            locked.reset();
            fs::remove(path);
            record(rc==ERROR_SUCCESS?"ok":"restart");
            log(status+(rc==ERROR_SUCCESS?" installed":" restart required"));
            if (rc==ERROR_SUCCESS_REBOOT_REQUIRED) break;
        } catch(const std::exception& e) {
            if(std::string_view(e.what())=="busy") {paused=true;record("busy");continue;}
            ++failed;record("failed");log(id+" "+e.what(),true);
        }
    }
    if(apply && !stopping()) {
        if(paused) {
            Handle idle(OpenEventW(SYNCHRONIZE,FALSE,L"Global\\FW3.Transfer.Idle"),CloseHandle);
            if(idle && pending.size()<MAXIMUM_WAIT_OBJECTS-3) pending.push_back(std::move(idle));
        }
        client.post(receipt+"\n");
    }
    return failed?1:0;
}

Handle wake(nullptr,CloseHandle);
// Local interactive users may request a refresh but cannot supply data or paths.
constexpr wchar_t pipeName[]=LR"(\\.\pipe\FW3Update.Refresh)";
struct Refresh {
    Handle pipe{nullptr,CloseHandle};
    Handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    OVERLAPPED operation{};
    Refresh() {
        PSECURITY_DESCRIPTOR descriptor{};
        require(ready && ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;GA;;;SY)(A;;GR;;;IU)",SDDL_REVISION_1,&descriptor,nullptr),"Refresh ACL failed");
        SECURITY_ATTRIBUTES security{sizeof security,descriptor,FALSE};
        pipe.reset(CreateNamedPipeW(pipeName,PIPE_ACCESS_OUTBOUND|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE|PIPE_REJECT_REMOTE_CLIENTS,1,256,0,30000,&security));
        LocalFree(descriptor);
        require(pipe.get()!=INVALID_HANDLE_VALUE,"Cannot open refresh pipe");
        listen();
    }
    void listen() {
        ResetEvent(ready.get());
        operation={};
        operation.hEvent=ready.get();
        if (ConnectNamedPipe(pipe.get(),&operation) || GetLastError()==ERROR_PIPE_CONNECTED)
            SetEvent(ready.get());
        else require(GetLastError()==ERROR_IO_PENDING,"Cannot wait for refresh");
    }
    ~Refresh() {
        if (CancelIoEx(pipe.get(),&operation)) {
            DWORD count{};
            GetOverlappedResult(pipe.get(),&operation,&count,TRUE);
        }
    }
};
int notify() {
    Handle connection(nullptr,CloseHandle);
    for (;;) {
        connection.reset(CreateFileW(pipeName,GENERIC_READ,0,nullptr,OPEN_EXISTING,
            SECURITY_SQOS_PRESENT|SECURITY_ANONYMOUS,nullptr));
        if (connection.get()!=INVALID_HANDLE_VALUE) break;
        require(GetLastError()==ERROR_PIPE_BUSY && WaitNamedPipeW(pipeName,30000),"Update service unavailable");
    }
    // EOF signals that the service finished its machine-wide check.
    char unused{};
    DWORD count{};
    const auto result=ReadFile(connection.get(),&unused,1,&count,nullptr);
    const auto error=GetLastError();
    require(!result && (error==ERROR_BROKEN_PIPE || error==ERROR_PIPE_NOT_CONNECTED),"Invalid refresh response");
    connection.reset();
    Handle lock(CreateMutexW(nullptr,TRUE,L"Local\\FW3.Update.PerUser"),CloseHandle);
    if(!lock || GetLastError()==ERROR_ALREADY_EXISTS) return 0;
    for(;;) {
        int userStatus=run(Action::user);
        if(pending.empty()) return userStatus;
        if(WaitForSingleObject(pending.front().get(),INFINITE)!=WAIT_OBJECT_0) return 1;
    }
}
void report(DWORD state) {
    SERVICE_STATUS status{SERVICE_WIN32_OWN_PROCESS,state};
    if (state==SERVICE_RUNNING) status.dwControlsAccepted=SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
    if (state==SERVICE_STOP_PENDING) status.dwWaitHint=40000;
    SetServiceStatus(service,&status);
}
DWORD WINAPI control(DWORD command,DWORD,void*,void*) {
    if (command==SERVICE_CONTROL_STOP || command==SERVICE_CONTROL_SHUTDOWN) {
        report(SERVICE_STOP_PENDING);
        SetEvent(stopEvent);
    } else if (command==128) SetEvent(wake.get());
    else if (command!=SERVICE_CONTROL_INTERROGATE) return ERROR_CALL_NOT_IMPLEMENTED;
    return NO_ERROR;
}
void WINAPI start(DWORD,wchar_t**) {
    Handle stopped(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle);
    stopEvent=stopped.get();
    wake.reset(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    service=RegisterServiceCtrlHandlerExW(serviceName,control,nullptr);
    if (!service) return;
    if (!stopEvent || !wake) {report(SERVICE_STOPPED);return;}
    try {
        Refresh refresh;
        report(SERVICE_RUNNING);
        for (;;) {
            HANDLE signals[MAXIMUM_WAIT_OBJECTS]{stopEvent,wake.get(),refresh.ready.get()};
            DWORD count=3;
            for (auto& process:pending) signals[count++]=process.get();
            const auto result=WaitForMultipleObjects(count,signals,FALSE,INFINITE);
            if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
            const bool request=result==WAIT_OBJECT_0+2;
            try {
                run(Action::background);
            } catch(const std::exception& e){log(e.what(),true);if (!request && result>WAIT_OBJECT_0+2) pending.clear();}
            if (request) {
                DisconnectNamedPipe(refresh.pipe.get());
                refresh.listen();
            }
        }
    } catch(const std::exception& e) {log(e.what(),true);}
    report(SERVICE_STOPPED);
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc==1) {
        SERVICE_TABLE_ENTRYW table[]{{const_cast<wchar_t*>(serviceName),start},{nullptr,nullptr}};
        return StartServiceCtrlDispatcherW(table)?0:1;
    }
    const std::wstring_view arg=argv[1];
    if (argc==2 && arg==L"--notify") return notify();
    if (argc==2 && arg==L"--user") return run(Action::user);
    if (argc==2 && arg==L"--check") return run(Action::check);
    if (argc==2 && arg==L"--verify") return run(Action::verifyAll);
    if (argc==2 && arg==L"--run") {
        const auto scm=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
        const auto handle=scm?OpenServiceW(scm,serviceName,SERVICE_USER_DEFINED_CONTROL):nullptr;
        SERVICE_STATUS status{};
        const auto ok=handle && ControlService(handle,128,&status);
        if(handle) CloseServiceHandle(handle);
        if(scm) CloseServiceHandle(scm);
        require(ok,"Run from an administrator terminal with FW3Update installed");
        return 0;
    }
    if (argc==3 && arg==L"--verify-catalog") {
        auto list=parse(authenticate(read(argv[2],65536)));
        std::printf("verified %zu products\n",list.size());
        return 0;
    }
    std::puts("FW3Update --check | --verify | --verify-catalog <file> | --user | --notify | --run (administrator)");
    return arg==L"--help"?0:2;
} catch(const std::exception& e) { log(e.what(),true);return 1; }

