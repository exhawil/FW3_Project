#include "residues.hpp"
#include "programs.hpp"
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
#include <map>
#include <set>

namespace sysinfo {
namespace {
struct Hive { HKEY root; REGSAM view; const wchar_t* label; };
const Hive hives[] = {{HKEY_CURRENT_USER,0,L"HKCU"}, {HKEY_LOCAL_MACHINE,KEY_WOW64_64KEY,L"HKLM64"},
                      {HKEY_LOCAL_MACHINE,KEY_WOW64_32KEY,L"HKLM32"}};
struct Reg {
    HKEY value{};
    ~Reg() { if (value) RegCloseKey(value); }
};
Text product(Text s) {
    for (View suffix : {L" for Windows", L".exe"}) {
        if (s.size()>suffix.size() && equal(View(s).substr(s.size()-suffix.size()),suffix))
            s.resize(s.size()-suffix.size());
    }
    return s;
}
bool contains(View s, View part) {
    return !part.empty() && FindStringOrdinal(FIND_FROMSTART,s.data(),int(s.size()),part.data(),int(part.size()),TRUE)>=0;
}
bool reserved(View name) {
    for (View s : {L"Microsoft",L"Windows",L"Classes",L"Policies",L"Clients",L"RegisteredApplications",
                   L"Google",L"Mozilla",L"Packages",L"Programs",L"Common Files",L"Temp",L"FW3",
                   L"Application Data",L"System",L"Default",L"USOShared",L"ssh",L"Start Menu",L"Credentials",L"Installer",L"Package Cache",L"Intel",L"NVIDIA Corporation",L"Adobe"})
        if (equal(name,s)) return true;
    return name.size()<3 || name.starts_with(L"FW3.Isolated.") || name.front()==L'.';
}
bool missing(const fs::path& p) {
    if (GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES) return false;
    const auto e=GetLastError();
    return e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND;
}
bool ordinary(const fs::path& p) {
    if (!p.is_absolute() || p!=p.lexically_normal() || GetDriveTypeW(p.root_path().c_str())!=DRIVE_FIXED) return false;
    for (auto current=p;current!=current.root_path();current=current.parent_path()) {
        auto a=GetFileAttributesW(current.c_str());
        if (a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY) || (a&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
Text install_dir(HKEY k) {
    for (auto field : {L"InstallDir", L"InstallLocation", L"InstallPath", L"InstallationDirectory"}) {
        wchar_t buf[2048]{};
        DWORD cb=sizeof buf;
        if (RegGetValueW(k,nullptr,field,RRF_RT_REG_SZ|RRF_RT_REG_EXPAND_SZ,nullptr,buf,&cb)) continue;
        Text path=buf;
        if (path.size()>2 && path.front()==L'"' && path.back()==L'"') path=path.substr(1,path.size()-2);
        fs::path p(path);
        if (p.is_absolute() && p.root_name().native().size()==2 && GetDriveTypeW(p.root_path().c_str())==DRIVE_FIXED)
            return path;
    }
    return {};
}
Text fingerprint(View path, ULONGLONG stamp) {
    // Change detector only. Mutations always use the freshly scanned allowlist.
    for (auto c:path) stamp=(stamp^c)*1099511628211ULL;
    return std::to_wstring(stamp);
}
bool measure(Residue& r, ULONGLONG& stamp) {
    std::error_code ec;
    size_t count=0;
    for (fs::recursive_directory_iterator i(r.path,ec),end; !ec && i!=end; i.increment(ec)) {
        const auto& p=i->path();
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (++count>50000 || i.depth()>60 || !GetFileAttributesExW(p.c_str(),GetFileExInfoStandard,&a) ||
            (a.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        stamp=(stamp*1099511628211ULL)^filetime_value(a.ftLastWriteTime)^filetime_value(a.ftCreationTime)
            ^(ULONGLONG(a.nFileSizeHigh)<<32)^a.nFileSizeLow;
        for (auto c:p.native()) stamp=(stamp^c)*1099511628211ULL;
        if (!(a.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) {
            ++r.files;
            r.bytes+=(ULONGLONG(a.nFileSizeHigh)<<32)+a.nFileSizeLow;
            if (equal(p.extension().native(),L".exe") || equal(p.extension().native(),L".sys")) r.eligible=false;
        }
    }
    return !ec;
}
using Names=std::set<Text,OrdinalLess>;
struct Discovery {
    Residues result;
    Text query;
    Names orphans, live;
    std::vector<Text> locations;
    bool incomplete=false, personal=false;

    bool used(View name, View path={}) const {
        for (auto& s:live)
            if (equal(s,name) || (s.size()>name.size() && equal(View(s).substr(0,name.size()),name)
                && wcschr(L" -_.(",s[name.size()]))) return true;
        for (auto& s:locations) if (!path.empty() && contains(s,path)) return true;
        return false;
    }
    void registrations(const Hive& hive) {
        Reg root;
        if (RegOpenKeyExW(hive.root,L"Software",0,KEY_READ|hive.view,&root.value)) {
            result.warnings.push_back(Text(hive.label)+L" Software 접근 불가");
            return;
        }
        for (DWORD n=0;;++n) {
            wchar_t key[256]; DWORD len=256;
            const auto status=RegEnumKeyExW(root.value,n,key,&len,nullptr,nullptr,nullptr,nullptr);
            if (status==ERROR_NO_MORE_ITEMS) break;
            if (status) {result.warnings.push_back(Text(hive.label)+L" 열거 중단");break;}
            const auto name=product(key);
            if (reserved(name) || (!query.empty() && !contains(key,query))) continue;
            Reg sub;
            if (RegOpenKeyExW(root.value,key,0,KEY_READ|hive.view,&sub.value)) continue;
            const auto dir=install_dir(sub.value);
            const bool gone=!dir.empty() && missing(dir);
            if (!gone && query.empty()) continue;
            FILETIME stamp{};
            DWORD children=0;
            if (RegQueryInfoKeyW(sub.value,nullptr,nullptr,nullptr,&children,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&stamp)) continue;
            if (gone) orphans.insert(name);
            else if (!dir.empty()) live.insert(name);
            Text path=Text(hive.label)+L"\\Software\\"+key;
            const bool match=query.empty() || equal(query,name);
            Text why=gone?L"설치 경로 없음 · "+dir:dir.empty()?L"이름 일치 · 설치 경로 미확인":L"설치 경로 존재 또는 확인 불가";
            if (children) why+=L" · 하위 키 포함";
            result.items.push_back({L"레지스트리",path,why,fingerprint(path,filetime_value(stamp)),gone && match && !children});
        }
    }
    void directory(const fs::path& p, bool data, bool nested=false) {
        const auto leaf=p.filename().native();
        const auto name=product(leaf);
        if (reserved(name)) return;
        const bool orphan=orphans.contains(name);
        const bool web=equal(p.extension().native(),L".exe") && ordinary(p) && ordinary(p/L"EBWebView");
        const bool exact=query.empty()?orphan||web:equal(query,name);
        if (!exact && (query.empty() || !contains(leaf,query))) {
            if (!nested && (!query.empty() || !orphans.empty()) && ordinary(p)) {
                auto child=[&](const Text& s) {
                    if (query.empty() && !contains(leaf,s)) return;
                    for (const auto& childName:{s,s+L" for Windows",s+L".exe"})
                        if (ordinary(p/childName)) directory(p/childName,data,true);
                };
                if (!query.empty()) child(query);
                else for (auto& s:orphans) child(s);
            }
            return;
        }
        const bool active=used(name,p.native());
        Residue r{L"폴더",p.native(),active?L"설치 또는 실행 흔적":orphan?L"설치 경로가 사라진 제품":web?L"WebView 데이터":L"이름 일치"};
        const bool corroborated=orphan || (personal && (web || (!query.empty() && equal(leaf,query))));
        r.eligible=data && exact && !active && !incomplete && corroborated;
        if (data && !corroborated && exact) r.evidence+=L" · 추가 근거 필요";
        ULONGLONG stamp=0;
        if (!ordinary(p) || !exact || active) r.eligible=false;
        else if (!measure(r,stamp)) {r.eligible=false;r.evidence+=L" · 링크, 접근 제한 또는 검사 한도";}
        else if (!r.eligible && data && corroborated) r.evidence+=L" · 실행 파일 또는 검사 제한";
        if (!data) r.evidence+=L" · 설치 폴더";
        if (!exact) r.evidence+=L" · 부분 일치";
        r.id=fingerprint(p.native(),stamp);
        result.items.push_back(std::move(r));
        if (!nested && !exact) {
            const auto child=p/query;
            if (ordinary(child)) directory(child,data,true);
            if (ordinary(p/(query+L" for Windows"))) directory(p/(query+L" for Windows"),data,true);
        }
    }
    // System services can leave only Publisher\Product\Version after the
    // uninstaller and the Software key have both disappeared.
    static bool version_name(View name) {
        if (name.starts_with(L"v")) name.remove_prefix(1);
        auto digits=[&] {
            size_t n=0;
            while (n<name.size() && name[n]>=L'0' && name[n]<=L'9') ++n;
            name.remove_prefix(n);
            return n!=0;
        };
        if (!digits()) return false;
        int dots=0;
        while (name.starts_with(L".")) {
            name.remove_prefix(1);
            if (!digits() || ++dots>3) return false;
        }
        if (dots<2) return false;
        for (View channel:{L" nightly ",L" beta ",L" alpha ",L" rc "}) {
            if (name.starts_with(channel)) {
                name.remove_prefix(channel.size());
                if (!digits()) return false;
                break;
            }
        }
        if (name.empty()) return true;
        if (!name.starts_with(L" (")) return false;
        name.remove_prefix(2);
        return digits() && name==L")";
    }

    bool version_tree(const fs::path& vendor) {
        const auto publisher=vendor.filename().native();
        if (reserved(publisher) || !ordinary(vendor)) return false;
        std::error_code ec;
        std::vector<fs::path> children;
        for (fs::directory_iterator i(vendor,ec),end;!ec && i!=end;i.increment(ec)) {
            if (children.size()>=128) return false;
            children.push_back(i->path());
        }
        if (ec) return false;
        bool found=false;
        for (const auto& app:children) {
            const Text name=product(app.filename().native());
            if (reserved(name) || (!query.empty() && !equal(query,name)) ||
                !contains(publisher,name) || !ordinary(app)) continue;
            std::vector<fs::path> empty;
            bool exclusive=true;
            size_t visited=0;
            for (fs::directory_iterator i(app,ec),end;!ec && i!=end;i.increment(ec)) {
                if (++visited>512) {exclusive=false;break;}
                const auto& p=i->path();
                if (version_name(p.filename().native()) && ordinary(p) && fs::is_empty(p,ec) && !ec)
                    empty.push_back(p);
                else exclusive=false;
                if (ec) break;
            }
            if (ec || empty.empty()) continue;
            found=true;
            auto add=[&](const fs::path& p,size_t count) {
                const bool active=used(name,app.native()) || used(publisher,vendor.native());
                Residue r{L"폴더",p.native(),L"시스템 프로필 · "+name+L" · 빈 버전 폴더 "+std::to_wstring(count)+L"개"};
                ULONGLONG stamp=0;
                r.eligible=!active && !incomplete && measure(r,stamp) && !r.files;
                if (!r.eligible) r.evidence+=L" · 설치·실행 흔적 또는 검사 제한";
                r.id=fingerprint(r.path,stamp);
                result.items.push_back(std::move(r));
            };
            if (exclusive) add(children.size()==1?vendor:app,empty.size());
            else for (auto& p:empty) add(p,1);
        }
        return found;
    }
    void root(const fs::path& p,bool data=true,bool systemProfile=false) {
        if (!ordinary(p)) {
            if (!missing(p)) result.warnings.push_back(L"검사 제외 · "+p.native());
            return;
        }
        std::error_code ec;
        for (fs::directory_iterator i(p,ec),end;!ec && i!=end;i.increment(ec)) {
            auto a=GetFileAttributesW(i->path().c_str());
            if (a==INVALID_FILE_ATTRIBUTES || !(a&FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (systemProfile && version_tree(i->path())) continue;
            directory(i->path(),data);
        }
        if (ec) result.warnings.push_back(p.native()+L" · 열거 중단");
    }
};
} // namespace

Residues find_residues(Text query) {
    query=product(query);
    if (!query.empty() && (query.size()<2 || query.find_first_of(L"\\/:*?\"<>|")!=Text::npos || query.back()==L'.' || query.back()==L' '))
        fail(L"프로그램 이름을 두 글자 이상 입력하세요.",ERROR_INVALID_PARAMETER);
    Discovery d;
    d.query=query;
    auto apps=list_programs(false);
    d.incomplete=!apps.warnings.empty();
    d.result.warnings=std::move(apps.warnings);
    for (auto& a:apps.entries) {
        d.live.insert(product(a.name));
        d.live.insert(a.publisher);
        d.locations.insert(d.locations.end(),{a.location,a.icon,a.uninstall});
    }
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    PROCESSENTRY32W pe{sizeof(pe)};
    if (snapshot && Process32FirstW(snapshot.get(),&pe)) {
        do {
            d.live.insert(product(pe.szExeFile));
            Handle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pe.th32ProcessID));
            wchar_t path[2048]; DWORD len=2048;
            if (proc && QueryFullProcessImageNameW(proc.get(),0,path,&len)) d.locations.emplace_back(path);
        } while (Process32NextW(snapshot.get(),&pe));
    } else {d.incomplete=true;d.result.warnings.push_back(L"실행 중인 앱 확인 실패");}
    for (auto& hive:hives) d.registrations(hive);
    for (auto& r:d.result.items) {
        if (d.incomplete || d.used(product(fs::path(r.path).filename().native()))) {
            r.eligible=false;r.evidence+=L" · 설치 또는 실행 여부 확인 필요";
        }
    }
    for (auto id:{&FOLDERID_RoamingAppData,&FOLDERID_LocalAppData,&FOLDERID_LocalAppDataLow,&FOLDERID_ProgramData,
                  &FOLDERID_ProgramFiles,&FOLDERID_ProgramFilesX86,&FOLDERID_UserProgramFiles}) {
        PWSTR path=nullptr;
        d.personal=id==&FOLDERID_RoamingAppData || id==&FOLDERID_LocalAppData || id==&FOLDERID_LocalAppDataLow;
        if (SUCCEEDED(SHGetKnownFolderPath(*id,KF_FLAG_DONT_VERIFY,nullptr,&path)))
            d.root(path,id!=&FOLDERID_ProgramFiles && id!=&FOLDERID_ProgramFilesX86 && id!=&FOLDERID_UserProgramFiles);
        CoTaskMemFree(path);
    }
    d.personal=false;
    wchar_t sys[MAX_PATH];
    if (GetSystemDirectoryW(sys,MAX_PATH)) {
        for (auto sub:{L"Roaming",L"Local"}) d.root(fs::path(sys)/L"config\\systemprofile\\AppData"/sub,true,true);
    }
    if (!query.empty() || !d.result.items.empty()) {
        auto refs=scan();
        for (auto& e:refs.entries) {
            for (auto& r:d.result.items) if (r.eligible && r.kind==L"폴더" && contains(e.command,r.path)) {
                r.eligible=false;
                r.evidence+=L" · 시작 항목 또는 서비스에서 참조";
            }
            if (query.empty() || (!contains(e.id.name,query) && !contains(e.title,query) && !contains(e.command,query))) continue;
            d.result.items.push_back({source_name(e.id.source),id_text(e.id),
                (e.target.health==Health::missing?L"대상 없음 · ":L"등록 참조 · ")+e.command});
        }
        d.result.warnings.insert(d.result.warnings.end(),refs.warnings.begin(),refs.warnings.end());
    }
    return std::move(d.result);
}


namespace {
fs::path record(const fs::path& base,View id) {
    GUID guid{};
    if (base.empty() || id.size()!=38 || id.front()!=L'{' || FAILED(CLSIDFromString(Text(id).c_str(),&guid)))
        fail(L"격리 기록 ID가 올바르지 않습니다.");
    return base/(Text(id)+L".residue");
}
const Hive* registry_path(const Text& path) {
    for (auto& h:hives) {
        Text prefix=Text(h.label)+L"\\Software\\";
        if (path.starts_with(prefix) && path.size()>prefix.size() && path.find(L'\\',prefix.size())==Text::npos) return &h;
    }
    return nullptr;
}
bool relocate(const fs::path& base,const Text& token,const Text& path,bool restore,bool inspect=false) {
    if (const auto hive=registry_path(path)) {
        Reg root;
        const auto status=RegOpenKeyExW(hive->root,L"Software",0,hive->view|KEY_READ|(inspect?0:KEY_WRITE),&root.value);
        if (status) fail(L"레지스트리를 열 수 없습니다.",status);
        const Text name=path.substr(path.rfind(L'\\')+1), backup=L"FW3.Isolated."+token;
        if (inspect) {
            Reg key;
            auto e=RegOpenKeyExW(root.value,backup.c_str(),0,KEY_READ|hive->view,&key.value);
            if (e && e!=ERROR_FILE_NOT_FOUND) fail(L"격리된 키 확인 실패",e);
            return !e;
        }
        const auto e=RegRenameKey(root.value,restore?backup.c_str():name.c_str(),restore?name.c_str():backup.c_str());
        if (e) fail(L"레지스트리 이동 실패 · "+path,e);
    } else {
        const auto backup=base/(token+L".isolated");
        if (inspect) return ordinary(backup);
        std::vector<Handle> pinned;
        for (auto parent=fs::path(path).parent_path();parent!=parent.root_path();parent=parent.parent_path()) {
            Handle h(CreateFileW(parent.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,
                                 OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
            FILE_ATTRIBUTE_TAG_INFO info{};
            if (!h || !GetFileInformationByHandleEx(h.get(),FileAttributeTagInfo,&info,sizeof(info)) ||
                (info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)) fail(L"원래 폴더의 상위 경로 확인 실패");
            pinned.push_back(std::move(h));
        }
        if (!ordinary(fs::path(path).parent_path()) || !ordinary(restore?backup:fs::path(path)))
            fail(L"폴더가 사라졌거나 연결 지점이 포함되어 있습니다.");
        if (!MoveFileExW(restore?backup.c_str():path.c_str(),restore?path.c_str():backup.c_str(),MOVEFILE_WRITE_THROUGH))
            win_fail(L"폴더 이동 실패 · "+path);
    }
    return true;
}
Text original(const fs::path& base,const Text& token) {
    const auto p=record(base,token);
    Handle file(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if (!file) win_fail(L"격리 기록 열기 실패");
    const DWORD size=GetFileSize(file.get(),nullptr);
    if (!size || size%2 || size>65534) fail(L"잘못된 격리 기록");
    Text value(size/2,L'\0');
    DWORD n=0;
    if (!ReadFile(file.get(),value.data(),size,&n,nullptr) || n!=size || value.find(L'\0')!=Text::npos)
        fail(L"격리 기록 읽기 실패");
    return value;
}
Text isolate(const fs::path& base,const Residue& r) {
    GUID guid{};
    check_hresult(CoCreateGuid(&guid),L"Create isolation ID");
    wchar_t buf[40]{};
    StringFromGUID2(guid,buf,40);
    const auto p=record(base,buf);
    try {
        Handle file(CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if (!file) win_fail(L"격리 기록 생성 실패");
        DWORD n=0,size=DWORD(r.path.size()*sizeof(wchar_t));
        if (!WriteFile(file.get(),r.path.data(),size,&n,nullptr) || n!=size || !FlushFileBuffers(file.get()))
            win_fail(L"격리 기록 저장 실패");
        relocate(base,buf,r.path,false);
    } catch (...) {
        if (!relocate(base,buf,r.path,false,true)) DeleteFileW(p.c_str());
        throw;
    }
    return buf;
}
// Pin every parent during deletion. A redirect or a busy file stops this item.
void erase_folder(const fs::path& path,int depth=0) {
    if (depth>62) fail(L"격리 폴더 깊이 한도 초과");
    Handle lock(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES|DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    FILE_ATTRIBUTE_TAG_INFO info{};
    if (!lock || !GetFileInformationByHandleEx(lock.get(),FileAttributeTagInfo,&info,sizeof(info)))
        win_fail(L"격리 항목 열기 실패 · "+path.native());
    if (info.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) fail(L"연결 지점 삭제 거부");
    if (info.FileAttributes&FILE_ATTRIBUTE_DIRECTORY) {
        std::error_code ec;
        for (fs::directory_iterator it(path,ec),end;!ec && it!=end;it.increment(ec)) erase_folder(it->path(),depth+1);
        if (ec) fail(L"격리 폴더 열거 실패",ec.value());
    }
    FILE_DISPOSITION_INFO dispose{TRUE};
    if (!SetFileInformationByHandle(lock.get(),FileDispositionInfo,&dispose,sizeof(dispose)))
        win_fail(L"격리 항목 삭제 실패 · "+path.native());
}
void purge_one(const fs::path& base,const Text& id) {
    const auto path=original(base,id);
    if (const auto hive=registry_path(path)) {
        const auto e=RegDeleteKeyExW(hive->root,(L"Software\\FW3.Isolated."+id).c_str(),hive->view,0);
        if (e) fail(L"격리된 키 삭제 실패",e);
    } else erase_folder(base/(id+L".isolated"));
    if (!DeleteFileW(record(base,id).c_str())) win_fail(L"삭제 완료, 기록 삭제 실패");
}
void restore_one(const fs::path& base,const Text& id) {
    relocate(base,id,original(base,id),true);
    if (!DeleteFileW(record(base,id).c_str())) win_fail(L"복원 완료, 기록 삭제 실패");
}
}
Residues residue_history() {
    Residues result;
    with_registry_cleanup_backups(false,[&](const fs::path& base) {
        if (base.empty()) return;
        for (const auto& file:fs::directory_iterator(base)) {
            if (file.path().extension()!=L".residue") continue;
            const auto id=file.path().stem().native();
            try {
                auto path=original(base,id);
                if (relocate(base,id,path,false,true))
                    result.items.push_back({registry_path(path)?L"레지스트리":L"폴더",path,L"격리됨 · "+id,id,true});
                else result.warnings.push_back(L"격리본 없음 · "+path);
            } catch (const Failure& e) { result.warnings.push_back(e.message); }
        }
    });
    return result;
}
std::vector<Text> isolate_residues(Text query,const std::vector<Text>& ids) {
    auto fresh=find_residues(query);
    std::vector<Residue> selected;
    Names seen;
    for (auto& id:ids) {
        auto it=std::ranges::find(fresh.items,id,&Residue::id);
        if (it==fresh.items.end() || !it->eligible || !seen.insert(id).second ||
            std::ranges::count(fresh.items,id,&Residue::id)!=1)
            fail(L"항목이 바뀌었거나 격리할 수 없습니다. 다시 검색하세요.",ERROR_REVISION_MISMATCH);
        selected.push_back(*it);
    }
    std::vector<Text> tokens;
    with_registry_cleanup_backups(true,[&](const auto& base) {
        for (auto& r:selected) tokens.push_back(isolate(base,r));
    });
    return tokens;
}
void purge_residue(View id) {
    with_registry_cleanup_backups(false,[&](const auto& base){ purge_one(base,Text(id)); });
}
void restore_residue(View id) {
    with_registry_cleanup_backups(false,[&](const auto& base){ restore_one(base,Text(id)); });
}
} // namespace sysinfo
