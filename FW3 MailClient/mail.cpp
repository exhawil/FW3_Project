#include "mail.hpp"
#include "Fw3Data.hpp"
#include "Fw3MailDate.hpp"
#include "Fw3MailContacts.hpp"
#include "mail_quote_headers.hpp"
#include <bcrypt.h>
#include <compressapi.h>
#include <wincrypt.h>
#include <winsqlite/winsqlite3.h>
#include <array>
#include <algorithm>
#include <cwctype>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace mail {
namespace {
constexpr int applicationId = 0x4657334d;
constexpr int legacySchemaVersion = 1;
constexpr int schemaVersion = 2;

bool supported_schema(Id version) {
    return version == legacySchemaVersion || version == schemaVersion;
}

struct MailCompression {
    COMPRESSOR_HANDLE compressor{};
    DECOMPRESSOR_HANDLE decompressor{};
    ~MailCompression() {
        if (compressor) CloseCompressor(compressor);
        if (decompressor) CloseDecompressor(decompressor);
    }
};
thread_local MailCompression compression;

std::string pack_mail(std::string_view raw) {
    constexpr size_t minimumBytes = 4096;
    if (raw.size() < minimumBytes || raw.size() > maxMessageBytes) return {};
    if (!compression.compressor &&
        !CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&compression.compressor))
        throw std::runtime_error("Could not initialize mailbox compression");
    std::string packed(raw.size() - raw.size() / 50,'\0');
    SIZE_T written{};
    if (!Compress(compression.compressor,raw.data(),raw.size(),packed.data(),packed.size(),&written)) {
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) return {};
        throw std::runtime_error("Could not compress the mail message");
    }
    packed.resize(written);
    return packed;
}

std::string unpack_mail(std::string_view bytes, Id size) {
    if (!size) return std::string(bytes);
    if (size < 0 || size > static_cast<Id>(maxMessageBytes) || bytes.empty() ||
        (!compression.decompressor &&
         !CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&compression.decompressor)))
        throw std::runtime_error("Invalid compressed mail message");
    std::string raw(static_cast<size_t>(size),'\0');
    SIZE_T written{};
    if (!Decompress(compression.decompressor,bytes.data(),bytes.size(),raw.data(),raw.size(),&written) ||
        written != raw.size())
        throw std::runtime_error("Could not decompress the mail message");
    return raw;
}

void check(sqlite3* db, int result) {
    if (result != SQLITE_OK && result != SQLITE_ROW && result != SQLITE_DONE)
        throw std::runtime_error(db ? sqlite3_errmsg(db) : sqlite3_errstr(result));
}

class Query {
public:
    Query(sqlite3* db, const char* sql) : db_(db) {
        check(db_, sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr));
    }
    ~Query() { sqlite3_finalize(stmt_); }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    void text(int pos, std::string_view value) {
        check(db_, sqlite3_bind_text64(stmt_, pos, value.empty() ? "" : value.data(),
                                      value.size(), SQLITE_TRANSIENT, SQLITE_UTF8));
    }
    void blob(int pos, std::string_view value) {
        check(db_, sqlite3_bind_blob64(stmt_, pos, value.empty() ? "" : value.data(), value.size(), SQLITE_TRANSIENT));
    }
    void number(int pos, Id value) { check(db_, sqlite3_bind_int64(stmt_, pos, value)); }
    void reset() { check(db_,sqlite3_reset(stmt_)); }
    bool next() {
        const int result = sqlite3_step(stmt_);
        check(db_, result);
        return result == SQLITE_ROW;
    }
    Id number(int col) const { return sqlite3_column_int64(stmt_, col); }
    std::string text(int col) const {
        const auto* ptr = sqlite3_column_text(stmt_, col);
        return ptr ? std::string(reinterpret_cast<const char*>(ptr), sqlite3_column_bytes(stmt_, col)) : std::string{};
    }
    std::string blob(int col) const {
        return std::string(blob_view(col));
    }
    std::string_view blob_view(int col) const {
        const auto* ptr = sqlite3_column_blob(stmt_, col);
        return ptr ? std::string_view(static_cast<const char*>(ptr), sqlite3_column_bytes(stmt_, col)) : std::string_view{};
    }
private:
    sqlite3* db_;
    sqlite3_stmt* stmt_{};
};

auto open_archive_db(const fs::path& path, int flags) {
    sqlite3* db{};
    const int result = sqlite3_open_v2(utf8(path.wstring()).c_str(),&db,flags,nullptr);
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> connection(db,sqlite3_close);
    check(db,result);
    check(db,sqlite3_busy_timeout(db,5000));
    check(db,sqlite3_db_config(db,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr));
    return connection;
}

Id archive_schema(sqlite3* db) {
    Query app(db,"PRAGMA application_id");
    Query version(db,"PRAGMA user_version");
    if (!app.next() || app.number(0) != applicationId || !version.next() || !supported_schema(version.number(0)))
        throw std::runtime_error("Unsupported FW3 Mail archive");
    return version.number(0);
}

void bind_mail_content(Query& out, std::string_view raw, bool packedSchema) {
    const auto packed = packedSchema ? pack_mail(raw) : std::string{};
    out.blob(2,packed.empty() ? raw : std::string_view(packed));
    if (packedSchema) out.number(3,packed.empty() ? 0 : static_cast<Id>(raw.size()));
}

class Savepoint {
public:
    explicit Savepoint(sqlite3* db) : db_(db) { check(db_, sqlite3_exec(db_, "SAVEPOINT mail_change", nullptr, nullptr, nullptr)); }
    ~Savepoint() {
        if (active_) sqlite3_exec(db_, "ROLLBACK TO mail_change; RELEASE mail_change", nullptr, nullptr, nullptr);
    }
    void commit() {
        check(db_, sqlite3_exec(db_, "RELEASE mail_change", nullptr, nullptr, nullptr));
        active_ = false;
    }
private:
    sqlite3* db_;
    bool active_ = true;
};

Row read_row(const Query& q) {
    auto addresses = q.text(9);
    const auto last = addresses.find_last_not_of(" \t");
    addresses.resize(last == addresses.npos ? 0 : last + 1);
    const auto first = addresses.find_first_not_of(" \t");
    if (first != addresses.npos && first) addresses.erase(0, first);
    return {q.number(0), repair_korean(q.text(1)), repair_korean(q.text(2)), q.text(3), q.text(4), q.text(5), q.text(6),
            q.number(7) != 0, q.number(8) != 0, repair_korean(addresses)};
}

std::string indexed_recipients(const Message& message) {
    if (message.to.empty() && message.cc.empty()) return message.bcc;
    if (message.cc.empty()) return message.to;
    return message.to.empty() ? message.cc : message.to + ", " + message.cc;
}

std::string hex(const unsigned char* bytes, size_t length) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(length * 2);
    for (size_t i = 0; i < length; ++i) {
        out += digits[bytes[i] >> 4];
        out += digits[bytes[i] & 15];
    }
    return out;
}

std::string date_key(std::string_view date) {
    const auto result = fw3::maildate::at_offset(fw3::maildate::parse(date),0);
    if (!result.wYear) return {};
    char out[32]{};
    sprintf_s(out, "%04u%02u%02u%02u%02u%02u", result.wYear, result.wMonth, result.wDay,
              result.wHour, result.wMinute, result.wSecond);
    return out;
}
}

std::string utf8(std::wstring_view value) {
    if (value.empty()) return {};
    const int length = static_cast<int>(value.size());
    const int count = WideCharToMultiByte(CP_UTF8, 0, value.data(), length, nullptr, 0, nullptr, nullptr);
    if (!count) throw std::runtime_error("Could not encode UTF-8");
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), length, result.data(), count, nullptr, nullptr);
    return result;
}
std::wstring wide(std::string_view value) {
    if (value.empty()) return {};
    const int length = static_cast<int>(value.size());
    const int count = MultiByteToWideChar(CP_UTF8, 0, value.data(), length, nullptr, 0);
    if (!count) throw std::runtime_error("Could not decode UTF-8");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), length, result.data(), count);
    return result;
}

