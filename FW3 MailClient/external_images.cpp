#include "external_images.hpp"
#include "mail.hpp"
#include <winsqlite/winsqlite3.h>
#include <memory>
#include <stdexcept>
#include <vector>

namespace mail::external_images {
namespace {
using Database = std::unique_ptr<sqlite3,decltype(&sqlite3_close)>;

void check(int status) {
    if (status != SQLITE_OK && status != SQLITE_DONE && status != SQLITE_ROW)
        throw std::runtime_error("External image database operation failed");
}

Database open(bool writable) {
    const auto path = data_directory() / L"ExternalImages.sqlite";
    if (writable) fs::create_directories(path.parent_path());
    sqlite3* raw{};
    const auto mode = writable ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
    const int status = sqlite3_open_v2(utf8(path.native()).c_str(),&raw,mode | SQLITE_OPEN_FULLMUTEX,nullptr);
    Database db(raw,sqlite3_close);
    check(status);
    check(sqlite3_busy_timeout(db.get(),writable ? 500 : 75));
    if (writable)
        check(sqlite3_exec(db.get(),R"sql(
            PRAGMA journal_mode=WAL;
            PRAGMA synchronous=FULL;
            CREATE TABLE IF NOT EXISTS approved(message TEXT PRIMARY KEY) WITHOUT ROWID;
            CREATE TABLE IF NOT EXISTS blocked(message TEXT PRIMARY KEY) WITHOUT ROWID;
            CREATE TABLE IF NOT EXISTS image_data(hash TEXT PRIMARY KEY,type TEXT NOT NULL,bytes BLOB NOT NULL) WITHOUT ROWID;
            CREATE TABLE IF NOT EXISTS message_image(
                message TEXT NOT NULL,url TEXT NOT NULL,hash TEXT NOT NULL,
                PRIMARY KEY(message,url)) WITHOUT ROWID;
        )sql",nullptr,nullptr,nullptr));
    return db;
}

class Statement {
public:
    Statement(sqlite3* db,const char* sql) : statement_(nullptr,sqlite3_finalize) {
        sqlite3_stmt* raw{};
        check(sqlite3_prepare_v2(db,sql,-1,&raw,nullptr));
        statement_.reset(raw);
    }
    void text(int index,std::string_view value) {
        check(sqlite3_bind_text(statement_.get(),index,value.data(),static_cast<int>(value.size()),SQLITE_TRANSIENT));
    }
    void blob(int index,std::string_view value) {
        check(sqlite3_bind_blob(statement_.get(),index,value.data(),static_cast<int>(value.size()),SQLITE_STATIC));
    }
    void number(int index,sqlite3_int64 value) { check(sqlite3_bind_int64(statement_.get(),index,value)); }
    bool row() {
        const auto status = sqlite3_step(statement_.get());
        check(status);
        return status == SQLITE_ROW;
    }
    std::string data(int column,bool blob) {
        const auto value = blob ? sqlite3_column_blob(statement_.get(),column) : sqlite3_column_text(statement_.get(),column);
        const auto bytes = sqlite3_column_bytes(statement_.get(),column);
        return value && bytes ? std::string(static_cast<const char*>(value),bytes) : std::string{};
    }
    void reset() { check(sqlite3_reset(statement_.get())); }
private:
    std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> statement_;
};
}

std::string message_key(const std::wstring& path,long long id,std::string_view account,std::string_view source,
                        std::string_view html) {
    if (!source.empty()) return sha256("source\n"+std::string(account)+'\n'+std::string(source)+'\n'+sha256(html));
    auto normalized = path;
    if (!normalized.empty()) CharLowerBuffW(normalized.data(),static_cast<DWORD>(normalized.size()));
    return sha256("archive\n"+utf8(normalized)+'\n'+std::to_string(id)+'\n'+sha256(html));
}

Permission permission(std::string_view message) noexcept {
    if (message.empty()) return Permission::inherit;
    try {
        std::error_code error;
        if (!fs::exists(data_directory()/L"ExternalImages.sqlite",error))
            return error ? Permission::block : Permission::inherit;
        const auto db = open(false);
        check(sqlite3_exec(db.get(),"BEGIN",nullptr,nullptr,nullptr));
        Statement schema(db.get(),"SELECT 1 FROM sqlite_master WHERE type='table' AND name='blocked'");
        if (schema.row()) {
            Statement query(db.get(),"SELECT 1 FROM blocked WHERE message=?1");
            query.text(1,message);
            if (query.row()) return Permission::block;
        }
        Statement query(db.get(),"SELECT 1 FROM approved WHERE message=?1");
        query.text(1,message);
        return query.row() ? Permission::allow : Permission::inherit;
    } catch (...) { return Permission::block; }
}

bool set_permission(std::string_view message,Permission value) noexcept {
    if (message.empty()) return false;
    try {
        const auto db = open(true);
        check(sqlite3_exec(db.get(),"BEGIN IMMEDIATE",nullptr,nullptr,nullptr));
        Statement approved(db.get(),value == Permission::allow ? "INSERT OR IGNORE INTO approved VALUES(?1)" :
            "DELETE FROM approved WHERE message=?1");
        Statement blocked(db.get(),value == Permission::block ? "INSERT OR IGNORE INTO blocked VALUES(?1)" :
            "DELETE FROM blocked WHERE message=?1");
        approved.text(1,message); approved.row();
        blocked.text(1,message); blocked.row();
        check(sqlite3_exec(db.get(),"COMMIT",nullptr,nullptr,nullptr));
        return true;
    } catch (...) { return false; }
}

std::optional<HtmlImage> load(std::string_view message,std::wstring_view url) noexcept {
    if (message.empty()) return {};
    try {
        const auto db = open(false);
        Statement query(db.get(),"SELECT d.type,d.bytes FROM message_image i JOIN image_data d USING(hash) "
            "WHERE i.message=?1 AND i.url=?2 AND length(d.bytes) BETWEEN 1 AND ?3");
        query.text(1,message);
        query.text(2,sha256(utf8(url)));
        query.number(3,maxImageBytes);
        if (query.row()) return HtmlImage{query.data(0,false),query.data(1,true)};
    } catch (...) {}
    return {};
}

void save(std::string_view message,std::span<const std::wstring> urls,const HtmlImage& image) noexcept {
    if (message.empty() || urls.empty() || image.bytes.empty() || image.bytes.size()>maxImageBytes) return;
    try {
        const auto hash = sha256(image.bytes);
        std::vector<std::string> urlHashes;
        urlHashes.reserve(urls.size());
        for (const auto& url : urls) urlHashes.push_back(sha256(utf8(url)));
        const auto db = open(true);
        check(sqlite3_exec(db.get(),"BEGIN IMMEDIATE",nullptr,nullptr,nullptr));
        // Keep the first usable saved image for a URL. Repair links whose
        // payload is missing or unreadable so a new download can persist.
        Statement link(db.get(),"INSERT INTO message_image VALUES(?1,?2,?3) ON CONFLICT(message,url) DO UPDATE "
            "SET hash=excluded.hash WHERE NOT EXISTS(SELECT 1 FROM image_data "
            "WHERE hash=message_image.hash AND length(bytes) BETWEEN 1 AND ?4)");
        link.number(4,maxImageBytes);
        bool changed = false;
        for (const auto& url : urlHashes) {
            link.text(1,message);
            link.text(2,url);
            link.text(3,hash);
            link.row();
            changed |= sqlite3_changes(db.get()) != 0;
            link.reset();
        }
        if (changed) {
            Statement exists(db.get(),"SELECT 1 FROM image_data WHERE hash=?1 AND length(bytes)=?2");
            exists.text(1,hash);
            exists.number(2,image.bytes.size());
            if (!exists.row()) {
                Statement content(db.get(),"INSERT INTO image_data VALUES(?1,?2,?3) ON CONFLICT(hash) DO UPDATE "
                    "SET type=excluded.type,bytes=excluded.bytes");
                content.text(1,hash);
                content.text(2,image.type);
                content.blob(3,image.bytes);
                content.row();
            }
        }
        check(sqlite3_exec(db.get(),"COMMIT",nullptr,nullptr,nullptr));
    } catch (...) {}
}
}
