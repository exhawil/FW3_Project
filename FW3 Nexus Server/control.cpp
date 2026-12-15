#include "control.hpp"
#include "system_status.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <mutex>
#include <utility>

namespace nexus {
namespace {
constexpr std::array publicActions{L"status",L"system-status",L"start",L"stop",L"restart",L"logs",L"backup",L"backups",L"release-list"};
constexpr std::wstring_view releaseCommand=L"bash \"$HOME/nexus-server/release-command\" ";
constexpr std::array adminActions{L"accounts",L"sessions",L"audit",L"devices",L"approve-device",L"revoke-device",
    L"create-account",L"update-account",L"reset-password",L"revoke-user",L"drop-session",L"network",
    L"services",L"configure-services",L"continuity-configure",L"stun-configure",L"turn-configure",
    L"company-logo",L"translation-status",L"translation-configure",L"translation-manage",L"log-settings",L"configure-logs",L"verify-backup",L"restore-backup",
    L"initialize",L"remote-backup-status",L"remote-backup-connect",L"remote-backup-create",L"remote-backup-list",L"remote-backup-restore",
    L"push-backup-status",L"push-backup-connect",L"push-backup-schedule",L"push-backup-run",L"push-backup-list",L"push-backup-restore"};
struct Handle {
    HANDLE value{};
    ~Handle(){ close(); }
    void close(){ if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(std::exchange(value,nullptr)); }
};
bool valid_endpoint(std::wstring_view endpoint){
    const auto at=endpoint.find(L'@');
    return at!=std::wstring_view::npos && at>0 && at+1<endpoint.size() && endpoint.size()<256 &&
        endpoint.front()!=L'-' && endpoint[at+1]!=L'-' &&
        endpoint.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-:@")==std::wstring_view::npos &&
        endpoint.find(L'@',at+1)==std::wstring_view::npos;
}
bool valid_port(std::wstring_view value){
    if(value.empty() || value.size()>5 || value.find_first_not_of(L"0123456789")!=std::wstring_view::npos) return false;
    unsigned port{};
    for(auto character:value) port=port*10+static_cast<unsigned>(character-L'0');
    return port>0 && port<=65535;
}
bool valid_host_key_alias(std::wstring_view alias){
    constexpr std::wstring_view alphanumeric=L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    return alias.empty() || (alias.size()<=120 && alphanumeric.find(alias.front())!=std::wstring_view::npos &&
        alias.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")==std::wstring_view::npos);
}
std::wstring quote(std::wstring_view text){
    std::wstring result=L"\"";
    size_t slashes=0;
    for(auto character:text){
        if(character==L'\\'){ ++slashes; continue; }
        result.append(slashes*(character==L'"'?2:1)+(character==L'"'?1:0),L'\\');
        result.push_back(character); slashes=0;
    }
    result.append(slashes*2,L'\\');
    result.push_back(L'"');
    return result;
}
bool regular(const std::wstring& value){
    std::error_code error;
    return std::filesystem::path(value).is_absolute() && std::filesystem::is_regular_file(value,error);
}
Result fail(std::wstring text){ return {2,std::move(text)}; }
}
bool operation(std::wstring_view action) noexcept {
    return std::ranges::find(publicActions,action)!=publicActions.end() || privileged(action);
}
bool privileged(std::wstring_view action) noexcept {
    return std::ranges::find(adminActions,action)!=adminActions.end();
}
std::wstring from_utf8(std::string_view value){
    if(value.empty()) return {};
    const int length=static_cast<int>(value.size());
    const int count=MultiByteToWideChar(CP_UTF8,0,value.data(),length,nullptr,0);
    std::wstring text(static_cast<size_t>(count),L'\0');
    MultiByteToWideChar(CP_UTF8,0,value.data(),length,text.data(),count);
    return text;
}
std::string to_utf8(std::wstring_view value){
    if(value.empty()) return {};
    const int length=static_cast<int>(value.size());
    const int count=WideCharToMultiByte(CP_UTF8,0,value.data(),length,nullptr,0,nullptr,nullptr);
    std::string text(static_cast<size_t>(count),'\0');
    WideCharToMultiByte(CP_UTF8,0,value.data(),length,text.data(),count,nullptr,nullptr);
    return text;
}
std::string json_string(std::wstring_view value){
    const std::string data=to_utf8(value);
    std::string result="\"";
    constexpr char hex[]="0123456789abcdef";
    for(const unsigned char byte:data){
        if(byte=='"' || byte=='\\') result.push_back('\\');
        if(byte<32){ result+="\\u00"; result.push_back(hex[byte>>4]); result.push_back(hex[byte&15]); }
        else result.push_back(static_cast<char>(byte));
    }
    return result+'"';
}
namespace {
struct RemoteProcess {
    Handle readOutput, writeInput, process, job;
    std::wstring open(const Connection& connection,std::wstring_view remote,HANDLE archive=nullptr);
    bool write(std::string_view bytes);
};

std::wstring RemoteProcess::open(const Connection& connection,std::wstring_view remote,HANDLE archive){
    if(!valid_endpoint(connection.endpoint) || !valid_port(connection.port)) return L"Enter the SSH address as user@host and a valid port.";
    if(!valid_host_key_alias(connection.hostKeyAlias)) return L"SSH_HOST_KEY_ALIAS_INVALID";
    if(!regular(connection.identity) || !regular(connection.knownHosts)) return L"Select existing absolute paths for the SSH private key and known_hosts.";
    wchar_t system[MAX_PATH]{};
    if(!GetSystemDirectoryW(system,MAX_PATH)) return L"Could not locate the Windows system folder.";
    const std::wstring ssh=std::wstring(system)+L"\\OpenSSH\\ssh.exe";
    if(!regular(ssh)) return L"The Windows OpenSSH Client component is unavailable.";
    std::wstring command=quote(ssh)+L" -T -F NUL -o BatchMode=yes -o StrictHostKeyChecking=yes"
        L" -o IdentitiesOnly=yes -o ClearAllForwardings=yes -o ConnectTimeout=6"
        L" -o ServerAliveInterval=10 -o ServerAliveCountMax=2 -o GlobalKnownHostsFile=NUL -o "+
        quote(L"UserKnownHostsFile=\""+connection.knownHosts+L"\"")+L" -i "+quote(connection.identity);
    if(!connection.hostKeyAlias.empty())
        command+=L" -o CheckHostIP=no -o "+quote(L"HostKeyAlias="+connection.hostKeyAlias);
    command+=L" -p "+connection.port+L" -- "+quote(connection.endpoint)+L" "+quote(remote);
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    Handle writeOutput, readInput, thread;
    if(!CreatePipe(&readOutput.value,&writeOutput.value,&inheritable,65536) ||
       !SetHandleInformation(readOutput.value,HANDLE_FLAG_INHERIT,0) ||
       (!archive && (!CreatePipe(&readInput.value,&writeInput.value,&inheritable,65536) ||
       !SetHandleInformation(writeInput.value,HANDLE_FLAG_INHERIT,0)))) return L"Could not open process pipes.";
    job.value=CreateJobObjectW(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!job.value || !SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) return L"Could not initialize the SSH job.";
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    startup.dwFlags=STARTF_USESTDHANDLES;
    startup.hStdInput=archive?archive:readInput.value;
    startup.hStdOutput=writeOutput.value;
    startup.hStdError=writeOutput.value;
    PROCESS_INFORMATION child{};
    if(!CreateProcessW(ssh.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&startup,&child))
        return L"Could not start Windows OpenSSH.";
    process.value=child.hProcess;
    thread.value=child.hThread;
    if(!AssignProcessToJobObject(job.value,process.value) || ResumeThread(thread.value)==DWORD(-1)){
        TerminateProcess(process.value,2);
        return L"Could not attach the SSH process to the job.";
    }
    return {};
}

bool RemoteProcess::write(std::string_view bytes){
    DWORD written{};
    return bytes.empty() || (WriteFile(writeInput.value,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr) &&
        written==bytes.size());
}
}

static Result run_remote(const Connection& connection,std::wstring_view remote,std::string_view input,
                         ULONGLONG timeout,HANDLE archive=nullptr){
    RemoteProcess session;
    if(auto error=session.open(connection,remote,archive); !error.empty()) return fail(std::move(error));
    if(!session.write(input)) return fail(L"Could not send the management input.");
    session.writeInput.close();
    const auto readOutput=session.readOutput.value;
    const auto process=session.process.value;
    const ULONGLONG deadline=GetTickCount64()+timeout;
    std::string output;
    for(;;){
        DWORD available{};
        if(PeekNamedPipe(readOutput,nullptr,0,nullptr,&available,nullptr) && available){
            char buffer[4096];
            DWORD read{};
            if(ReadFile(readOutput,buffer,std::min<DWORD>(available,sizeof(buffer)),&read,nullptr)){
                if(output.size()+read>4*1024*1024) return fail(L"Server response exceeded the output limit.");
                output.append(buffer,read);
                continue;
            }
        }
        if(WaitForSingleObject(process,20)==WAIT_OBJECT_0){
            if(!PeekNamedPipe(readOutput,nullptr,0,nullptr,&available,nullptr) || !available) break;
        }
        if(GetTickCount64()>deadline) return fail(L"The server operation timed out.");
    }
    DWORD exit=2;
    GetExitCodeProcess(process,&exit);
    return {exit,from_utf8(output)};
}

Result run(const Connection& connection,std::wstring_view action,std::string_view input){
    if(!operation(action) || input.size()>(action==L"company-logo"?3u*1024*1024:16384u) || (privileged(action) && input.empty())) return fail(L"Invalid operation or management input.");
    if(action==L"system-status") return run_remote(connection,L"bash -s",systemStatusScript,45000);
    if(action==L"release-list") return run_remote(connection,std::wstring(releaseCommand)+L"list",{},45000);
    const bool backupJob=action==L"backup" || action==L"verify-backup" || action==L"restore-backup";
    const bool remoteJob=action==L"remote-backup-create" || action==L"remote-backup-list" ||
        action==L"remote-backup-restore" || action==L"push-backup-restore";
    const auto remote=std::wstring(L"bash \"$HOME/nexus-server/current/Bootstrap/Templates/termux-server-control.sh\" ")+std::wstring(action);
    return run_remote(connection,remote,input,remoteJob?905000:backupJob?300000:45000);
}

namespace {
constexpr std::array readActions{L"status",L"system-status",L"logs",L"backups",L"release-list",
    L"accounts",L"sessions",L"audit",L"devices",L"services",L"translation-status",L"log-settings"};
constexpr size_t maxReadResult=4*1024*1024;

std::wstring read_command(){
    // Keep the command text separate from SSH stdin. Stdin carries only framed requests.
    const std::string script=std::string(R"sh(
export LC_ALL=C
probe_system() (
)sh")+std::string(systemStatusScript)+R"sh(
)
while IFS=$'\t' read -r action payload; do
    rc=0
    case "$action" in
        system-status) response=$(probe_system 2>&1 </dev/null) || rc=$? ;;
        release-list) response=$(bash "$HOME/nexus-server/release-command" list 2>&1 </dev/null) || rc=$? ;;
        status|logs|backups|accounts|sessions|audit|devices|services|translation-status|log-settings)
            response=$(bash "$HOME/nexus-server/current/Bootstrap/Templates/termux-server-control.sh" "$action" 2>&1 <<< "$payload") || rc=$? ;;
        *) response='Invalid read operation'; rc=2 ;;
    esac
    printf 'FW3READ %d %d\n%s' "$rc" "${#response}" "$response"
done
)sh";
    const auto shell_literal=[](std::string_view value){
        std::string quoted="'";
        for(const char c:value){
            if(c=='\'') quoted+="'\\''";
            else if(c!='\r') quoted+=c;
        }
        return quoted+"'";
    };
    const std::string command=
        "root=\"$HOME/nexus-server\"; worker=\"$root/current/Bootstrap/Server/host-read.js\"; "
        "if [ -f \"$worker\" ]; then exec node \"$worker\" stream \"$root\" "+
        shell_literal(systemStatusScript)+"; fi; exec bash -c "+shell_literal(script);
    return from_utf8(command);
}

