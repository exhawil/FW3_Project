// Invoked by systemd only while serving one request. All mutable state is private.
#include <sys/file.h>
#include <sys/stat.h>
#include <chrono>
struct Lock {
    int fd=open("publish.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);
    Lock(){check(fd>=0 && flock(fd,LOCK_EX)==0);}
    ~Lock(){close(fd);}
};
static bool valid(const string& s) {
    return s.size()==64 && s.find_first_not_of("0123456789abcdef")==s.npos;
}
static string keyed(const string& key,const string& text) {
    unsigned char out[32]; unsigned n{};
    check(key.size()==32 && HMAC(EVP_sha256(),key.data(),32,
        reinterpret_cast<const unsigned char*>(text.data()),text.size(),out,&n) && n==32);
    return string(reinterpret_cast<char*>(out),32);
}
static void replaceFile(const string& path,const string& data) {
    writeFile(path+".tmp",data);
    fs::rename(path+".tmp",path);
}
static string catalog(const string& path) {
    struct stat st{};
    check(stat(path.c_str(),&st)==0);
    if (time(nullptr)-st.st_mtime>=83*86400)
        check(system(("bash ./renew.sh "+path+" >&2").c_str())==0);
    return file(path.c_str());
}
static string pilot() {
    if (!fs::exists("trial")) return "-";
    return file("trial/pilot").substr(0,64);
}
static string state() {
    return !fs::exists("trial")?"idle":fs::exists("trial/failed")?"blocked":"testing";
}
static size_t countFiles(const string& dir) {
    return distance(fs::directory_iterator(dir),fs::directory_iterator{});
}
static int receipt(const string& header,const vector<string>& rows) {
    // Random credential issued locally by the updater. Never return it to the dashboard.
    string op,secret,host,scope,digest,extra;
    istringstream in(header);
    check((in>>op>>secret>>host>>scope>>digest) && !(in>>extra) && valid(secret) &&
          host.size()<=63 && host.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.")==host.npos &&
          (scope=="pc" || scope=="user"));
    const auto id=sha(secret);
    const bool test=pilot()==id && state()=="testing";
    if (op=="fetch") {
        check(rows.empty());
        return respond(200,catalog(test?"trial/catalog.p7m":"public/catalog.p7m"));
    }
    check(op=="report" && valid(digest) && !rows.empty());
    const string path="reports/"+id;
    check(fs::exists(path) || countFiles("reports")<128);
    map<string,string> current;
    istringstream base(file("last-release.txt"));
    string app,ver,h;
    while (base>>app>>ver>>h) current[app]=ver;
    map<string,string> ready;
    bool failed=false;
    string data=host+" "+scope+" "+to_string(time(nullptr))+" "+digest+"\n";
    for (auto& row:rows) {
        istringstream fields(row);
        string status;
        check((fields>>app>>ver>>status) && !(fields>>extra) && current.contains(app) &&
            (app=="FW3Guard")== (scope=="user") && !ready.contains(app));
        if (ver!="-") version(ver);
        check(status=="ok" || status=="waiting" || status=="failed" || status=="restart" || status=="missing" || status=="busy");
        ready[app]=status=="ok"?ver:"-";
        failed|=status=="failed";
        data+=row+"\n";
    }
    replaceFile(path,data);
    if (test && digest==sha(file("trial/catalog.p7m"))) {

        istringstream next(file("trial/list"));
        unsigned changed{};
        while (next>>app>>ver>>h) if (current.at(app)!=ver) {
            if (failed) { writeFile("trial/failed",digest);return respond(200,"blocked"); }
            if (ready[app]!=ver) return respond(200,"waiting");
            ++changed;
        }
        check(changed>0);
        replaceFile("last-release.txt",file("trial/list"));
        chmod("last-release.txt",0644);
        fs::rename("trial/catalog.p7m","public/catalog.p7m");
        fs::remove_all("trial");
        check(system("bash ./announce.sh >&2")==0);
    }
    return respond(200,"ok");
}
static string dashboard() {
    string out=state()+" "+pilot()+"\n";
    for (auto& item:fs::directory_iterator("grants")) {
        string id=item.path().filename();
        if(valid(id)) out+="key "+id+" "+file(item.path().c_str()).substr(32)+"\n";
    }
    for (auto& item:fs::directory_iterator("reports")) {
        string id=item.path().filename();
        if(valid(id)) out+="device "+id+" "+file(item.path().c_str());
    }
    return out;
}
static int manage(const string& op,const string& arg,const string& key,const string& stamp) {
    if(op=="dashboard") return respond(200,dashboard());
    if(op=="cancel") {
        check(pilot()==arg && valid(arg));
        fs::remove_all("trial");
        return respond(200,"cancelled");
    }
    check(valid(arg));
    if(op=="revoke") {
        check(fs::remove("grants/"+arg));
        return respond(200,"revoked");
    }
    check(op=="grant" && countFiles("grants")<64);
    const string child=keyed(key,"grant "+arg+" "+stamp);
    const string id=sha(child);
    replaceFile("grants/"+id,child+arg);
    return respond(200,id);
}
