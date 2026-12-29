#include "deployment.hpp"
#include "packages.hpp"
#include <bcrypt.h>
#include <map>
#include <thread>
#include <mutex>

namespace fw3::deploy {
using namespace packages;
namespace {
struct Wipe {
    std::string& key;
    ~Wipe() { SecureZeroMemory(key.data(),key.size()); }
};
std::string mac(std::string_view key,std::string_view text,bool raw=false) {
    require(key.size()==32,"denied");
    BYTE digest[32]{};
    const auto bytes=[](std::string_view v){return reinterpret_cast<PUCHAR>(const_cast<char*>(v.data()));};
    require(BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE,bytes(key),32,bytes(text),static_cast<ULONG>(text.size()),
                       digest,sizeof digest)==0,"MAC failed");
    if(raw) return {reinterpret_cast<char*>(digest),32};
    std::string result;
    for (BYTE b:digest) {
        constexpr char digits[]="0123456789abcdef";
        result+=digits[b>>4];
        result+=digits[b&15];
    }
    return result;
}
struct Candidate {
    Release release{};
    fs::path path;
    bool conflict{};
};
using Selection=std::map<std::string,Candidate>;
Selection scan(const fs::path& folder,unsigned& ignored) {
    Selection result;
    for (const auto& file:fs::directory_iterator(folder)) {
        const auto& path=file.path();
        if (_wcsicmp(path.extension().c_str(),L".msi")) continue;
        try {
            Image data(path);
            Database db(path);
            const auto upgrade=db.field(L"UpgradeCode");
            const auto app=std::ranges::find(products,upgrade,&App::upgrade);
            require(app!=std::end(products),"unknown");
            auto text=db.field(L"ProductVersion");
            require(text.find_first_not_of(L"0123456789.")==text.npos,"version");
            std::string number;
            for (wchar_t digit:text) number.push_back(static_cast<char>(digit));
            Release r{app,number,data.size,data.digest()};
            const auto v=version(r.number);
            require(r.number==std::to_string(v[0])+"."+std::to_string(v[1])+"."+std::to_string(v[2]),"version");
            db.validate(r);
            auto& best=result[app->id];
            if (!best.release.app || v>version(best.release.number)) best={r,path};
            else if (v==version(best.release.number) && best.release.digest!=r.digest) best.conflict=true;
        } catch(const std::exception&) { ++ignored; }
    }
    return result;
}
Bytes snapshot(const Candidate& item) {
    auto data=read(item.path,10000000);
    verify(item.release,data);
    return data;
}
struct Catalog {
    Bytes raw=Client{}.get(L"/catalog.p7m",65536);
    std::vector<Release> list=parse(authenticate(raw));
    const Release& find(const App& app) const {
        return *std::ranges::find(list,&app,&Release::app);
    }
    std::string submit(std::string_view key,const std::vector<const Candidate*>& changes,
                       std::string op="publish",std::string target="-",std::string* child=nullptr) const {
        FILETIME ft{};
        GetSystemTimePreciseAsFileTime(&ft);
        const auto stamp=std::to_string(((ULONGLONG(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)-116444736000000000ULL);
        std::string manifest="FW3P2 "+hash(raw.data(),raw.size())+" "+stamp+" "+key_id(key)+" "+op+" "+target+"\n";
        DWORD amount{};
        for (auto item:changes) {
            const auto& r=item->release;
            manifest+=std::string(r.app->id)+" "+r.number+" "+std::to_string(r.bytes)+" "+r.digest+"\n";
            amount+=r.bytes;
        }
        manifest+="\n";
        const auto header=mac(key,manifest)+"\n"+manifest;
        const auto reply=Client{}.get(L"/publish",262144,amount+static_cast<DWORD>(header.size()),[&](HINTERNET req){
            send_body(req,header.data(),static_cast<DWORD>(header.size()));
            for (auto item:changes) {
                const auto& r=item->release;
                Image file(item->path);
                require(file.size==r.bytes && file.digest()==r.digest,"changed");
                for(DWORD pos=0;pos<file.size;pos+=262144) {
                    require(!busy_session(),"busy");
                    send_body(req,file.data()+pos,(std::min)(DWORD(262144),file.size-pos));
                }
            }
        });
        std::string result(reply.begin(),reply.end());
        if(child) {
            *child=mac(key,"grant "+target+" "+stamp,true);
            require(result==key_id(*child),"grant mismatch");
        }
        return result;
    }
};
#include "compare.inc"
}

bool has_key(const fs::path& data) {
    std::error_code error;
    return fs::is_regular_file(data/L"deploy-key.bin",error);
}
std::string load_key(const fs::path& data) {
    auto blob=read(data/L"deploy-key.bin",4096);
    DATA_BLOB input{static_cast<DWORD>(blob.size()),blob.data()},clear{};
    require(CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&clear),"denied");
    std::unique_ptr<void,decltype(&LocalFree)> owner(clear.pbData,LocalFree);
    std::string result(reinterpret_cast<char*>(clear.pbData),clear.cbData);
    SecureZeroMemory(clear.pbData,clear.cbData);
    require(result.size()==32,"denied");
    return result;
}
std::string issue_key(const fs::path& data,const std::string& peer) {
    auto key=load_key(data);
    Wipe wipe{key};
    std::string child;
    Catalog{}.submit(key,{},"grant",peer,&child);
    return child;
}
bool accept_key(const fs::path& data,std::string_view key) {
    if(has_key(data)) {
        try {
            auto previous=load_key(data);
            Wipe wipe{previous};
            require(Catalog{}.submit(previous,{},"check")!="admin","admin");
        } catch(const std::exception& e) {
            if(std::string_view(e.what())!="denied") throw;
        }
    }
    require(Catalog{}.submit(key,{},"check")=="publisher","denied");
    DATA_BLOB clear{static_cast<DWORD>(key.size()),reinterpret_cast<BYTE*>(const_cast<char*>(key.data()))},blob{};
    require(CryptProtectData(&clear,L"FW3 Deployment",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&blob),"DPAPI");
    std::unique_ptr<void,decltype(&LocalFree)> owner(blob.pbData,LocalFree);
    save(data/L"deploy-key.bin",Bytes(blob.pbData,blob.pbData+blob.cbData));
    return true;
}

Report run(const fs::path& data, Action action, const fs::path& source) {
    static std::mutex gate;
    std::lock_guard guard(gate);
    Report report;
    try {
        if (action==Action::automatic && !watching(data)) return report;
        if (action==Action::dashboard || action==Action::revoke || action==Action::cancel) {
            auto key=load_key(data);
            Wipe wipe{key};
            std::string op=action==Action::dashboard?"dashboard":action==Action::revoke?"revoke":"cancel";
            if(op!="dashboard") {
                auto id=source.string();
                require(id.size()==64 && id.find_first_not_of("0123456789abcdef")==id.npos,"id");
                Catalog{}.submit(key,{},op,id);
            }
            std::istringstream in(Catalog{}.submit(key,{},"dashboard"));
            std::string line,name,id,scope,stamp,tag,val,detail;
            std::getline(in,line);
            report.message=line.starts_with("idle")?L"시험 배포 없음":line.starts_with("blocked")?L"설치 실패 · 전체 배포 중단":L"시험 PC 확인 대기";
            if(!line.starts_with("idle")) report.rows.push_back({L"시험 배포",wide(line.substr(line.find(' ')+1)),L"",L"취소 가능"});
            while(std::getline(in,line)) {
                std::istringstream row(line);
                row>>tag;
                if(tag=="key") {
                    row>>val>>detail;
                    report.rows.push_back({L"배포 권한",wide(val),wide(detail),L"회수 가능"});
                } else if(tag=="device") {
                    row>>id>>name>>scope>>stamp;
                    std::time_t when=std::stoll(stamp);
                    std::tm localTime{};
                    wchar_t date[20]{};
                    if(localtime_s(&localTime,&when)==0) std::wcsftime(date,20,L"%m/%d %H:%M",&localTime);
                    report.rows.push_back({wide(name),wide(id),std::wstring(scope=="pc"?L"PC ":L"계정 ")+date,L"시험 PC 선택"});
                } else {
                    row>>val>>detail;
                    auto app=std::ranges::find(products,tag,&App::id);
                    if(app!=std::end(products)) report.rows.push_back({wide(name),app->name,wide(val),
                        detail=="ok"?L"설치 확인":detail=="waiting"?L"종료 대기":detail=="failed"?L"실패":
                        detail=="restart"?L"재시작 필요":detail=="busy"?L"작업 대기":L"미설치"});
                }
            }
            report.ok=true;
            return report;
        }
        const auto folder=data/L"배포";
        fs::create_directories(folder);
        unsigned ignored{};
        auto local=scan(folder,ignored);
        const bool importing=action==Action::importFolder;
        const bool separate=importing && !fs::equivalent(folder,source);
        auto selected=separate?scan(source,ignored):local;
        unsigned conflicts{};
        for (auto& [id,item]:selected) {
            if (item.conflict) { ++conflicts; continue; }
            if (!separate) continue;
            const auto found=local.find(id);
            if (found!=local.end()) {
                auto& existing=found->second;
                if (version(existing.release.number)>version(item.release.number)) continue;
                if (existing.release.number==item.release.number) {
                    if (existing.conflict || existing.release.digest!=item.release.digest) {
                        item.conflict=true;
                        ++conflicts;
                    }
                    continue;
                }
            }
            auto path=folder/(wide(id)+L"-Setup.msi");
            if (fs::exists(path) && (found==local.end() || !fs::equivalent(path,found->second.path)))
                throw std::runtime_error("collision");
            save(path,snapshot(item));
            item.path=path;
            local[id]=item;
        }
        for (const auto& app:products) {
            auto it=local.find(app.id);
            report.rows.push_back({app.name,it==local.end()?L"—":wide(it->second.release.number),L"—",L"확인 대기"});
        }
        const Catalog catalog;
        std::vector<const Candidate*> changes;
        std::vector<size_t> indices;
        size_t index=0;
        for (const auto& app:products) {
            auto& row=report.rows[index++];
            const auto& remote=catalog.find(app);
            row.server=wide(remote.number);
            auto found=local.find(app.id);
            auto choice=selected.find(app.id);
            if (choice!=selected.end() && choice->second.conflict) row.status=L"같은 버전 충돌";
            else if (found==local.end()) row.status=L"파일 없음";
            else if (found->second.conflict) row.status=L"같은 버전 충돌";
            else if (version(found->second.release.number)<version(remote.number)) row.status=L"서버가 최신";
            else if (row.local==row.server) row.status=L"최신";
            else if (choice==selected.end()) row.status=L"선택 안 함";
            else if (choice->second.release.number!=found->second.release.number) row.status=L"폴더에 상위 버전";
            else {
                row.status=L"배포 가능";
                changes.push_back(&found->second);
                indices.push_back(index-1);
            }
        }
        if(action==Action::compare) return compare(catalog,local);
        if (action!=Action::inspect && !changes.empty()) {
            if(action==Action::pilot && watching(data)) {
                report.message=L"시험 배포 전 폴더 자동 배포를 꺼 주세요.";
                return report;
            }
            require(has_key(data),"denied");
            auto key=load_key(data);
            Wipe wipe{key};
            const auto target=action==Action::pilot?source.string():"-";
            if(action==Action::pilot) require(target.size()==64 && target.find_first_not_of("0123456789abcdef")==target.npos,"id");
            if(action==Action::automatic && !watching(data)) return report;
            auto result=catalog.submit(key,changes,"publish",target);
            if(result=="testing") {
                report.message=L"시험 배포 시작 · 설치 결과를 기다립니다.";
                report.ok=true;
                return report;
            }
            require(result=="published","response");
            const Catalog after;
            for (auto i:indices) {
                auto& row=report.rows[i];
                row.server=wide(after.find(products[i]).number);
                require(row.server==row.local,"stale");
                row.status=L"배포 완료";
            }
        }
        report.message=action==Action::inspect ? L"배포 가능 "+std::to_wstring(changes.size())+L"개" :
            changes.empty()?L"새로 배포할 앱이 없습니다.":std::to_wstring(changes.size())+L"개 앱 배포 완료";
        if (ignored) report.message+=L" · 제외한 MSI "+std::to_wstring(ignored)+L"개";
        if (conflicts) report.message+=L" · 버전 충돌 "+std::to_wstring(conflicts)+L"개";
        report.ok=!conflicts;
    } catch(const fs::filesystem_error&) {
        report.message=L"폴더 접근 권한과 파일 사용 여부를 확인하세요.";
    } catch(const std::exception& e) {
        const std::string_view error=e.what();
        report.message=error=="denied"?L"배포키가 만료되었거나 이 작업에 필요한 권한이 없습니다.":
            error=="busy"?L"원격 또는 전송 작업 중입니다. 종료 후 다시 시도하세요.":
            error=="stale"?L"시험 배포 진행 여부와 서버 버전, PC 시간을 확인하세요.":
            error=="collision"?L"배포 폴더에 같은 이름의 다른 파일이 있습니다.":
            L"배포 서버 연결 또는 MSI 검증에 실패했습니다.";
    }
    return report;
}
}
