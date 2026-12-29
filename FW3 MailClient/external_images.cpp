#include "external_images.hpp"
#include "mail.hpp"
#include <winsqlite/winsqlite3.h>
#include <objidl.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <memory>
#include <mutex>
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
                        const std::string& htmlDigest) {
    if (!source.empty()) return sha256("source\n"+std::string(account)+'\n'+std::string(source)+'\n'+htmlDigest);
    auto normalized = path;
    if (!normalized.empty()) CharLowerBuffW(normalized.data(),static_cast<DWORD>(normalized.size()));
    return sha256("archive\n"+utf8(normalized)+'\n'+std::to_string(id)+'\n'+htmlDigest);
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

namespace {
bool save_hashed(std::string_view message,std::span<const std::string> urlHashes,
                 std::string_view type,std::string_view bytes) noexcept {
    if (message.empty() || urlHashes.empty() || bytes.empty() || bytes.size()>maxImageBytes) return false;
    try {
        const auto hash = sha256(bytes);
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
            exists.number(2,bytes.size());
            if (!exists.row()) {
                Statement content(db.get(),"INSERT INTO image_data VALUES(?1,?2,?3) ON CONFLICT(hash) DO UPDATE "
                    "SET type=excluded.type,bytes=excluded.bytes");
                content.text(1,hash);
                content.text(2,type);
                content.blob(3,bytes);
                content.row();
            }
        }
        check(sqlite3_exec(db.get(),"COMMIT",nullptr,nullptr,nullptr));
        return true;
    } catch (...) { return false; }
}

std::vector<std::string> hash_urls(std::span<const std::wstring> urls) {
    std::vector<std::string> result;
    result.reserve(urls.size());
    for (const auto& url : urls) result.push_back(sha256(utf8(url)));
    return result;
}

fs::path pending_folder() { return data_directory() / L"ExternalImagesPending"; }
constexpr std::uint32_t maxHeaderBytes = 256*1024;

enum class PendingResult { saved, invalid, retry };

PendingResult save_pending_file(const fs::path& path) {
    const auto length = fs::file_size(path);
    if (length <= sizeof(std::uint32_t)) return PendingResult::invalid;
    std::ifstream file(path,std::ios::binary);
    std::uint32_t headerSize{};
    if (!file.read(reinterpret_cast<char*>(&headerSize),sizeof(headerSize))) return PendingResult::retry;
    if (headerSize > maxHeaderBytes || length <= sizeof(headerSize)+headerSize ||
        length-sizeof(headerSize)-headerSize > maxImageBytes) return PendingResult::invalid;
    std::string header(headerSize,'\0');
    if (!file.read(header.data(),header.size())) return PendingResult::retry;
    std::string_view remaining(header);
    const auto take_line = [&]() -> std::string_view {
        const auto end = remaining.find('\n');
        if (end == remaining.npos) return {};
        const auto line = remaining.substr(0,end);
        remaining.remove_prefix(end+1);
        return line;
    };
    const auto key = take_line(), type = take_line();
    if (key.size() != 64 || !type.starts_with("image/") || type.size() > 80) return PendingResult::invalid;
    std::vector<std::string> hashes;
    while (!remaining.empty()) {
        const auto hash = take_line();
        if (hash.size() != 64) return PendingResult::invalid;
        hashes.emplace_back(hash);
    }
    if (hashes.empty()) return PendingResult::invalid;
    std::string bytes(static_cast<size_t>(length-sizeof(headerSize)-headerSize),'\0');
    if (!file.read(bytes.data(),bytes.size())) return PendingResult::retry;
    return save_hashed(key,hashes,type,bytes) ? PendingResult::saved : PendingResult::retry;
}

std::mutex pendingMutex;
bool drainActive{}, drainRequested{};

void CALLBACK drain_pending(PTP_CALLBACK_INSTANCE,void*) {
    DWORD retryDelay = 1000;
    for (;;) {
        {
            const std::lock_guard lock(pendingMutex);
            drainRequested = false;
        }
        bool retry = false;
        try {
            const auto folder = pending_folder();
            if (fs::exists(folder)) {
                const std::unique_ptr<void,decltype(&CloseHandle)> mutex(
                    CreateMutexW(nullptr,FALSE,L"Local\\FW3.MailClient.ExternalImageSaves"),CloseHandle);
                const auto acquired = mutex ? WaitForSingleObject(mutex.get(),250) : WAIT_FAILED;
                if (acquired == WAIT_OBJECT_0 || acquired == WAIT_ABANDONED) {
                    struct Unlock {
                        HANDLE mutex;
                        ~Unlock() { ReleaseMutex(mutex); }
                    } unlock{mutex.get()};
                    for (const auto& item : fs::directory_iterator(folder)) {
                        if (item.path().extension() != L".ready") continue;
                        if (save_pending_file(item.path()) == PendingResult::retry) { retry = true; break; }
                        fs::remove(item.path());
                    }
                } else retry = true;
            }
        } catch (...) { retry = true; }
        {
            const std::lock_guard lock(pendingMutex);
            if (drainRequested) { retryDelay = 1000; continue; }
            if (!retry) { drainActive = false; return; }
        }
        Sleep(retryDelay);
        retryDelay = std::min<DWORD>(retryDelay*2,30000);
    }
}
}

bool save(std::string_view message,std::span<const std::wstring> urls,std::string_view type,std::string_view bytes) noexcept {
    try { return save_hashed(message,hash_urls(urls),type,bytes); }
    catch (...) { return false; }
}

void resume_saves() noexcept {
    const std::lock_guard lock(pendingMutex);
    drainRequested = true;
    if (!drainActive) drainActive = TrySubmitThreadpoolCallback(drain_pending,nullptr,nullptr) != FALSE;
}

void defer_save(std::string_view message,std::span<const std::wstring> urls,std::string_view type,
                std::string_view prefix,IStream* stream) noexcept {
    try {
        auto header = std::string(message) + '\n' + std::string(type) + '\n';
        for (const auto& hash : hash_urls(urls)) header += hash + '\n';
        if (urls.empty() || header.size() > maxHeaderBytes || prefix.size() > maxImageBytes) return;
        const auto folder = pending_folder();
        fs::create_directories(folder);
        const auto base = folder / wide(random_hex(16));
        const auto temporary = fs::path(base.native()+L".part");
        const auto ready = fs::path(base.native()+L".ready");
        struct RemovePartial {
            const fs::path& path;
            ~RemovePartial() { DeleteFileW(path.c_str()); }
        } cleanup{temporary};
        std::ofstream file(temporary,std::ios::binary|std::ios::trunc);
        const auto headerSize = static_cast<std::uint32_t>(header.size());
        file.write(reinterpret_cast<const char*>(&headerSize),sizeof(headerSize));
        file.write(header.data(),header.size());
        file.write(prefix.empty() ? "" : prefix.data(),prefix.size());
        size_t total = prefix.size();
        std::array<char,32768> buffer;
        while (file && stream) {
            ULONG read{};
            if (FAILED(stream->Read(buffer.data(),static_cast<ULONG>(buffer.size()),&read)) ||
                read > maxImageBytes-total) return;
            if (!read) break;
            file.write(buffer.data(),read);
            total += read;
        }
        file.close();
        if (file && total && MoveFileExW(temporary.c_str(),ready.c_str(),MOVEFILE_WRITE_THROUGH)) resume_saves();
    } catch (...) {}
}
}
