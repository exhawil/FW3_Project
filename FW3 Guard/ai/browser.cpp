#include "browser.hpp"
#include "youtube_options.hpp"
#include <fstream>
#include "ai_channel.hpp"
#include "weights.hpp"
#include <shlobj.h>
#include <winsqlite/winsqlite3.h>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <random>
#include <sstream>
#include <vector>
#include <memory>
#include <cstring>
#include <stdexcept>
#include <optional>
#include <map>
#include <charconv>

namespace browser {
namespace fs = std::filesystem;
using namespace fw3::guard::detection;
using namespace ai;
fs::path database() {
    PWSTR folder{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &folder)))
        throw std::runtime_error("documents");
    fs::path path(folder);
    CoTaskMemFree(folder);
    path /= L"FW3 Data\\FW3 Guard";
    fs::create_directories(path);
    return path / L"browser-learning.sqlite3";
}
namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("invalid command or database");
}
struct Statement {
    sqlite3_stmt* q{};
    Statement(sqlite3* db, const char* sql) {
        check(sqlite3_prepare_v2(db, sql, -1, &q, nullptr) == SQLITE_OK);
    }
    ~Statement() { sqlite3_finalize(q); }
    Statement(const Statement&) = delete;
    void key(std::string_view id) {
        check(sqlite3_reset(q) == SQLITE_OK);
        check(sqlite3_bind_text(q, 1, id.data(), int(id.size()), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    template<class T> void bind(int col, const T& value) {
        check(sqlite3_bind_blob(q, col, &value, sizeof(value), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    template<class T> void read(int col, T& value) {
        check(sqlite3_column_bytes(q, col) == int(sizeof(value)));
        memcpy(&value, sqlite3_column_blob(q,col), sizeof(value));
    }
    int number(int col) { return sqlite3_column_int(q, col); }
    bool next() {
        int rc = sqlite3_step(q);
        check(rc == SQLITE_DONE || rc == SQLITE_ROW);
        return rc == SQLITE_ROW;
    }
};
struct Db {
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> handle{nullptr, sqlite3_close};
    sqlite3* db{};
    void exec(const char* sql) { check(sqlite3_exec(db,sql,nullptr,nullptr,nullptr) == SQLITE_OK); }
    explicit Db(const fs::path& path) {
        auto rc = sqlite3_open16(path.c_str(), &db);
        handle.reset(db);
        check(rc == SQLITE_OK);
        sqlite3_busy_timeout(db, 1500);
        exec("PRAGMA trusted_schema=OFF; PRAGMA secure_delete=ON;"
             "CREATE TABLE IF NOT EXISTS labels(id TEXT PRIMARY KEY, features BLOB NOT NULL, label INTEGER NOT NULL);"
             "CREATE TABLE IF NOT EXISTS state(id INTEGER PRIMARY KEY, pending INTEGER DEFAULT 0, version INTEGER DEFAULT 0,"
             "weights BLOB, last TEXT DEFAULT 'new');");
        Statement row(db,"SELECT 1 FROM state WHERE id=1");
        if (!row.next()) exec("INSERT OR IGNORE INTO state(id) VALUES(1)");
    }
};
using Packed = std::array<unsigned char,32>;
struct Example { Packed data{}; int label{}; };
Features unpack(const Packed& f) {
    Features result{};
    for (size_t i=0; i<f.size(); ++i) result[i] = f[i]/255.f;
    return result;
}
Model baseline() {
    auto m = trained;
    // These slots encode layout rather than the legacy URL and alt-text flags.
    for (int i : {17,18,19,20,21,22,23,26,27,28,29,30,31})
        std::fill_n(m.hidden.begin()+i*16,16,0.f);
    return m;
}
Model model(Db& db) {
    Statement q(db.db, "SELECT weights FROM state WHERE id=1 AND weights IS NOT NULL");
    auto m = baseline();
    if (q.next()) q.read(0,m);
    return m;
}
std::string status(Db& db) {
    Statement q(db.db,"SELECT pending,version,weights IS NOT NULL,last,(SELECT count(*) FROM labels),"
                      "(SELECT count(*) FROM labels WHERE label=1) FROM state WHERE id=1");
    check(q.next());
    std::ostringstream out;
    out << R"({"ok":true,"pending":)" << q.number(0) << R"(,"version":)" << q.number(1)
        << R"(,"personal":)" << q.number(2) << R"(,"total":)" << q.number(4)
        << R"(,"ads":)" << q.number(5) << R"(,"last":")";
    std::string_view last(reinterpret_cast<const char*>(sqlite3_column_text(q.q,3)));
    check(last.size()<32 && last.find_first_not_of("abcdefghijklmnopqrstuvwxyz_")==last.npos);
    out << last << "\"}";
    return out.str();
}
bool hex(std::string_view s) {
    return s.size()==64 && s.find_first_not_of("0123456789abcdef")==s.npos;
}
struct Item { std::string_view id; Packed data; };
Item parse(std::string_view raw) {
    check(raw.size()==129 && raw[64]==':' && hex(raw.substr(0,64)) && hex(raw.substr(65)));
    Item result{raw.substr(0,64)};
    auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    for (int i=0;i<32;++i)
        result.data[i]=static_cast<unsigned char>(digit(raw[65+2*i])*16+digit(raw[66+2*i]));
    return result;
}
void invalidate(Db& db) {
    db.exec("UPDATE state SET weights=NULL,version=version+1,pending=(SELECT count(*) FROM labels),last='changed' WHERE id=1");
}
std::string labels(Db& db, std::string_view arg) {
    int page{};
    auto rc=std::from_chars(arg.data(),arg.data()+arg.size(),page);
    check(rc.ec==std::errc{} && rc.ptr==arg.data()+arg.size() && page>=0 && page<2500);
    db.exec("BEGIN");
    auto result=status(db);
    result.pop_back();
    std::ostringstream out;
    out<<result<<R"(,"items":[)";
    Statement q(db.db,"SELECT id,label,features FROM labels ORDER BY rowid DESC LIMIT 8 OFFSET ?");
    check(sqlite3_bind_int(q.q,1,page*8)==SQLITE_OK);
    bool first=true;
    while(q.next()) {
        check(sqlite3_column_bytes(q.q,0)==64);
        std::string_view id(reinterpret_cast<const char*>(sqlite3_column_text(q.q,0)),64);
        check(hex(id));
        Packed x;
        q.read(2,x);
        if (!first) out<<',';
        first=false;
        out<<R"({"id":")"<<id<<R"(","label":)"<<q.number(1)
           <<R"(,"kind":)"<<(x[17]?1:x[18]?2:x[19]?3:x[31]?4:0)
           <<R"(,"w":)"<<int(x[2])<<R"(,"h":)"<<int(x[3])<<'}';
    }
    db.exec("COMMIT");
    return out.str()+"]}";
}
void update(Db& db, std::string_view action, const Item& item) {
    db.exec("BEGIN IMMEDIATE");
    bool existed=false;
    {
        Statement q(db.db,"SELECT label FROM labels WHERE id=?");
        q.key(item.id);
        existed=q.next();
        if (existed && action!="reset" && q.number(0)==(action=="ad"?1:2)) {
            db.exec("COMMIT");
            return;
        }
    }
    if (action=="reset") {
        Statement del(db.db,"DELETE FROM labels WHERE id=?");
        del.key(item.id);
        del.next();
    } else {
        if (!existed) {
            Statement count(db.db,"SELECT count(*) FROM labels");
            check(count.next() && count.number(0)<20000);
        }
        Statement up(db.db,"INSERT OR REPLACE INTO labels VALUES(?,?,?)");
        up.key(item.id);
        up.bind(2,item.data);
        sqlite3_bind_int(up.q,3,action=="ad"?1:2);
        up.next();
    }
    // Never keep a model trained on a deleted or corrected label.
    if (existed) invalidate(db);
    else if (action!="reset") db.exec("UPDATE state SET pending=pending+1,last='changed' WHERE id=1");
    db.exec("COMMIT");
}
Scores run(const Model& m, const Batch& input, unsigned count = 16) {
    static std::optional<Model> loaded;
    if (!loaded || memcmp(&*loaded,&m,sizeof(m))) {
        release_npu();
        loaded=m;
    }
    const auto scores=infer(m,input,count);
    for (float p:scores) check(std::isfinite(p) && p>=0 && p<=1);
    return scores;
}
std::string scan(Db& db, std::string_view raw) {
    std::ostringstream out;
    Statement query(db.db,"SELECT label FROM labels WHERE id=?");
    db.exec("BEGIN");
    const auto m=model(db);
    Statement state(db.db,"SELECT weights IS NOT NULL FROM state WHERE id=1");
    check(state.next());
    out << R"({"ok":true,"personal":)" << state.number(0) << R"(,"scores":[)";
    int total=0;
    while (!raw.empty()) {
        Batch batch{};
        int labels[16]{};
        int count=0;
        while (!raw.empty() && count<16) {
            check(total+count<128);
            const auto sep=raw.find(' ');
            auto item=parse(raw.substr(0,sep));
            raw=sep==raw.npos?std::string_view{}:raw.substr(sep+1);
            batch[count]=unpack(item.data);
            query.key(item.id);
            if (query.next()) labels[count]=query.number(0);
            ++count;
        }
        auto scores=run(m,batch,count);
        for (int i=0;i<count;++i) {
            if (total++) out << ',';
            out << '[' << int(scores[i]*1000) << ',' << labels[i] << ']';
        }
    }
    check(total>0);
    db.exec("COMMIT");
    out << "]}";
    return out.str();
}
// Assign identical vectors to one partition even if the same banner has many URLs.
bool holdout(const Packed& data) {
    uint32_t hash=2166136261u;
    for(auto b:data) hash=(hash^b)*16777619u;
    return hash%5==0;
}
Model fit(std::vector<Example>& rows) {
    auto m=baseline();
    std::mt19937 rng(265);
    const int ads=int(std::count_if(rows.begin(),rows.end(),[](auto& r){return r.label==1;}));
    for (int epoch=0;epoch<24;++epoch) {
        std::shuffle(rows.begin(),rows.end(),rng);
        for (auto& row:rows) {
            Scores h{};
            auto x=unpack(row.data);
            const bool ad=row.label==1;
            float weight=std::min(3.f,float(rows.size())/(2.f*(ad?ads:int(rows.size())-ads)));
            const float delta=(predict(m,x,h)-(ad?1.f:0.f))*(.018f/(1+epoch*.08f))*weight;
            for (int j=0;j<16;++j) if (h[j]>0) {
                float d=delta*m.output[j];
                m.bias[j]-=d;
                m.output[j]-=delta*h[j];
                for (int i=0;i<32;++i) m.hidden[i*16+j]-=d*x[i];
            }
            m.offset-=delta;
        }
    }
    return m;
}
struct Metrics { int hits{}, errors{}; double loss{}; };
Metrics evaluate(const std::vector<Example>& rows, const Model& m) {
    Metrics stats;
    for (size_t base=0;base<rows.size();base+=16) {
        Batch batch{};
        size_t n=std::min<size_t>(16,rows.size()-base);
        for (size_t i=0;i<n;++i) batch[i]=unpack(rows[base+i].data);
        const auto p=run(m,batch);
        for (size_t i=0;i<n;++i) {
            const bool ad=rows[base+i].label==1;
            Scores hidden{};
            check(std::abs(p[i]-predict(m,batch[i],hidden))<.025f);
            if (p[i]>=.95f) ++(ad?stats.hits:stats.errors);
            stats.loss+=(p[i]-ad)*(p[i]-ad);
        }
    }
    return stats;
}
std::string train(Db& db) {
    int pending{},version{};
    std::vector<Example> training,validation;
    int counts[2][2]{};
    db.exec("BEGIN");
    {
        Statement state(db.db,"SELECT pending,version FROM state WHERE id=1");
        check(state.next());
        pending=state.number(0); version=state.number(1);
        Statement q(db.db,"SELECT features,label FROM labels ORDER BY id");
        std::map<Packed,int> unique;
        while(q.next()) {
            Packed x;
            q.read(0,x);
            int label=q.number(1);
            check(label==1 || label==2);
            auto [it,added]=unique.emplace(x,label);
            if(!added && it->second!=label) it->second=0;
        }
        for(auto& [x,label]:unique) if(label) {
            bool test=holdout(x);
            (test?validation:training).push_back({x,label});
            ++counts[test][label-1];
        }
    }
    auto prior=model(db);
    db.exec("COMMIT");
    if (training.size()+validation.size()<100 || std::min(counts[0][0],counts[0][1])<20 ||
        std::min(counts[1][0],counts[1][1])<8) {
        db.exec("UPDATE state SET last='more_data' WHERE id=1");
        return status(db);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    auto candidate=fit(training);
    auto before=evaluate(validation,prior);
    auto after=evaluate(validation,candidate);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    const bool better=after.hits>before.hits && after.errors<=before.errors && !after.errors && after.loss<before.loss;
    // Compare and swap so a correction during fitting cannot revive stale labels.
    Statement save(db.db,better?
        "UPDATE state SET weights=?3,pending=0,last='accepted',version=version+1 WHERE id=1 AND version=?1 AND pending=?2":
        "UPDATE state SET pending=0,last='retained' WHERE id=1 AND version=?1 AND pending=?2");
    sqlite3_bind_int(save.q,1,version);
    sqlite3_bind_int(save.q,2,pending);
    if (better) save.bind(3,candidate);
    save.next();
    check(sqlite3_changes(db.db)==1);
    return status(db);
}
bool idle() {
    LASTINPUTINFO info{sizeof(info)};
    if (!GetLastInputInfo(&info) || GetTickCount()-info.dwTime<120000) return false;
    auto sample=[](){
        FILETIME i,k,u;
        check(GetSystemTimes(&i,&k,&u));
        auto value=[](FILETIME f){return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;};
        return std::pair{value(i),value(k)+value(u)};
    };
    auto a=sample();
    Sleep(300);
    auto b=sample();
    return b.first-a.first>(b.second-a.second)*.65;
}
bool active() {
    Link link;
    if (!link.data) return false;
    Lock lock(link.mutex,100);
    return lock && link.data->status==Status::ready && alive(link.data->parent) && alive(link.data->worker);
}
} // namespace

std::string dispatch(const fs::path& path, std::string_view cmd) {
    Db db(path);
    const auto pos=cmd.find(' ');
    auto action=cmd.substr(0,pos);
    auto args=pos==cmd.npos?std::string_view{}:cmd.substr(pos+1);
    if (action=="scan") return scan(db,args);
    if (action=="labels" && !args.empty()) return labels(db,args);
    if (action=="forget" && hex(args)) update(db,"reset",Item{args,{}});
    else if (cmd=="clear-labels confirm") {
        db.exec("BEGIN IMMEDIATE; DELETE FROM labels");
        invalidate(db);
        db.exec("UPDATE state SET last='new' WHERE id=1; COMMIT");
    }
    else if (action=="ad" || action=="normal" || action=="reset") update(db,action,parse(args));
    else if (cmd=="train") return train(db);
    else if (cmd=="idle") {
        Statement s(db.db,"SELECT pending FROM state WHERE id=1");
        if (s.next() && s.number(0)>=100 && idle()) {
            sqlite3_reset(s.q);
            return train(db);
        }
    } else check(cmd=="status");
    return status(db);
}

// Return only built-in selectors and switches, even when AI analysis is off.
std::string youtube_style() {
    fw3::guard::YouTubeOptions options;
    auto path=database().parent_path()/L"network.txt";
    std::error_code ec;
    if (fs::file_size(path,ec)<=224*1024 && !ec) {
        std::ifstream input(path);
        std::string line;
        if (std::getline(input,line) && line=="FW3 Guard network 1") {
            while (std::getline(input,line)) {
                const auto i=line.find('=');
                if (i!=line.npos) options.parse(std::string_view(line).substr(0,i),std::string_view(line).substr(i+1));
            }
        }
    }
    std::ostringstream out;
    out << R"({"ok":true,"ads":)" << (options.ads?"true":"false")
        << R"(,"shorts":")" << (options.hideShorts?fw3::guard::shortsSelectors:std::string_view{}) << R"("})";
    return out.str();
}

int host() {
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
    uint32_t n{};
    while (std::cin.read(reinterpret_cast<char*>(&n),sizeof(n))) {
        if (n<3 || n>18000) return 2;
        std::string request(n,' ');
        if (!std::cin.read(request.data(),n) || request.front()!='"' || request.back()!='"') return 2;
        std::string result;
        try {
            const auto cmd=std::string_view(request).substr(1,n-2);
            const bool manage=cmd.starts_with("labels ") || cmd.starts_with("forget ") || cmd=="clear-labels confirm";
            result=cmd=="youtube-style"?youtube_style():(manage || active())?dispatch(database(),cmd):R"({"ok":false,"error":"inactive"})";
        } catch (...) {
            result=R"({"ok":false,"error":"failed"})";
        }
        n=uint32_t(result.size());
        std::cout.write(reinterpret_cast<const char*>(&n),sizeof(n)).write(result.data(),n).flush();
    }
    return 0;
}
} // namespace browser
