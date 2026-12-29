// One nginx request per systemd socket activation. Only a signed manifest can stage files.
#include <openssl/crypto.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <array>
#include <charconv>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs=std::filesystem;
using namespace std;
static void check(bool ok) { if (!ok) throw runtime_error("invalid request"); }
static string hex(const unsigned char* bytes) {
    string result;
    for (int i=0;i<32;i++) {
        constexpr char digits[]="0123456789abcdef";
        result+=digits[bytes[i]>>4];
        result+=digits[bytes[i]&15];
    }
    return result;
}
static string sha(const string& data) {
    unsigned char out[32];
    SHA256(reinterpret_cast<const unsigned char*>(data.data()),data.size(),out);
    return hex(out);
}
static string file(const char* path) {
    ifstream in(path,ios::binary);
    check(in.good());
    return string(istreambuf_iterator<char>(in),{});
}
static string line(size_t limit) {
    string s; char c;
    while (cin.get(c)) {
        if (c=='\n') return s;
        check(s.size()<limit);
        s+=c;
    }
    throw runtime_error("truncated request");
}
static int respond(int code,string text) {
    cout<<"HTTP/1.1 "<<code<<(code==200?" OK":" Error")<<"\r\nConnection: close\r\nContent-Length: "
        <<text.size()<<"\r\n\r\n"<<text<<flush;
    return 0;
}
struct Stage {
    char path[64]=".upload.XXXXXXXX";
    Stage() {check(mkdtemp(path)!=nullptr);}
    ~Stage() {error_code ec; fs::remove_all(path,ec);}
};
static void writeFile(const fs::path& path, const string& bytes) {
    ofstream out(path,ios::binary);
    out.exceptions(ios::badbit|ios::failbit);
    out.write(bytes.data(),bytes.size());
    out.close();
}
static array<int,3> version(const string& text) {
    array<int,3> v{};
    istringstream in(text);
    char a,b;
    check((in>>v[0]>>a>>v[1]>>b>>v[2]) && in.eof() && a=='.' && b=='.' &&
          v[0]>=0 && v[0]<=255 && v[1]>=0 && v[1]<=255 && v[2]>=0 && v[2]<=65535 &&
          to_string(v[0])+"."+to_string(v[1])+"."+to_string(v[2])==text);
    return v;
}
#include "control.inc"
int main() try {
    auto request=line(256);
    bool readCatalog=request.starts_with("GET /catalog.p7m HTTP/1.");
    check(readCatalog || request.starts_with("POST /publish HTTP/1."));
    size_t length=0;
    for (int i=0;;++i) {
        check(i<32);
        auto s=line(512);
        if (s=="\r") break;
        if (s.starts_with("Content-Length: ")) {
            check(!length);
            length=stoul(s.substr(16));
        }
    }
    if(readCatalog) { Lock lock;return respond(200,catalog("public/catalog.p7m")); }
    check(length>0 && length<=140004096);
    auto signature=line(64);
    auto header=line(384);
    string manifest=header+"\n";
    vector<string> rows;
    for (;;) {
        auto row=line(160);
        manifest+=row+"\n";
        if (row.empty()) break;
        check(rows.size()<14);
        rows.push_back(row);
    }
    size_t used=signature.size()+1+manifest.size();
    string old,target;
    {
        Lock lock;
        if(signature=="observer") {check(used==length);return receipt(header,rows);}
        string tag,catalog,caller,op,stamp,extra;
        istringstream input(header);
        check((input>>tag>>catalog>>stamp>>caller>>op>>target) && tag=="FW3P2" && valid(caller) && !(input>>extra));
        auto key=file("keys/admin.key");
        const bool admin=sha(key)==caller;
        if(!admin) {
            if(!fs::exists("grants/"+caller)) return respond(403,"denied");
            key=file(("grants/"+caller).c_str()).substr(0,32);
        }
        auto mac=keyed(key,manifest);
        if(signature.size()!=64 || CRYPTO_memcmp(signature.data(),hex(reinterpret_cast<unsigned char*>(mac.data())).data(),64))
            return respond(403,"denied");
        const auto issued=stoll(stamp)/10000000;
        auto now=time(nullptr);
        if(issued<now-300 || issued>now+300 || catalog!=sha(file("public/catalog.p7m"))) return respond(409,"stale");
        if(rows.empty()) {
            check(length==used);
            if(op=="check") return respond(200,admin?"admin":"publisher");
            if(!admin) return respond(403,"denied");
            if(op!="dashboard") {
                check(!fs::exists("last-action") || stoll(stamp)>stoll(file("last-action")));
                replaceFile("last-action",stamp);
            }
            return manage(op,target,key,stamp);
        }
        check(op=="publish");
        if(fs::exists("trial")) return respond(409,"pending");
        if(target!="-") {
            check(admin && valid(target));
            auto report=file(("reports/"+target).c_str());
            for(auto& row:rows) {
                auto id=row.substr(0,row.find(' '));
                auto pos=report.find("\n"+id+" ");
                check(pos!=report.npos && report[pos+id.size()+2]!='-');
            }
        }
        old=file("last-release.txt");
    }
    Stage stage;
    istringstream inventory(old);
    map<string,pair<string,string>> entries;
    vector<string> order;
    string id,ver,digest,extra;
    while (inventory>>id>>ver>>digest) {entries[id]={ver,digest};order.push_back(id);}
    check(entries.size()==14 && order.size()==14);
    for (const auto& row:rows) {
        istringstream fields(row);
        size_t bytes{};
        check((fields>>id>>ver>>bytes>>digest) && !(fields>>extra) && entries.contains(id) &&
              bytes && bytes<=10000000 && used+bytes<=length && version(ver)>version(entries.at(id).first));
        string data(bytes,'\0');
        check(bool(cin.read(data.data(),bytes)) && sha(data)==digest);
        auto dest=fs::path(stage.path)/(id+"-Setup.msi");
        check(!fs::exists(dest));
        writeFile(dest,data);
        used+=bytes;
        entries[id]={ver,digest};
    }
    check(length==used);
    string list;
    for (const auto& app:order) list+=app+" "+entries[app].first+" "+entries[app].second+"\n";
    writeFile(fs::path(stage.path)/"release.txt",list);
    auto child=fork();
    check(child>=0);
    if (!child) {
        if (dup2(STDERR_FILENO,STDOUT_FILENO)<0) _exit(1);
        close(STDIN_FILENO);
        if (open("/dev/null",O_RDONLY)!=0) _exit(1);
        execl("/bin/bash","bash","./publish.sh",stage.path,sha(list).c_str(),sha(old).c_str(),target=="-"?nullptr:target.c_str(),nullptr);
        _exit(1);
    }
    int status{};
    if (waitpid(child,&status,0)!=child || !WIFEXITED(status) || WEXITSTATUS(status))
        return respond(409,"publish failed");
    return respond(200,target=="-"?"published":"testing");
} catch (...) {return respond(400,"invalid");}