bool same_connection(const Connection& a,const Connection& b){
    return a.endpoint==b.endpoint && a.port==b.port && a.identity==b.identity &&
        a.knownHosts==b.knownHosts && a.hostKeyAlias==b.hostKeyAlias;
}
}

struct ReadChannel::Impl {
    std::mutex mutex;
    Connection connection;
    std::unique_ptr<RemoteProcess> remote;

    bool exchange(std::wstring_view action,std::string_view input,Result& result){
        auto request=to_utf8(action)+"\t"+std::string(input)+"\n";
        const bool sent=remote->write(request);
        SecureZeroMemory(request.data(),request.size());
        if(!sent) return false;

        const auto deadline=GetTickCount64()+8000;
        std::string output;
        size_t body=0, length=0;
        unsigned exit=2;
        while(GetTickCount64()<deadline){
            DWORD available{}, received{};
            char buffer[8192];
            if(!PeekNamedPipe(remote->readOutput.value,nullptr,0,nullptr,&available,nullptr)) return false;
            if(!available){
                if(WaitForSingleObject(remote->process.value,5)!=WAIT_TIMEOUT) return false;
                continue;
            }
            if(!ReadFile(remote->readOutput.value,buffer,std::min<DWORD>(available,sizeof(buffer)),&received,nullptr) ||
               !received || output.size()+received>maxReadResult+64) return false;
            output.append(buffer,received);
            if(!body){
                const auto newline=output.find('\n');
                if(newline==std::string::npos){if(output.size()>64) return false;continue;}
                if(newline>64 || !output.starts_with("FW3READ ")) return false;
                const auto end=output.data()+newline;
                auto code=std::from_chars(output.data()+8,end,exit);
                if(code.ec!=std::errc{} || code.ptr==end || *code.ptr!=' ') return false;
                auto size=std::from_chars(code.ptr+1,end,length);
                if(size.ec!=std::errc{} || size.ptr!=end || length>maxReadResult) return false;
                body=newline+1;
            }
            if(output.size()==body+length){
                result={exit,from_utf8(std::string_view(output).substr(body))};
                return true;
            }
            if(output.size()>body+length) return false;
        }
        return false;
    }
};

