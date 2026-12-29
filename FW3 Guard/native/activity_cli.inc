// These commands are local. Only an explicit "share ... --yes" can invoke Transfer.
int companion_command(const wchar_t* id,const std::vector<std::wstring>& args) {
    auto program=fw3::cli::lookup(id);
    if (!program) return 2;
    const auto path=fw3::cli::installed_path(*program);
    if (path.empty()) {std::cerr<<"Required FW3 app not installed.\n";return 1;}
    DWORD status{};
    if (!fw3::app::forward_cli(path,args,status)) {
        std::cerr<<"Could not launch companion: "<<GetLastError()<<'\n';return 1;
    }
    return int(status);
}

std::string quoted_text(std::string_view value) {
    std::string s="\"";
    for (unsigned char c:value) {
        if (c=='"' || c=='\\') s+='\\';
        s+=c<32?' ':static_cast<char>(c);
    }
    return s+'"';
}

int activity_command(int argc,char** argv) {
    using namespace fw3::guard;
    if (argc<3) return 2;
    std::string_view action=argv[2];
    if (argc==3 && (action=="on" || action=="off" || action=="alerts")) {
        if (!set_activity(action=="on"?1:action=="alerts"?2:0)) return 1;
        notify_activity();
        return 0;
    }
    if (action=="leftovers" && argc==4) {
        int n{}; auto wide=CommandLineToArgvW(GetCommandLineW(),&n);
        if (!wide) return 2;
        std::wstring name=n==4?wide[3]:L"";
        LocalFree(wide);
        if (name.size()<2 || name.starts_with(L"--")) return 2;
        return companion_command(L"systeminfo",{L"leftovers",L"scan",name,L"--json"});
    }
    auto snapshot=read_activity();
    if (action=="status" && argc==3) {
        std::cout<<"{\"configured\":"<<read_network_settings().activity<<",\"running\":"
                 <<(snapshot?int(snapshot->mode):-1)<<",\"pairs\":"<<(snapshot?snapshot->rows.size():0)<<"}\n";
        return 0;
    }
    auto row_id=[&](const Activity& row){return std::to_string(snapshot->generation)+"-"+std::to_string(row.serial);};
    if (action=="vote" && argc==5) {
        std::string_view choice=argv[4];
        if (choice!="allow" && choice!="block" && choice!="reset") return 2;
        std::string key;
        if (choice=="reset" && std::string_view(argv[3])=="all") key="all";
        else if (snapshot) for (auto& r:snapshot->rows) if (row_id(r)==argv[3]) key=pair_key(r.app.data(),r.host.data());
        if (key.empty()) {std::cerr<<"Unknown activity ID.\n";return 2;}
        if (!vote_on_pair(key,choice=="allow"?1:choice=="block"?-1:0)) return 1;
        notify_activity();
        return 0;
    }
    if (action=="audit" && argc==4) {
        if (!snapshot) return 1;
        for (auto& r:snapshot->rows) if (row_id(r)==argv[3]) {
            std::filesystem::path path(r.app.data());
            if (!path.is_absolute() || path.root_name().native().size()!=2 || GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED ||
                !fw3::guard::ascii_lower(port_field(path.extension().native())).ends_with(".exe")) return 2;
            return companion_command(L"systeminfo",{L"file-audit",path.native(),L"--sha256",L"--json"});
        }
        std::cerr<<"Unknown activity ID.\n";return 2;
    }
    const bool preview=action=="preview";
    const bool share=preview || action=="share";
    if (preview ? argc!=4 : share ? argc!=7 || std::string_view(argv[6])!="--yes" : action!="report" || argc>4) return 2;
    const auto host=argc>=4?normalize_host(argv[3]):std::string{};
    if (argc>=4 && (!valid_hostname(host) || host.find('.')==host.npos)) return 2;
    const auto votes=read_network_settings().votes;
    std::ostringstream out;
    out<<std::boolalpha<<"{\"schema\":\"fw3.guard.activity.v1\",\"mode\":"<<(snapshot?int(snapshot->mode):-1)
       <<",\"activity\":[";
    bool comma=false,matched=false;
    if (snapshot) for (auto& r:snapshot->rows) {
        const std::string_view domain(r.host.data());
        if ((!host.empty() && domain!=host) || !valid_hostname(domain)) continue;
        const std::filesystem::path path(r.app.data());
        if (comma) out<<',';
        comma=matched=true;
        out<<'{';
        if (!share) {
            auto match=votes.find(pair_key(r.app.data(),domain));
            out<<"\"id\":"<<quoted_text(row_id(r))<<",\"score\":"<<(match==votes.end()?0:match->second)<<',';
        }
        out<<"\"app\":"<<quoted_text(port_field(path.filename().native()))
           <<",\"host\":"<<quoted_text(domain)<<",\"requests\":"<<r.requests<<",\"background\":"<<r.background
           <<",\"failures\":"<<r.failures<<",\"repeatedFailure\":"<<(r.failures>=3)<<",\"blocked\":"<<r.blocked
           <<",\"threats\":"<<r.threats<<",\"newDomain\":"<<r.newHost<<",\"newApp\":"<<r.newApp
           <<",\"suspiciousName\":"<<suspicious_name(domain)<<",\"tracker\":"<<tracker(domain)
           <<",\"periodMs\":"<<(r.regular>=3?r.interval:0)<<",\"spanMs\":"<<(r.last-r.first);
        if (!share && path.is_absolute() && path.root_name().native().size()==2 && GetDriveTypeW(path.root_path().c_str())==DRIVE_FIXED) {
            const auto attrs=GetFileAttributesW(path.c_str());
            const auto error=GetLastError();
            out<<",\"executableMissing\":"<<(attrs==INVALID_FILE_ATTRIBUTES && (error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND));
        }
        out<<'}';
    }
    out<<"],\"events\":[";
    comma=false;
    for (const auto& e:recent_blocks()) {
        if (!host.empty() && host!=e.host) continue;
        if (comma) out<<',';
        comma=matched=true;
        out<<"{\"host\":"<<quoted_text(e.host)<<",\"app\":"<<quoted_text(port_field(std::wstring(e.app_name())))
           <<",\"fileTime\":"<<quoted_text(std::to_string(e.time))<<",\"reason\":"<<unsigned(e.reason)<<",\"hits\":"<<e.hits<<"}";
    }
    out<<"]}\n";
    if (!share || preview) {std::cout<<out.str();return std::cout?0:1;}
    if (!matched) { std::cerr<<"No events for this host.\n";return 1; }
    const std::string device=argv[4],addr=argv[5];
    if (device.empty() || device.size()>128 || addr.empty() || (addr!="relay" && addr.find_first_not_of("0123456789.")!=addr.npos)) return 2;
    auto folder=guard_data_path();
    if (folder.empty()) return 1;
    std::error_code ec;
    std::filesystem::create_directories(folder,ec);
    GUID guid{};wchar_t id[40]{};
    if (ec || FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,id,40)) return 1;
    auto file=folder/(std::wstring(L"Guard-")+id+L".json");
    HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) return 1;
    auto data=out.str();DWORD written{};
    bool ok=WriteFile(h,data.data(),DWORD(data.size()),&written,nullptr) && written==data.size();
    CloseHandle(h);
    int result=ok?companion_command(L"transfer",{L"send",L"--device",std::wstring(device.begin(),device.end()),
        std::wstring(addr.begin(),addr.end()),file.native()}):1;
    if (!DeleteFileW(file.c_str())) {std::cerr<<"Could not remove local report.\n";return 1;}
    return result;
}