std::string repair_korean(std::string_view value) {
    const auto latin = std::ranges::count_if(value,[](unsigned char ch) { return ch == 0xc2 || ch == 0xc3; });
    if (latin < 4) return std::string(value);
    const auto input = wide(value);
    constexpr std::wstring_view windows1252 = L"\u20ac\u0081\u201a\u0192\u201e\u2026\u2020\u2021"
        L"\u02c6\u2030\u0160\u2039\u0152\u008d\u017d\u008f\u0090\u2018\u2019\u201c\u201d\u2022"
        L"\u2013\u2014\u02dc\u2122\u0161\u203a\u0153\u009d\u017e\u0178";
    const auto byte = [&](wchar_t ch) -> int {
        if (ch >= 128 && ch <= 255) return ch;
        const auto index = windows1252.find(ch);
        return index == windows1252.npos ? -1 : static_cast<int>(index + 128);
    };
    const auto hangul = [](wchar_t ch) { return (ch >= L'가' && ch <= L'힣') || (ch >= 0x3131 && ch <= 0x318e); };
    std::wstring repaired;
    repaired.reserve(input.size());
    size_t evidence = 0;
    for (size_t i = 0; i < input.size();) {
        const auto start = i;
        std::string bytes;
        for (; i < input.size(); ++i) {
            const auto found = byte(input[i]);
            if (found < 0) break;
            bytes += static_cast<char>(found);
        }
        if (start == i) { repaired += input[i++]; continue; }
        const auto length = static_cast<int>(bytes.size());
        const auto count = length >= 2 && length % 2 == 0 ?
            MultiByteToWideChar(949,MB_ERR_INVALID_CHARS,bytes.data(),length,nullptr,0) : 0;
        if (count) {
            std::wstring text(count,L'\0');
            MultiByteToWideChar(949,MB_ERR_INVALID_CHARS,bytes.data(),length,text.data(),count);
            const auto syllables = static_cast<size_t>(std::ranges::count_if(text,hangul));
            if (syllables && syllables * 2 >= text.size() && count * 2 == length) {
                evidence += syllables;
                repaired += text;
                continue;
            }
        }
        repaired.append(input,start,i - start);
    }
    return evidence >= 2 ? utf8(repaired) : std::string(value);
}
std::string read_file(const fs::path& path, size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Could not open file: " + utf8(path.filename().wstring()));
    const auto length = file.tellg();
    if (length < 0 || static_cast<std::uint64_t>(length) > limit) throw std::runtime_error("File exceeds size limit");
    std::string bytes(static_cast<size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), length)) throw std::runtime_error("Could not read file");
    return bytes;
}
void write_file(const fs::path& path, std::string_view bytes, bool replace) {
    auto temporary = path;
    temporary += L"." + wide(random_hex(12)) + L".tmp";
    const auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not create output file");
    DWORD count{};
    const bool ok = bytes.size() <= MAXDWORD && WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)
        && count == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
        return;
    DeleteFileW(temporary.c_str());
    throw std::runtime_error("Could not write output file (check whether it already exists)");
}
fs::path data_directory() {
    const auto path = fw3::data::directory(L"FW3 MailClient");
    if (path.empty()) throw std::runtime_error("Windows Documents folder is unavailable");
    return path;
}
std::string base64(std::string_view bytes) {
    if (bytes.empty()) return {};
    DWORD length{};
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()), flags, nullptr, &length))
        throw std::runtime_error("Base64 encoding failed");
    std::string out(length, '\0');
    if (!CryptBinaryToStringA(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()), flags, out.data(), &length))
        throw std::runtime_error("Base64 encoding failed");
    out.resize(length);
    return out;
}
std::string unbase64(std::string_view bytes) {
    if (bytes.empty()) return {};
    DWORD length{};
    if (!CryptStringToBinaryA(bytes.data(), static_cast<DWORD>(bytes.size()), CRYPT_STRING_BASE64, nullptr, &length, nullptr, nullptr))
        throw std::runtime_error("Invalid base64");
    std::string out(length, '\0');
    if (!CryptStringToBinaryA(bytes.data(), static_cast<DWORD>(bytes.size()), CRYPT_STRING_BASE64,
                              reinterpret_cast<BYTE*>(out.data()), &length, nullptr, nullptr))
        throw std::runtime_error("Invalid base64");
    out.resize(length);
    return out;
}
std::string random_hex(size_t length) {
    std::vector<unsigned char> bytes(length);
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        throw std::runtime_error("Windows random generator failed");
    return hex(bytes.data(), bytes.size());
}
std::string sha256(std::string_view bytes) {
    std::array<unsigned char, 32> out{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
                   static_cast<ULONG>(bytes.size()), out.data(), static_cast<ULONG>(out.size())) < 0)
        throw std::runtime_error("SHA-256 failed");
    return hex(out.data(), out.size());
}
std::string filetime_date(std::uint64_t value) {
    if (!value) return {};
    const FILETIME time{static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
    SYSTEMTIME now{};
    if (!FileTimeToSystemTime(&time, &now) || now.wYear > 9999) return {};
    constexpr const char* weekdays[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    constexpr const char* months[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    char out[64]{};
    sprintf_s(out, "%s, %02u %s %04u %02u:%02u:%02u +0000", weekdays[now.wDayOfWeek], now.wDay,
              months[now.wMonth - 1], now.wYear, now.wHour, now.wMinute, now.wSecond);
    return out;
}
std::string now_date() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return filetime_date((static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime);
}

bool same_store_path(const fs::path& first, const fs::path& second) noexcept {
    return CompareStringOrdinal(first.c_str(), -1, second.c_str(), -1, TRUE) == CSTR_EQUAL;
}

namespace {
constexpr DWORD mailboxSettingsLimit = 1024 * 1024;
constexpr auto mailboxSettings = L"ConnectedMailboxes";

std::wstring read_store_setting(const wchar_t* name) {
    DWORD bytes{};
    if (!fw3::data::read(L"FW3 MailClient", name, nullptr, bytes) ||
        bytes < sizeof(wchar_t) || bytes > mailboxSettingsLimit || bytes % sizeof(wchar_t)) return {};
    std::wstring text(bytes / sizeof(wchar_t), L'\0');
    if (!fw3::data::read(L"FW3 MailClient", name, text.data(), bytes) ||
        bytes < sizeof(wchar_t) || bytes % sizeof(wchar_t)) return {};
    text.resize(bytes / sizeof(wchar_t));
    if (text.back() != L'\0') return {};
    text.pop_back();
    return text;
}

bool valid_store_path(const fs::path& path) {
    const auto& name = path.native();
    return path.is_absolute() && name.size() < 32768 &&
           name.find_first_of(std::wstring_view(L"\0\r\n", 3)) == name.npos;
}
}

std::vector<fs::path> connected_store_paths() {
    auto value = read_store_setting(mailboxSettings);
    if (value.empty()) value = read_store_setting(L"ActiveMailbox");
    std::vector<fs::path> paths;
    for (std::wstring_view text(value); !text.empty();) {
        const auto end = text.find(L'\n');
        fs::path path(text.substr(0, end));
        if (valid_store_path(path)) paths.push_back(std::move(path));
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
    if (paths.empty()) paths.push_back(data_directory() / L"mail.fw3mail");
    return paths;
}

fs::path default_store_path() {
    for (const auto& path : connected_store_paths()) {
        std::error_code error;
        if (fs::is_regular_file(path, error)) return path;
    }
    return data_directory() / L"mail.fw3mail";
}

void save_connected_store_paths(const std::vector<fs::path>& paths) {
    std::wstring value;
    for (const auto& path : paths) {
        if (!valid_store_path(path)) throw std::runtime_error("사서함 경로를 저장할 수 없습니다.");
        if (!value.empty()) value += L'\n';
        value += path.native();
    }
    const auto bytes = (value.size() + 1) * sizeof(wchar_t);
    if (paths.empty() || bytes > mailboxSettingsLimit ||
        !fw3::data::write(L"FW3 MailClient", mailboxSettings, value.c_str(), static_cast<DWORD>(bytes)))
        throw std::runtime_error("연결된 사서함 목록을 저장할 수 없습니다.");
}

void delete_store_file(const fs::path& path) {
    const auto file = CreateFileW(path.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION)
            throw std::runtime_error("다른 앱이 사서함을 사용 중입니다. 해당 창이나 작업을 닫고 다시 시도하세요.");
        throw std::runtime_error("사서함 파일을 삭제할 수 없습니다.");
    }
    struct CloseFile { HANDLE file; ~CloseFile() { CloseHandle(file); } } close{file};
    std::array<unsigned char, 72> header{};
    DWORD bytes{};
    constexpr std::string_view sqliteHeader = "SQLite format 3";
    if (!ReadFile(file, header.data(), static_cast<DWORD>(header.size()), &bytes, nullptr) ||
        bytes != header.size() || !std::equal(sqliteHeader.begin(), sqliteHeader.end(), header.begin()) ||
        header[15] || header[68] != 0x46 || header[69] != 0x57 || header[70] != 0x33 || header[71] != 0x4d)
        throw std::runtime_error("FW3 Mail 사서함으로 확인된 파일만 삭제할 수 있습니다.");
    for (const auto* suffix : {L"-wal",L"-shm",L"-journal"}) {
        auto sidecar = path;
        sidecar += suffix;
        if (fs::exists(sidecar)) throw std::runtime_error("사서함에 열린 데이터베이스 작업이 있어 삭제할 수 없습니다.");
    }
    FILE_DISPOSITION_INFO disposition{TRUE};
    if (!SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition)))
        throw std::runtime_error("사서함 파일을 삭제할 수 없습니다.");
}

void compact_store_file(const fs::path& source, const fs::path& output) {
    if (fs::exists(output)) throw std::runtime_error("Choose a new path for the compacted mailbox");
    const auto temporary = fs::path(output.native() + L"." + wide(random_hex(8)) + L".tmp");
    write_file(temporary,{});
    struct Temporary {
        const fs::path& path;
        ~Temporary() { DeleteFileW(path.c_str()); }
    } cleanup{temporary};
    {
        auto copy = open_archive_db(temporary,SQLITE_OPEN_READWRITE);
        Id schema{};
        {
            auto original = open_archive_db(source,SQLITE_OPEN_READONLY);
            check(original.get(),sqlite3_exec(original.get(),"BEGIN",nullptr,nullptr,nullptr));
            schema = archive_schema(original.get());
            auto* backup = sqlite3_backup_init(copy.get(),"main",original.get(),"main");
            if (!backup) check(copy.get(),sqlite3_errcode(copy.get()));
            const auto result = sqlite3_backup_step(backup,-1);
            check(copy.get(),sqlite3_backup_finish(backup));
            if (result != SQLITE_DONE) check(copy.get(),result);
        }
        const auto exec_copy = [&](const char* sql) {
            check(copy.get(),sqlite3_exec(copy.get(),sql,nullptr,nullptr,nullptr));
        };
        // This database is private staging. Publish only after all writes have finished.
        exec_copy("PRAGMA journal_mode=OFF");
        if (schema == legacySchemaVersion) {
            check(copy.get(),sqlite3_db_config(copy.get(),SQLITE_DBCONFIG_ENABLE_TRIGGER,0,nullptr));
            exec_copy("BEGIN; ALTER TABLE contents ADD COLUMN raw_size INTEGER NOT NULL DEFAULT 0;");
            {
                Query next(copy.get(),"SELECT id,raw FROM contents WHERE id>?1 ORDER BY id LIMIT 1");
                Query update(copy.get(),"UPDATE contents SET raw=?2,raw_size=?3 WHERE id=?1");
                Id after = std::numeric_limits<Id>::min();
                for (;;) {
                    next.number(1,after);
                    if (!next.next()) break;
                    after = next.number(0);
                    const auto raw = next.blob_view(1);
                    const auto rawSize = raw.size();
                    const auto packed = pack_mail(raw);
                    next.reset();
                    if (packed.empty()) continue;
                    update.number(1,after);
                    update.blob(2,packed);
                    update.number(3,static_cast<Id>(rawSize));
                    update.next();
                    update.reset();
                }
            }
            exec_copy("PRAGMA user_version=2; COMMIT;");
        }
        exec_copy("VACUUM; PRAGMA journal_mode=DELETE;");
    }
    if (!MoveFileExW(temporary.c_str(),output.c_str(),MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not publish the compacted mailbox");
}

Store::Store(fs::path file, bool existingOnly, int busyMs) {
    if (file.empty()) file = default_store_path();
    if (!existingOnly && file.has_parent_path()) fs::create_directories(file.parent_path());
    try {
        check(db_, sqlite3_open_v2(utf8(file.wstring()).c_str(), &db_,
                                  SQLITE_OPEN_READWRITE | (existingOnly ? 0 : SQLITE_OPEN_CREATE) |
                                  SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_URI, nullptr));
        check(db_, sqlite3_busy_timeout(db_,busyMs));
        sqlite3_db_config(db_, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
        {
            Query app(db_, "PRAGMA application_id");
            Query version(db_, "PRAGMA user_version");
            app.next();
            version.next();
            if (app.number(0) && (app.number(0) != applicationId || !supported_schema(version.number(0))))
                throw std::runtime_error("Unsupported FW3 Mail archive");
            if (!app.number(0)) {
                if (existingOnly) throw std::runtime_error("FW3 Mail 사서함 파일을 선택하세요.");
                Query tables(db_, "SELECT count(*) FROM sqlite_master");
                if (tables.next() && tables.number(0)) throw std::runtime_error("Not an FW3 Mail archive");
            }
        }
        exec("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL;");
        Query version(db_, "PRAGMA user_version");
        version.next();
        packedContents_ = version.number(0) != legacySchemaVersion;
        if (!version.number(0)) {
            exec(R"sql(BEGIN IMMEDIATE;
                CREATE TABLE IF NOT EXISTS folders(name TEXT PRIMARY KEY);
                CREATE TABLE IF NOT EXISTS messages(
                    id INTEGER PRIMARY KEY, account TEXT NOT NULL, source TEXT NOT NULL,
                    sender TEXT NOT NULL, recipients TEXT NOT NULL, subject TEXT NOT NULL,
                    date TEXT NOT NULL, sort_date TEXT NOT NULL, body TEXT NOT NULL,
                    unread INTEGER NOT NULL, flagged INTEGER NOT NULL);
                CREATE UNIQUE INDEX IF NOT EXISTS message_source ON messages(account,source) WHERE source<>'';
                CREATE INDEX IF NOT EXISTS message_date ON messages(sort_date DESC,id DESC);
                CREATE TABLE IF NOT EXISTS contents(id INTEGER PRIMARY KEY REFERENCES messages ON DELETE CASCADE,
                    raw BLOB NOT NULL, raw_size INTEGER NOT NULL DEFAULT 0);
                CREATE TABLE IF NOT EXISTS sending(id INTEGER PRIMARY KEY REFERENCES messages ON DELETE CASCADE);
                CREATE TABLE IF NOT EXISTS locations(folder TEXT REFERENCES folders, id INTEGER REFERENCES messages ON DELETE CASCADE,
                    PRIMARY KEY(folder,id)) WITHOUT ROWID;
                CREATE INDEX IF NOT EXISTS message_locations ON locations(id);
                INSERT OR IGNORE INTO folders VALUES ('Inbox'),('Drafts'),('Sent'),('Archive'),('Trash');
                PRAGMA application_id=1180119885; PRAGMA user_version=2; COMMIT;)sql");
        }
    } catch (...) { sqlite3_close(db_); throw; }
}
Store::~Store() { sqlite3_close(db_); }
void Store::exec(const char* sql) const { check(db_, sqlite3_exec(db_, sql, nullptr, nullptr, nullptr)); }
void Store::begin() { exec("BEGIN IMMEDIATE"); }
void Store::commit() { exec("COMMIT"); }
void Store::rollback() noexcept { sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr); }

std::vector<std::string> Store::folders(bool occupiedOnly) const {
    Query q(db_, "SELECT name FROM folders WHERE ?1=0 OR EXISTS(SELECT 1 FROM locations WHERE folder=folders.name) "
                 "ORDER BY CASE name WHEN 'Inbox' THEN 0 WHEN 'Drafts' THEN 1 "
                 "WHEN 'Sent' THEN 2 WHEN 'Archive' THEN 3 WHEN 'Trash' THEN 4 ELSE 5 END,name");
    q.number(1,occupiedOnly);
    std::vector<std::string> out;
    while (q.next()) out.push_back(q.text(0));
    return out;
}
Id Store::data_version() const {
    Query q(db_, "PRAGMA data_version");
    if (!q.next()) throw std::runtime_error("Could not check mailbox updates");
    return q.number(0);
}
void Store::create_folder(std::string_view folder) {
    if (folder.empty() || folder.size() > 4096 || folder.find('\0') != folder.npos)
        throw std::runtime_error("Invalid folder name");
    Query q(db_, "INSERT OR IGNORE INTO folders VALUES (?1)");
    q.text(1, folder);
    q.next();
}

namespace {
std::string_view validate_local_folder(std::string_view path) {
    if (!path.starts_with("Local/") || path.size() > 4096)
        throw std::runtime_error("기본 메일함 아래의 폴더만 변경할 수 있습니다.");
    const auto divider = path.rfind('/');
    const auto name = wide(path.substr(divider + 1));
    if (name.empty() || name.size() > 120 || name == L"." || name == L".." ||
        std::iswspace(name.front()) || std::iswspace(name.back()) ||
        std::ranges::any_of(name,[](wchar_t ch) { return std::iswcntrl(ch) || ch == L'\\'; }))
        throw std::runtime_error("사용할 수 있는 폴더 이름을 입력하세요.");
    return path.substr(0,divider);
}
}

void Store::create_local_folder(std::string_view path) {
    const auto parent = validate_local_folder(path);
    Savepoint transaction(db_);
    if (parent != localRoot) {
        Query exists(db_,"SELECT 1 FROM folders WHERE name=?1");
        exists.text(1,parent);
        if (!exists.next()) throw std::runtime_error("상위 폴더를 찾을 수 없습니다.");
    }
    Query duplicate(db_,"SELECT 1 FROM folders WHERE name=?1 COLLATE NOCASE");
    duplicate.text(1,path);
    if (duplicate.next()) throw std::runtime_error("같은 이름의 폴더가 있습니다.");
    create_folder(path);
    transaction.commit();
}

void Store::rename_local_folder(std::string_view oldPath,std::string_view newPath) {
    if (validate_local_folder(oldPath) != validate_local_folder(newPath))
        throw std::runtime_error("이름 변경으로 상위 폴더를 바꿀 수 없습니다.");
    if (oldPath == newPath) return;
    Savepoint transaction(db_);
    Query existing(db_,"SELECT 1 FROM folders WHERE name=?1");
    existing.text(1,oldPath);
    if (!existing.next()) throw std::runtime_error("변경할 폴더를 찾을 수 없습니다.");
    Query duplicate(db_,"SELECT 1 FROM folders WHERE name<>?1 AND substr(name,1,length(?1)+1)<>?1||'/' "
                         "AND (name=?2 COLLATE NOCASE OR substr(name,1,length(?2)+1)=(?2||'/') COLLATE NOCASE)");
    duplicate.text(1,oldPath); duplicate.text(2,newPath);
    if (duplicate.next()) throw std::runtime_error("같은 이름의 폴더가 있습니다.");
    Query create(db_,"INSERT INTO folders SELECT ?2||substr(name,length(?1)+1) FROM folders "
                     "WHERE name=?1 OR substr(name,1,length(?1)+1)=?1||'/'");
    create.text(1,oldPath); create.text(2,newPath); create.next();
    Query transfer(db_,"UPDATE locations SET folder=?2||substr(folder,length(?1)+1) "
                       "WHERE folder=?1 OR substr(folder,1,length(?1)+1)=?1||'/'");
    transfer.text(1,oldPath); transfer.text(2,newPath); transfer.next();
    Query remove(db_,"DELETE FROM folders WHERE name=?1 OR substr(name,1,length(?1)+1)=?1||'/'");
    remove.text(1,oldPath); remove.next();
    transaction.commit();
}

namespace {
struct SearchFilter {
    std::string sql = "FROM locations l JOIN messages m ON m.id=l.id WHERE l.folder=?1";
    std::string match;
};

SearchFilter search_filter(sqlite3* db, std::string_view search, bool headersOnly) {
    SearchFilter filter;
    if (search.empty()) {
        filter.sql += " AND ?2=''";
        return filter;
    }
    const auto characters = std::ranges::count_if(search,[](unsigned char ch) { return (ch & 0xc0) != 0x80; });
    if (characters >= 3 && search.find('\0') == search.npos) {
        Query indexed(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='message_search'");
        if (indexed.next()) {
            filter.match = headersOnly ? "{subject sender recipients} : \"" : "\"";
            for (const auto ch : search) {
                if (ch == '"') filter.match += '"';
                filter.match += ch;
            }
            filter.match += '"';
            filter.sql += " AND l.id IN (SELECT rowid FROM message_search WHERE message_search MATCH ?5)";
        }
    }
    filter.sql += " AND (instr(lower(m.subject),lower(?2)) OR instr(lower(m.sender),lower(?2))"
                  " OR instr(lower(m.recipients),lower(?2))";
    if (!headersOnly) filter.sql += " OR instr(lower(m.body),lower(?2))";
    filter.sql += ')';
    return filter;
}
}

std::vector<Row> Store::list(std::string_view folder, std::string_view search, int limit, int offset, bool headersOnly) const {
    const auto predicate = search_filter(db_,search,headersOnly);
    const auto sql = std::string("SELECT m.id,m.subject,m.sender,m.date,l.folder,m.account,m.source,m.unread,m.flagged,m.recipients ")
        + predicate.sql + " ORDER BY m.sort_date DESC,m.id DESC LIMIT ?3 OFFSET ?4";
    Query q(db_, sql.c_str());
    q.text(1, folder); q.text(2, search); q.number(3, limit); q.number(4, offset);
    if (!predicate.match.empty()) q.text(5,predicate.match);
    std::vector<Row> out;
    while (q.next()) out.push_back(read_row(q));
    return out;
}
namespace {
SearchFilter summary_filter(sqlite3* db, SummaryFilter filter) {
    auto result = search_filter(db,filter.search,false);
    if (filter.unreadOnly) result.sql += " AND m.unread=1";
    return result;
}

void bind_summary(Query& query, SummaryFilter filter, const SearchFilter& predicate) {
    query.text(1,filter.folder);
    query.text(2,filter.search);
    if (!predicate.match.empty()) query.text(5,predicate.match);
}

const char* summary_key(SummaryOrder order) {
    if (order == SummaryOrder::sender) return "sender";
    if (order == SummaryOrder::recipients) return "recipients";
    return "sort_date";
}
}

std::vector<Summary> Store::summaries(SummaryFilter filter, int limit, int offset) const {
    const auto predicate = summary_filter(db_,filter);
    const auto direction = filter.ascending ? " ASC" : " DESC";
    const auto key = std::string("m.") + summary_key(filter.order);
    const auto sql = "WITH page AS (SELECT m.id,m.sort_date," + key + " AS sort_key " + predicate.sql +
        " ORDER BY sort_key COLLATE NOCASE" + direction + ",m.sort_date" + direction + ",m.id" + direction +
        " LIMIT ?3 OFFSET ?4) "
        "SELECT m.id,m.subject,m.sender,m.date,?1,m.account,m.source,m.unread,m.flagged,m.recipients,"
        "page.sort_date FROM page JOIN messages m ON m.id=page.id"
        " ORDER BY page.sort_key COLLATE NOCASE" + direction + ",page.sort_date" + direction + ",page.id" + direction;
    Query query(db_,sql.c_str());
    bind_summary(query,filter,predicate);
    query.number(3,limit);
    query.number(4,offset);
    std::vector<Summary> rows;
    while (query.next()) rows.push_back({read_row(query),query.text(10)});
    return rows;
}

std::vector<DayGroup> Store::summary_groups(SummaryFilter filter) const {
    const auto predicate = summary_filter(db_,filter);
    // Stored dates are UTC. At 15:00 UTC the calendar day advances in Korea.
    const auto key = filter.order == SummaryOrder::date ? std::string(
        "coalesce(CASE WHEN substr(m.sort_date,9,2)<'15' THEN substr(m.sort_date,1,8) "
        "ELSE strftime('%Y%m%d',substr(m.sort_date,1,4)||'-'||substr(m.sort_date,5,2)||'-'||"
        "substr(m.sort_date,7,2),'+1 day') END,'')") : std::string("m.") + summary_key(filter.order);
    const auto sql = "SELECT " + key + " AS group_key,count(*) " + predicate.sql +
        " GROUP BY group_key COLLATE NOCASE ORDER BY group_key COLLATE NOCASE" + (filter.ascending ? " ASC" : " DESC");
    Query query(db_,sql.c_str());
    bind_summary(query,filter,predicate);
    std::vector<DayGroup> groups;
    while (query.next()) groups.push_back({query.text(0),query.number(1)});
    return groups;
}

Id Store::summary_position(SummaryFilter filter, Id id) const {
    const auto predicate = summary_filter(db_,filter);
    const auto direction = filter.ascending ? "<=" : ">=";
    const auto key = std::string(summary_key(filter.order));
    const auto sql = "SELECT count(*),coalesce(max(m.id=?3),0) " + predicate.sql +
        " AND (m." + key + " COLLATE NOCASE,m.sort_date,m.id)" + direction +
        "(SELECT " + key + ",sort_date,id FROM messages WHERE id=?3)";
    Query q(db_,sql.c_str());
    bind_summary(q,filter,predicate);
    q.number(3,id);
    return q.next() && q.number(1) ? q.number(0)-1 : -1;
}

int Store::cache_bytes() const noexcept {
    int bytes{}, peak{};
    return sqlite3_db_status(db_,SQLITE_DBSTATUS_CACHE_USED,&bytes,&peak,0) == SQLITE_OK ? bytes : 0;
}

Id Store::rebuild_search(std::stop_token stop) {
    Savepoint transaction(db_);
    struct Progress {
        sqlite3* db;
        ~Progress() { sqlite3_progress_handler(db,0,nullptr,nullptr); }
    } progress{db_};
    sqlite3_progress_handler(db_,10000,[](void* value) {
        return static_cast<int>(static_cast<const std::stop_token*>(value)->stop_requested());
    },&stop);
    exec(R"sql(
        CREATE VIRTUAL TABLE IF NOT EXISTS message_search USING
            fts5(subject,sender,recipients,body,content='messages',content_rowid='id',tokenize='trigram');
        CREATE TRIGGER IF NOT EXISTS search_insert AFTER INSERT ON messages BEGIN
            INSERT INTO message_search(rowid,subject,sender,recipients,body)
            VALUES(new.id,new.subject,new.sender,new.recipients,new.body);
        END;
        CREATE TRIGGER IF NOT EXISTS search_delete AFTER DELETE ON messages BEGIN
            INSERT INTO message_search(message_search,rowid,subject,sender,recipients,body)
            VALUES('delete',old.id,old.subject,old.sender,old.recipients,old.body);
        END;
        CREATE TRIGGER IF NOT EXISTS search_update AFTER UPDATE OF subject,sender,recipients,body ON messages BEGIN
            INSERT INTO message_search(message_search,rowid,subject,sender,recipients,body)
            VALUES('delete',old.id,old.subject,old.sender,old.recipients,old.body);
            INSERT INTO message_search(rowid,subject,sender,recipients,body)
            VALUES(new.id,new.subject,new.sender,new.recipients,new.body);
        END;
        INSERT INTO message_search(message_search) VALUES('rebuild');
    )sql");
    Query count(db_,"SELECT count(*) FROM messages");
    const auto size = count.next() ? count.number(0) : 0;
    if (stop.stop_requested()) throw std::runtime_error("데이터 스캔을 취소했습니다.");
    sqlite3_progress_handler(db_,0,nullptr,nullptr);
    transaction.commit();
    return size;
}
Row Store::row(Id id) const {
    Query q(db_, "SELECT m.id,m.subject,m.sender,m.date,(SELECT folder FROM locations WHERE id=m.id LIMIT 1),"
                 "m.account,m.source,m.unread,m.flagged,m.recipients FROM messages m WHERE id=?1");
    q.number(1, id);
    if (!q.next()) throw std::runtime_error("Message ID does not exist");
    return read_row(q);
}
std::string Store::raw(Id id) const {
    Query q(db_,packedContents_ ? "SELECT raw,raw_size FROM contents WHERE id=?1" :
                                 "SELECT raw,0 FROM contents WHERE id=?1");
    q.number(1, id);
    if (!q.next()) throw std::runtime_error("Message ID does not exist");
    return unpack_mail(q.blob_view(0),q.number(1));
}
void Store::remember_draft_version(Id id,std::string_view revision,std::string_view bytes) {
    exec(R"sql(CREATE TABLE IF NOT EXISTS draft_versions(
        sequence INTEGER PRIMARY KEY, id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
        revision TEXT NOT NULL, raw BLOB NOT NULL, bytes INTEGER NOT NULL, UNIQUE(id,revision));
        CREATE INDEX IF NOT EXISTS draft_versions_latest ON draft_versions(id,sequence DESC))sql");
    Query add(db_,"INSERT OR IGNORE INTO draft_versions(id,revision,raw,bytes) VALUES(?1,?2,?3,?4)");
    add.number(1,id); add.text(2,revision); add.blob(3,bytes); add.number(4,bytes.size()); add.next();
    Query trim(db_,R"sql(DELETE FROM draft_versions WHERE id=?1 AND sequence NOT IN
        (SELECT sequence FROM draft_versions WHERE id=?1 ORDER BY sequence DESC LIMIT 3))sql");
    trim.number(1,id); trim.next();
    exec(R"sql(DELETE FROM draft_versions WHERE sequence IN (
        SELECT sequence FROM (
            SELECT sequence,SUM(bytes) OVER (ORDER BY sequence DESC) AS retained FROM draft_versions
        ) WHERE retained>201326592))sql");
}
std::string Store::draft_version(Id id,std::string_view revision) {
    Query exists(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='draft_versions'");
    if (!exists.next()) return {};
    Query saved(db_,"SELECT raw FROM draft_versions WHERE id=?1 AND revision=?2");
    saved.number(1,id); saved.text(2,revision);
    return saved.next() ? saved.blob(0) : std::string{};
}
std::string Store::preview(Id id) const {
    Query q(db_, "SELECT substr(body,1,65537) FROM messages WHERE id=?1");
    q.number(1,id);
    return q.next() ? repair_korean(q.text(0)) : std::string{};
}
Id Store::scan_contacts(std::stop_token stop,const std::function<void(Id)>& progress,bool singleBatch) const {
    if (stop.stop_requested()) return 0;
    {
        Query ready(db_,"SELECT 1 FROM sqlite_master WHERE type='trigger' AND name='contact_scan_update'");
        if (!ready.next()) {
            Savepoint setup(db_);
            exec(R"sql(
                CREATE TABLE IF NOT EXISTS contact_scan_state (
                    singleton INTEGER PRIMARY KEY CHECK(singleton=1), last_id INTEGER NOT NULL);
                INSERT OR IGNORE INTO contact_scan_state VALUES(1,0);
                CREATE TABLE IF NOT EXISTS contact_scan_pending (
                    ticket INTEGER PRIMARY KEY AUTOINCREMENT,
                    message_id INTEGER NOT NULL UNIQUE REFERENCES messages ON DELETE CASCADE);
                CREATE TRIGGER IF NOT EXISTS contact_scan_insert AFTER INSERT ON messages BEGIN
                    INSERT OR REPLACE INTO contact_scan_pending(message_id) VALUES(NEW.id);
                END;
                CREATE TRIGGER IF NOT EXISTS contact_scan_update AFTER UPDATE OF sender,recipients,body ON messages
                    WHEN OLD.sender<>NEW.sender OR OLD.recipients<>NEW.recipients OR OLD.body<>NEW.body BEGIN
                    INSERT OR REPLACE INTO contact_scan_pending(message_id) VALUES(NEW.id);
                END;)sql");
            setup.commit();
        }
    }
    constexpr Id batchSize = 512;
    std::unordered_set<std::wstring> distinct;
    bool started = false;
    while (!stop.stop_requested()) {
        std::map<std::wstring,fw3::contacts::Contact> found;
        std::vector<Id> tickets;
        Id rows = 0;
        Id last = 0;
        const auto gather = [&](std::wstring_view header) {
            for (auto& contact : fw3::contacts::parse(header)) {
                auto key = contact.email;
                std::ranges::transform(key,key.begin(),[](wchar_t c){ return static_cast<wchar_t>(std::towlower(c)); });
                auto [entry,inserted] = found.try_emplace(std::move(key),std::move(contact));
                if (inserted) continue;
                auto& saved = entry->second;
                if (saved.name.empty()) saved.name = std::move(contact.name);
                if (saved.englishName.empty()) saved.englishName = std::move(contact.englishName);
                if (saved.organization.empty()) saved.organization = std::move(contact.organization);
            }
        };
        const auto consume = [&](Query& query) {
            while (!stop.stop_requested() && query.next()) {
                if (progress && !started) {
                    started = true;
                    progress(0);
                }
                ++rows;
                last = query.number(0);
                if (const auto ticket = query.number(1)) tickets.push_back(ticket);
                for (int column : {2,3}) gather(wide(repair_korean(query.text(column))));
                const auto body = query.text(4);
                if (body.find('@') == body.npos) continue;
                const auto decoded = wide(repair_korean(body));
                const auto lines = quote::split_lines(decoded);
                for (size_t i = 0; i < lines.size() && !stop.stop_requested();) {
                    quote::Header header;
                    const auto end = quote::read_header(lines,i,header);
                    if (end == i) { ++i; continue; }
                    for (const auto field : {quote::Field::from,quote::Field::to,quote::Field::cc})
                        gather(header[static_cast<size_t>(field)]);
                    i = end;
                }
            }
        };
        {
            Query history(db_,R"sql(SELECT m.id,p.ticket,m.sender,m.recipients,substr(m.body,1,65537)
                FROM messages m LEFT JOIN contact_scan_pending p ON p.message_id=m.id
                WHERE m.id>(SELECT last_id FROM contact_scan_state WHERE singleton=1) ORDER BY m.id LIMIT ?1)sql");
            history.number(1,batchSize);
            consume(history);
        }
        const auto historicalLast = last;
        if (!rows) {
            Query pending(db_,R"sql(SELECT m.id,p.ticket,m.sender,m.recipients,substr(m.body,1,65537)
                FROM contact_scan_pending p JOIN messages m ON m.id=p.message_id ORDER BY p.ticket LIMIT ?1)sql");
            pending.number(1,batchSize);
            consume(pending);
        }
        if (!rows || stop.stop_requested()) break;
        std::vector<fw3::contacts::Contact> values;
        values.reserve(found.size());
        for (auto& [key,contact] : found) values.push_back(std::move(contact));
        fw3::contacts::learn(values);

        // A replay after a crash is safe. An edit after the read has a new ticket and stays queued.
        Savepoint checkpoint(db_);
        if (historicalLast) {
            Query advance(db_,"UPDATE contact_scan_state SET last_id=max(last_id,?1) WHERE singleton=1");
            advance.number(1,historicalLast);
            advance.next();
        }
        if (!tickets.empty()) {
            Query done(db_,"DELETE FROM contact_scan_pending WHERE ticket=?1");
            for (const auto ticket : tickets) {
                done.number(1,ticket);
                done.next();
                done.reset();
            }
        }
        checkpoint.commit();
        if (progress) progress(rows);
        else for (const auto& entry : found) distinct.insert(entry.first);
        if (singleBatch) break;
    }
    return static_cast<Id>(distinct.size());
}
bool Store::may_have_attachments(Id id) const {
    Query query(db_,packedContents_ ?
        "SELECT CASE WHEN raw_size=0 THEN lower(CAST(substr(raw,1,16384) AS TEXT)) END,raw_size FROM contents WHERE id=?1" :
        "SELECT lower(CAST(substr(raw,1,16384) AS TEXT)),0 FROM contents WHERE id=?1");
    query.number(1,id);
    if (!query.next()) return false;
    if (query.number(1)) return true;
    const auto raw = query.text(0);
    const auto boundary = raw.find("\r\n\r\n");
    const auto lf = raw.find("\n\n");
    const auto headers = std::string_view(raw).substr(0,std::min(boundary,lf));
    if (headers.find("content-disposition:") != headers.npos) return true;
    constexpr std::string_view field = "content-type:";
    const auto type = headers.find(field);
    if (type == headers.npos) return false;
    const auto start = headers.find_first_not_of(" \t\r\n",type+field.size());
    if (start == headers.npos) return false;
    const auto end = headers.find_first_of("; \t\r\n",start);
    const auto media = headers.substr(start,end == headers.npos ? end : end-start);
    return media != "text/html" && media != "text/plain";
}
bool is_sent_folder(std::string_view folder) {
    if (const auto slash = folder.rfind('/'); slash != folder.npos) folder.remove_prefix(slash+1);
    std::string name(folder);
    for (auto& c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    return name == "sent" || name == "sent mail" || name == "sent items" || name == "보낸 편지함" ||
        name == "보낸편지함" || name == "보낸메일함";
}

void Store::ensure_file_history() const {
    const auto has_image_column = [&] {
        Query columns(db_,"PRAGMA table_info(file_history_parts)");
        while (columns.next()) if (columns.text(1) == "image") return true;
        return false;
    };
    if (has_image_column()) return;
    Savepoint setup(db_);
    exec(R"sql(
        CREATE TABLE IF NOT EXISTS file_history_messages (
            id INTEGER PRIMARY KEY REFERENCES messages(id) ON DELETE CASCADE,
            ready INTEGER NOT NULL DEFAULT 0, outgoing INTEGER NOT NULL DEFAULT 0);
        CREATE TABLE IF NOT EXISTS file_history_parts (
            id INTEGER REFERENCES file_history_messages(id) ON DELETE CASCADE,
            part INTEGER, name TEXT NOT NULL, bytes INTEGER NOT NULL, embedded INTEGER NOT NULL,
            image INTEGER NOT NULL DEFAULT 0,
            PRIMARY KEY(id,part)) WITHOUT ROWID;
        CREATE TRIGGER IF NOT EXISTS file_history_contents_insert AFTER INSERT ON contents BEGIN
            UPDATE file_history_messages SET ready=0 WHERE id=NEW.id;
        END;
        CREATE TRIGGER IF NOT EXISTS file_history_contents_update AFTER UPDATE OF raw ON contents BEGIN
            UPDATE file_history_messages SET ready=0 WHERE id=NEW.id;
        END;
    )sql");
    if (!has_image_column())
        exec("ALTER TABLE file_history_parts ADD COLUMN image INTEGER NOT NULL DEFAULT 0");
    setup.commit();
}

static bool is_history_image(const Attachment& file) {
    if (file.type.starts_with("image/")) return true;
    if (file.type != "application/octet-stream") return false;
    const auto dot = file.name.rfind('.');
    if (dot == std::string::npos) return false;
    const auto extension = file.name.c_str() + dot;
    for (const auto* candidate : {".avif", ".bmp", ".gif", ".heic", ".heif", ".ico", ".jfif", ".jpeg", ".jpg",
                                  ".jxl", ".png", ".svg", ".tif", ".tiff", ".webp"})
        if (_stricmp(extension,candidate) == 0) return true;
    return false;
}

void Store::index_file_history(Id id,const Message& message,bool outgoing) const {
    Query state(db_,"INSERT INTO file_history_messages VALUES(?1,2,?2) ON CONFLICT(id) DO UPDATE "
                    "SET ready=2,outgoing=max(outgoing,excluded.outgoing)");
    state.number(1,id); state.number(2,outgoing); state.next();
    Query clear(db_,"DELETE FROM file_history_parts WHERE id=?1");
    clear.number(1,id); clear.next();
    if (message.attachments.empty()) return;
    Query part(db_,"INSERT INTO file_history_parts(id,part,name,bytes,embedded,image) VALUES(?1,?2,?3,?4,?5,?6)");
    const auto embedded = inline_image_parts(message);
    for (size_t i = 0; i < message.attachments.size(); ++i) {
        const auto& file = message.attachments[i];
        part.number(1,id); part.number(2,i);
        part.text(3,file.name.empty() ? "attachment" : file.name);
        part.number(4,file.indexedBytes == SIZE_MAX ? file.data.size() : file.indexedBytes);
        part.number(5,embedded[i]); part.number(6,is_history_image(file)); part.next(); part.reset();
    }
}

void Store::mark_file_history_outgoing(Id id) const {
    Query state(db_,"INSERT INTO file_history_messages VALUES(?1,0,1) "
                    "ON CONFLICT(id) DO UPDATE SET outgoing=1 WHERE outgoing=0");
    state.number(1,id); state.next();
}

void Store::scan_file_history(std::stop_token stop,const std::function<void()>& updated) {
    ensure_file_history();
    for (Id after = 0; !stop.stop_requested();) {
        const auto revision = data_version();
        std::vector<Id> ids;
        {
            Query pending(db_,"SELECT c.id FROM contents c LEFT JOIN file_history_messages h ON h.id=c.id "
                "WHERE c.id>?1 AND (h.ready IS NULL OR h.ready<2) ORDER BY c.id LIMIT 32");
            pending.number(1,after);
            while (pending.next()) ids.push_back(pending.number(0));
        }
        if (ids.empty()) break;
        std::vector<std::pair<Id,Message>> batch;
        batch.reserve(ids.size());
        for (const auto id : ids) {
            if (stop.stop_requested()) return;
            Message metadata;
            if (may_have_attachments(id)) {
                try { metadata = parse_attachment_metadata(raw(id)); }
                catch (const std::exception&) { if (data_version() != revision) break; throw; }
            }
            metadata.body = std::string{};
            batch.emplace_back(id,std::move(metadata));
        }
        if (data_version() != revision || batch.size() != ids.size()) continue;
        begin();
        try {
            if (data_version() != revision) { rollback(); continue; }
            Query locations(db_,"SELECT folder FROM locations WHERE id=?1");
            for (const auto& [id,message] : batch) {
                bool outgoing = false;
                locations.number(1,id);
                while (locations.next()) outgoing |= is_sent_folder(locations.text(0));
                locations.reset();
                index_file_history(id,message,outgoing);
            }
            commit();
        } catch (...) { rollback(); throw; }
        after = ids.back();
        if (updated) updated();
    }
}

void Store::file_history(const std::function<void(HistoryFile)>& visit,std::stop_token stop,bool imagesOnly) const {
    ensure_file_history();
    Query files(db_,R"sql(
        SELECT m.id,p.part,p.name,p.bytes,p.embedded,m.subject,m.sender,m.recipients,m.date,m.sort_date,h.outgoing,
               (p.image OR p.embedded)
        FROM file_history_parts p JOIN file_history_messages h ON h.id=p.id JOIN messages m ON m.id=p.id
        WHERE h.ready>0 AND (?1=0 OR p.image=1 OR p.embedded=1) AND NOT EXISTS(
            SELECT 1 FROM locations l WHERE l.id=m.id AND
            (lower(l.folder) IN ('draft','drafts','초안','임시보관함') OR
             lower(l.folder) GLOB '*/draft' OR lower(l.folder) GLOB '*/drafts' OR
             l.folder GLOB '*/초안' OR l.folder GLOB '*/임시보관함'))
        ORDER BY m.sort_date DESC,m.id DESC,p.part)sql");
    files.number(1,imagesOnly);
    while (!stop.stop_requested() && files.next())
        visit({files.number(0),static_cast<unsigned>(files.number(1)),files.text(2),repair_korean(files.text(5)),
            repair_korean(files.text(6)),repair_korean(files.text(7)),files.text(8),files.text(9),
            static_cast<std::uint64_t>(files.number(3)),files.number(10) != 0,files.number(4) != 0,files.number(11) != 0});
}

std::optional<std::vector<HistoryFile>> Store::cached_file_history(Id id) const {
    Query schema(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='file_history_messages'");
    if (!schema.next()) return std::nullopt;
    Query state(db_,"SELECT 1 FROM file_history_messages WHERE id=?1 AND ready=2");
    state.number(1,id);
    if (!state.next()) return std::nullopt;
    std::vector<HistoryFile> result;
    Query files(db_,"SELECT part,name,bytes,embedded FROM file_history_parts WHERE id=?1 ORDER BY part");
    files.number(1,id);
    while (files.next()) {
        HistoryFile file;
        file.id=id; file.part=static_cast<unsigned>(files.number(0)); file.name=files.text(1);
        file.bytes=static_cast<std::uint64_t>(files.number(2)); file.embedded=files.number(3) != 0;
        result.push_back(std::move(file));
    }
    return result;
}

Id Store::save(std::string_view folder, std::string_view bytes, bool unread, bool flagged,
               std::string_view source, Id draft, std::string_view sortDate) {
    if (bytes.empty() || bytes.size() > maxMessageBytes) throw std::runtime_error("Invalid message size");
    const auto parsed = parse_attachment_metadata(bytes);
    const auto date = date_key(sortDate.empty() ? std::string_view(parsed.date) : sortDate);
    Savepoint transaction(db_);
    ensure_file_history();
    create_folder(folder);
    Id id = draft;
    if (draft) {
        const auto current = row(draft);
        if (!current.account.empty() || current.folder != drafts || folder != drafts)
            throw std::runtime_error("Only local drafts can be edited");
        Query pending(db_, "SELECT 1 FROM sending WHERE id=?1");
        pending.number(1, draft);
        if (pending.next()) throw std::runtime_error("Draft has a send in progress or an unknown delivery result");
    } else if (!source.empty()) {
        Query existing(db_, "SELECT id FROM messages WHERE account='' AND source=?1");
        existing.text(1, source);
        if (existing.next()) {
            id = existing.number(0);
            transaction.commit();
            return id;
        }
    }
    const char* statement = draft
        ? "UPDATE messages SET source=?1,sender=?2,recipients=?3,subject=?4,date=?5,sort_date=?6,body=?7,unread=?8,flagged=?9 WHERE id=?10"
        : "INSERT INTO messages(account,source,sender,recipients,subject,date,sort_date,body,unread,flagged) "
          "VALUES('',?1,?2,?3,?4,?5,?6,?7,?8,?9)";
    Query q(db_, statement);
    q.text(1, source); q.text(2, parsed.from); q.text(3, indexed_recipients(parsed));
    q.text(4, parsed.subject); q.text(5, parsed.date); q.text(6, date); q.text(7, parsed.body);
    q.number(8, unread); q.number(9, flagged);
    if (draft) q.number(10, draft);
    q.next();
    if (!draft) id = sqlite3_last_insert_rowid(db_);
    Query content(db_,packedContents_ ? "INSERT OR REPLACE INTO contents(id,raw,raw_size) VALUES(?1,?2,?3)" :
                                       "INSERT OR REPLACE INTO contents(id,raw) VALUES(?1,?2)");
    content.number(1,id); bind_mail_content(content,bytes,packedContents_); content.next();
    index_file_history(id,parsed,is_sent_folder(folder));
    Query location(db_, "INSERT OR IGNORE INTO locations VALUES(?1,?2)");
    location.text(1, folder); location.number(2, id); location.next();
    transaction.commit();
    return id;
}
void Store::mark(Id id, bool unread) {
    row(id);
    Query q(db_, "UPDATE messages SET unread=?1 WHERE id=?2");
    q.number(1, unread); q.number(2, id); q.next();
}
void Store::flag(Id id, bool flagged) {
    row(id);
    Query q(db_, "UPDATE messages SET flagged=?1 WHERE id=?2");
    q.number(1, flagged); q.number(2, id); q.next();
}
void Store::move(Id id, std::string_view folder) {
    Savepoint transaction(db_);
    if (!row(id).account.empty()) throw std::runtime_error("Use a Gmail folder operation for a synced message");
    Query pending(db_, "SELECT 1 FROM sending WHERE id=?1");
    pending.number(1, id);
    if (pending.next()) throw std::runtime_error("Draft has a send in progress or an unknown delivery result");
    create_folder(folder);
    Query remove(db_, "DELETE FROM locations WHERE id=?1");
    remove.number(1, id); remove.next();
    Query add(db_, "INSERT INTO locations VALUES(?1,?2)");
    add.text(1, folder); add.number(2, id); add.next();
    transaction.commit();
}
Id Store::copy_to_local(Id id,std::string_view folder) {
    validate_local_folder(folder);
    Savepoint transaction(db_);
    Query exists(db_,"SELECT 1 FROM folders WHERE name=?1");
    exists.text(1,folder);
    if (!exists.next()) throw std::runtime_error("대상 폴더를 찾을 수 없습니다.");
    const auto original = row(id);
    const auto copied = save(folder,raw(id),original.unread,original.flagged);
    transaction.commit();
    return copied;
}
void Store::relocate_remote(Id id, std::string_view origin, std::string_view destination, bool removeAll) {
    Savepoint transaction(db_);
    Query remove(db_, "DELETE FROM locations WHERE id=?1 AND (?2 OR folder=?3 COLLATE NOCASE)");
    remove.number(1, id); remove.number(2, removeAll); remove.text(3, origin); remove.next();
    if (!destination.empty()) {
        create_folder(destination);
        Query add(db_, "INSERT OR IGNORE INTO locations VALUES(?1,?2)");
        add.text(1, destination); add.number(2, id); add.next();
    }
    transaction.commit();
}
void Store::prune_remote_folder(std::string_view account, std::string_view folder, std::string_view validPrefix) {
    Query remove(db_, "DELETE FROM locations WHERE folder=?1 AND id IN "
                      "(SELECT id FROM messages WHERE account=?2 AND substr(source,1,length(?3))<>?3)");
    remove.text(1,folder); remove.text(2,account); remove.text(3,validPrefix); remove.next();
}
void Store::claim_send(Id id) {
    Savepoint transaction(db_);
    const auto current = row(id);
    if (!current.account.empty() || current.folder != drafts) throw std::runtime_error("Send requires a local draft");
    Query q(db_, "INSERT OR IGNORE INTO sending VALUES(?1)");
    q.number(1, id); q.next();
    if (!sqlite3_changes(db_))
        throw std::runtime_error("발송이 진행 중이거나 결과를 확인하지 못했습니다. 서버의 보낸 편지함을 확인하세요.");
    transaction.commit();
}
void Store::release_send(Id id) {
    Query q(db_, "DELETE FROM sending WHERE id=?1");
    q.number(1, id); q.next();
}
void Store::remember_accepted_send(Id id,const Message& sentMessage) {
    Savepoint transaction(db_);
    exec(R"sql(CREATE TABLE IF NOT EXISTS accepted_sends(
        id INTEGER PRIMARY KEY REFERENCES sending ON DELETE CASCADE,
        sender TEXT NOT NULL, sent_date TEXT NOT NULL, message_id TEXT NOT NULL))sql");
    Query save(db_,"INSERT INTO accepted_sends VALUES(?1,?2,?3,?4)");
    save.number(1,id); save.text(2,sentMessage.from); save.text(3,sentMessage.date);
    save.text(4,sentMessage.messageId); save.next();
    transaction.commit();
}
bool Store::has_accepted_send(Id id) const {
    Query exists(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='accepted_sends'");
    if (!exists.next()) return false;
    Query q(db_,"SELECT 1 FROM accepted_sends WHERE id=?1");
    q.number(1,id);
    return q.next();
}
bool Store::recover_accepted_send(Id id) {
    begin();
    try {
        if (!has_accepted_send(id)) {
            commit();
            return false;
        }
        auto message = parse(raw(id));
        {
            Query receipt(db_,"SELECT sender,sent_date,message_id FROM accepted_sends WHERE id=?1");
            receipt.number(1,id);
            if (!receipt.next()) throw std::runtime_error("발송 확인 정보를 찾을 수 없습니다.");
            message.from = receipt.text(0);
            message.date = receipt.text(1);
            message.messageId = receipt.text(2);
        }
        finish_send(id,compose(message,true));
        commit();
        return true;
    } catch (...) {
        rollback();
        throw;
    }
}
void Store::finish_send(Id id, std::string_view bytes) {
    const auto parsed = parse_attachment_metadata(bytes);
    Savepoint transaction(db_);
    ensure_file_history();
    Query q(db_, "UPDATE messages SET sender=?1,date=?2,sort_date=?3,recipients=?4 WHERE id=?5");
    q.text(1, parsed.from); q.text(2, parsed.date); q.text(3, date_key(parsed.date));
    q.text(4, indexed_recipients(parsed)); q.number(5, id); q.next();
    Query content(db_,packedContents_ ? "UPDATE contents SET raw=?2,raw_size=?3 WHERE id=?1" :
                                       "UPDATE contents SET raw=?2 WHERE id=?1");
    content.number(1,id); bind_mail_content(content,bytes,packedContents_); content.next();
    index_file_history(id,parsed,true);
    release_send(id);
    move(id, sent);
    transaction.commit();
}
bool Store::has_remote(std::string_view account, std::string_view id) const {
    Query q(db_, "SELECT 1 FROM messages WHERE account=?1 AND source=?2 AND source<>''");
    q.text(1, account); q.text(2, id);
    return q.next();
}
void Store::sync(std::string_view account, std::string_view folder, const std::vector<RemoteRow>& messages, bool complete) {
    std::vector<fw3::contacts::Contact> contacts;
    Savepoint transaction(db_);
    ensure_file_history();
    const auto outgoing = is_sent_folder(folder);
    create_folder(folder);
    if (complete) {
        Query clear(db_, "DELETE FROM locations WHERE folder=?1 AND id IN (SELECT id FROM messages WHERE account=?2)");
        clear.text(1, folder); clear.text(2, account); clear.next();
    }
    for (const auto& item : messages) {
        Id id{};
        if (has_remote(account, item.id)) {
            Query q(db_, "UPDATE messages SET unread=?1,flagged=?2 WHERE account=?3 AND source=?4");
            q.number(1, item.unread); q.number(2, item.flagged); q.text(3, account); q.text(4, item.id);
            q.next();
            Query existing(db_, "SELECT id FROM messages WHERE account=?1 AND source=?2");
            existing.text(1, account); existing.text(2, item.id);
            if (existing.next()) id = existing.number(0);
        } else {
            if (item.raw.empty()) throw std::runtime_error("Gmail message body is missing");
            const auto parsed = parse_attachment_metadata(item.raw);
            for (const auto* address : {&parsed.from,&parsed.to,&parsed.cc,&parsed.bcc})
                for (auto& contact : fw3::contacts::parse(wide(*address))) contacts.push_back(std::move(contact));
            Query q(db_, "INSERT INTO messages(account,source,sender,recipients,subject,date,sort_date,body,unread,flagged)"
                         " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10)");
            q.text(1, account); q.text(2, item.id); q.text(3, parsed.from); q.text(4, indexed_recipients(parsed));
            q.text(5, parsed.subject); q.text(6, parsed.date); q.text(7, date_key(parsed.date)); q.text(8, parsed.body);
            q.number(9, item.unread); q.number(10, item.flagged); q.next();
            id = sqlite3_last_insert_rowid(db_);
            Query body(db_,packedContents_ ? "INSERT INTO contents(id,raw,raw_size) VALUES(?1,?2,?3)" :
                                            "INSERT INTO contents(id,raw) VALUES(?1,?2)");
            body.number(1,id); bind_mail_content(body,item.raw,packedContents_); body.next();
            index_file_history(id,parsed,outgoing);
        }
        if (outgoing) mark_file_history_outgoing(id);
        Query location(db_, "INSERT OR IGNORE INTO locations VALUES(?1,?2)");
        location.text(1, folder); location.number(2, id); location.next();
    }
    transaction.commit();
    try { fw3::contacts::learn(contacts); } catch (const std::exception&) {}
}
int Store::import_archive(const fs::path& file) {
    if (!fs::is_regular_file(file)) throw std::runtime_error("Archive file does not exist");
    std::error_code equivalentError;
    if (fs::equivalent(file, fs::path(wide(sqlite3_db_filename(db_, "main"))), equivalentError))
        throw std::runtime_error("Choose an archive other than the current mailbox");
    auto original = open_archive_db(file,SQLITE_OPEN_READONLY);
    check(original.get(),sqlite3_exec(original.get(),"BEGIN",nullptr,nullptr,nullptr));
    const auto schema = archive_schema(original.get());
    Savepoint transaction(db_);
    int added = 0;
    const auto statement = std::string("SELECT l.folder,c.raw,m.unread,m.flagged,m.source,") +
        (schema == schemaVersion ? "c.raw_size" : "0") + " FROM locations l "
        "JOIN messages m ON m.id=l.id JOIN contents c ON c.id=m.id ORDER BY m.id";
    Query q(original.get(),statement.c_str());
    while (q.next()) {
        auto folder = q.text(0), raw = unpack_mail(q.blob_view(1),q.number(5)), source = q.text(4);
        if (!source.starts_with("pst:")) source = "archive:" + sha256(folder + '\n' + raw);
        Query existing(db_, "SELECT 1 FROM messages WHERE account='' AND source=?1");
        existing.text(1, source);
        if (existing.next()) continue;
        save(folder, raw, q.number(2) != 0, q.number(3) != 0, source);
        ++added;
    }
    Query folders(original.get(),"SELECT name FROM folders");
    while (folders.next()) create_folder(folders.text(0));
    transaction.commit();
    return added;
}
Id Store::import_message(const fs::path& path, std::string_view folder) {
    const auto extension = path.extension().wstring();
    const bool isMsg = _wcsicmp(extension.c_str(), L".msg") == 0;
    if (!isMsg && _wcsicmp(extension.c_str(), L".eml") != 0)
        throw std::runtime_error("Select an EML, MSG, or FW3 Mail archive");
    auto bytes = read_file(path);
    const auto source = (isMsg ? "msg:" : "eml:") + sha256(std::string(folder) + '\n' + sha256(bytes));
    bool unread = true;
    if (isMsg) bytes = read_msg(path, unread);
    const auto id = save(folder, bytes, unread, false, source);
    try {
        const auto message = row(id);
        auto contacts = fw3::contacts::parse(wide(message.sender));
        auto people = fw3::contacts::parse(wide(message.recipients));
        contacts.insert(contacts.end(),std::make_move_iterator(people.begin()),std::make_move_iterator(people.end()));
        fw3::contacts::learn(contacts);
    } catch (const std::exception&) {}
    return id;
}
}