ReadChannel::ReadChannel():impl_(std::make_unique<Impl>()){}
ReadChannel::~ReadChannel()=default;

Result ReadChannel::run(const Connection& connection,std::wstring_view action,std::string_view input){
    if(std::ranges::find(readActions,action)==readActions.end() || input.size()>16384 ||
       input.find_first_of("\r\n\t\0",0,4)!=std::string_view::npos || (privileged(action) && input.empty()))
        return nexus::run(connection,action,input);
    {
        std::lock_guard lock(impl_->mutex);
        if(!same_connection(connection,impl_->connection)) impl_->remote.reset();
        if(!impl_->remote){
            auto remote=std::make_unique<RemoteProcess>();
            if(remote->open(connection,read_command()).empty()){
                impl_->connection=connection;
                impl_->remote=std::move(remote);
            }
        }
        Result result;
        if(impl_->remote && impl_->exchange(action,input,result)) return result;
        impl_->remote.reset();
    }
    return nexus::run(connection,action,input);
}

Result upload_logo(const Connection& connection,std::wstring_view file,std::string_view admin){
    if(admin.empty() || admin.size()>16384) return fail(L"관리자 정보를 확인하세요.");
    const std::wstring filename(file);
    if(!regular(filename)) return fail(L"이미지 파일을 선택하세요.");
    Handle input{CreateFileW(filename.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
    LARGE_INTEGER size{};
    if(input.value==INVALID_HANDLE_VALUE || !GetFileSizeEx(input.value,&size) || size.QuadPart<=0 || size.QuadPart>2*1024*1024)
        return fail(L"2 MiB 이하의 PNG, JPEG 또는 WebP 파일을 선택하세요.");
    std::string bytes(static_cast<size_t>(size.QuadPart),0);
    DWORD count{};
    if(!ReadFile(input.value,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)||count!=bytes.size())
        return fail(L"이미지 파일을 읽지 못했습니다.");
    DWORD chars{};
    constexpr DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    const auto source=reinterpret_cast<const BYTE*>(bytes.data());
    if(!CryptBinaryToStringA(source,count,flags,nullptr,&chars)) return fail(L"이미지 인코딩 실패");
    std::string encoded(chars,0);
    if(!CryptBinaryToStringA(source,count,flags,encoded.data(),&chars)) return fail(L"이미지 인코딩 실패");
    encoded.resize(chars);
    return run(connection,L"company-logo",R"({"admin":)"+std::string(admin)+R"(,"image":")"+encoded+R"("})");
}

Result stage_release(const Connection& connection,std::wstring_view archive){
    if(!archive.ends_with(L".tar.gz") || !regular(std::wstring(archive))) return fail(L"Select a Nexus Android .tar.gz release.");
    SECURITY_ATTRIBUTES inherited{sizeof(inherited),nullptr,TRUE};
    Handle file{CreateFileW(std::wstring(archive).c_str(),GENERIC_READ,FILE_SHARE_READ,&inherited,OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN,nullptr)};
    if(file.value==INVALID_HANDLE_VALUE) return fail(L"Could not open the release archive.");
    BCRYPT_ALG_HANDLE algorithm{};
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return fail(L"SHA-256 is unavailable.");
    BCRYPT_HASH_HANDLE hash{};
    bool ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
    std::array<UCHAR,65536> block{};
    DWORD bytes{};
    while(ok){
        if(!ReadFile(file.value,block.data(),static_cast<DWORD>(block.size()),&bytes,nullptr)){ok=false;break;}
        if(!bytes) break;
        ok=BCryptHashData(hash,block.data(),bytes,0)>=0;
    }
    std::array<UCHAR,32> digest{};
    if(ok) ok=BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm,0);
    LARGE_INTEGER start{};
    if(!ok || !SetFilePointerEx(file.value,start,nullptr,FILE_BEGIN)) return fail(L"Could not verify the release archive.");
    constexpr wchar_t hex[]=L"0123456789abcdef";
    std::wstring value;
    for(const auto byte:digest){
        value+=hex[byte>>4];
        value+=hex[byte&15];
    }
    return run_remote(connection,std::wstring(releaseCommand)+L"stage "+value+L" "+value.substr(0,16),{},900000,file.value);
}

Result activate_release(const Connection& connection,std::wstring_view release){
    if(release.size()<12 || release.size()>64 || release.find_first_not_of(L"0123456789abcdef")!=std::wstring_view::npos)
        return fail(L"Select a valid prepared release ID.");
    return run_remote(connection,std::wstring(releaseCommand)+L"activate "+std::wstring(release),{},180000);
}
}
