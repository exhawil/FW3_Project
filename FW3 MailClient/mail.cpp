#include "mail.hpp"
#include "file_history_match.hpp"
#include "Fw3Data.hpp"
#include "Fw3MailDate.hpp"
#include "Fw3MailContacts.hpp"
#include <bcrypt.h>
#include <compressapi.h>
#include <wincrypt.h>
#include <winsqlite/winsqlite3.h>
#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <cstdio>
#include <exception>
#if defined(_M_X64)
#include <emmintrin.h>
#include <bit>
#endif
#include <fstream>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <unordered_set>

namespace mail {
namespace {
constexpr int applicationId = 0x4657334d;
constexpr int legacySchemaVersion = 1;
constexpr int schemaVersion = 2;
constexpr size_t minPackedMessageBytes = 4096;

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
    if (raw.size() < minPackedMessageBytes || raw.size() > maxMessageBytes) return {};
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

class SqliteFailure : public std::runtime_error {
public:
    SqliteFailure(sqlite3* db,int code)
        : std::runtime_error(db ? sqlite3_errmsg(db) : sqlite3_errstr(code)), code_(code & 0xff) {}
    bool busy() const noexcept { return code_ == SQLITE_BUSY || code_ == SQLITE_LOCKED; }
    bool full() const noexcept { return code_ == SQLITE_FULL; }
private:
    int code_;
};

void check(sqlite3* db, int result) {
    if (result != SQLITE_OK && result != SQLITE_ROW && result != SQLITE_DONE)
        throw SqliteFailure(db,result);
}

constexpr unsigned char fold_ascii(unsigned char value) {
    // Match SQLite lower(): ASCII case folding, with other UTF-8 bytes left intact.
    return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

std::wstring unicode_case_needle(std::string_view query) {
    if (std::ranges::none_of(query,[](unsigned char ch) { return ch >= 0x80; })) return {};
    auto decoded = wide(query);
    std::vector<WORD> types(decoded.size());
    if (!GetStringTypeW(CT_CTYPE1,decoded.data(),static_cast<int>(decoded.size()),types.data())) return decoded;
    for (size_t i = 0; i < decoded.size(); ++i) {
        const auto ch = decoded[i];
        if (ch >= 0x80 && ((types[i] & (C1_UPPER | C1_LOWER)) || IS_HIGH_SURROGATE(ch))) return decoded;
    }
    return {};
}

std::string_view numeric_search_anchor(std::string_view query) {
    // Unicode case conversion preserves ASCII digits, so an entire digit run must be present.
    constexpr std::string_view digits = "0123456789";
    std::string_view longest;
    while (!query.empty()) {
        const auto first = query.find_first_of(digits);
        if (first == query.npos) break;
        query.remove_prefix(first);
        const auto end = query.find_first_not_of(digits);
        const auto run = query.substr(0,end);
        if (run.size() > longest.size()) longest = run;
        query.remove_prefix(run.size());
    }
    return longest.size() >= 3 ? longest : std::string_view{};
}

std::wstring_view fold_unicode_case(std::wstring_view value,std::wstring& buffer) {
    const auto length = static_cast<int>(value.size());
    if (buffer.size() < value.size()) buffer.resize(value.size());
    const auto map = [&](wchar_t* output,int capacity) {
        return LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,value.data(),length,output,capacity,nullptr,nullptr,0);
    };
    auto written = map(buffer.data(),static_cast<int>(buffer.size()));
    if (!written && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        const auto required = map(nullptr,0);
        if (required) {
            buffer.resize(required);
            written = map(buffer.data(),required);
        }
    }
    if (!written) throw std::runtime_error("Could not fold mail search text");
    const auto folded = std::span(buffer.data(),static_cast<size_t>(written));
    // Include alternate forms retained separately by Windows invariant lowercasing.
    std::ranges::replace(folded,L'\u03c2',L'\u03c3'); // Greek final sigma
    std::ranges::replace(folded,L'\u1e9e',L'\u00df'); // Capital sharp S
    return {folded.data(),folded.size()};
}

bool refines_search(std::string_view search,std::string_view previous) {
    if (!search.starts_with(previous)) return false;
    const auto current = unicode_case_needle(search);
    const auto older = unicode_case_needle(previous);
    if (current.empty() || older.empty()) return current.empty() && older.empty();
    std::wstring currentBuffer, olderBuffer;
    return fold_unicode_case(current,currentBuffer).starts_with(fold_unicode_case(older,olderBuffer));
}

class SearchPattern {
public:
    explicit SearchPattern(std::string_view text) : needle_(text),unicodeNeedle_(unicode_case_needle(text)) {
        if (!unicodeNeedle_.empty()) {
            unicodeNeedle_ = fold_unicode_case(unicodeNeedle_,folded_);
            requiresNonAscii_ = std::ranges::any_of(unicodeNeedle_,[](wchar_t value) { return value >= 0x80; });
            numericAnchor_ = numeric_search_anchor(text);
        }
        const auto length = needle_.size();
        shifts_.fill(length);
        for (size_t i = 0; i < length; ++i) {
            needle_[i] = static_cast<char>(fold_ascii(static_cast<unsigned char>(needle_[i])));
            asciiCase_ |= needle_[i] >= 'a' && needle_[i] <= 'z';
            if (i + 1 < length) shifts_[static_cast<unsigned char>(needle_[i])] = length - i - 1;
        }
    }

    bool occurs_in(std::string_view text) {
        if (!unicodeNeedle_.empty()) {
            if (text.empty()) return false;
            if (!numericAnchor_.empty() && text.find(numericAnchor_) == text.npos) return false;
            if (text.find(needle_) != text.npos) return true;
            if (requiresNonAscii_ && std::ranges::none_of(text,[](unsigned char value) { return value >= 0x80; }))
                return false;
            if (decoded_.size() < text.size()) decoded_.resize(text.size());
            const int count = MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),
                decoded_.data(),static_cast<int>(decoded_.size()));
            if (!count) throw std::runtime_error("Could not decode mail search text");
            const auto folded = fold_unicode_case({decoded_.data(),static_cast<size_t>(count)},folded_);
            return folded.find(unicodeNeedle_) != folded.npos;
        }
        // Korean text, numbers and punctuation are already exact UTF-8 needles.
        if (!asciiCase_) return text.find(needle_) != text.npos;
        const auto length = needle_.size();
        if (length == 1) {
            const auto ch = needle_.front();
            return text.find(ch) != text.npos || text.find(static_cast<char>(ch - ('a' - 'A'))) != text.npos;
        }
        if (text.size() < length) return false;
#if defined(_M_X64)
        // Filter 16 possible starts at once. Masking bit 5 can only introduce
        // false positives, so verify the complete candidate with the usual fold.
        if (length <= 16 && text.size() >= 96) {
            const auto mask = _mm_set1_epi8(0x20);
            const auto first = _mm_set1_epi8(static_cast<char>(needle_.front() | 0x20));
            const auto last = _mm_set1_epi8(static_cast<char>(needle_.back() | 0x20));
            const auto equal = [&](const char* ptr,__m128i expected) {
                const auto bytes = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr));
                return _mm_cmpeq_epi8(_mm_or_si128(bytes,mask),expected);
            };
            while (text.size() >= length + 15) {
                const auto possible = _mm_and_si128(equal(text.data(),first),equal(text.data()+length-1,last));
                auto bits = static_cast<unsigned>(_mm_movemask_epi8(possible));
                while (bits) {
                    const auto start = std::countr_zero(bits);
                    size_t i = 0;
                    while (i < length && fold_ascii(static_cast<unsigned char>(text[start+i])) ==
                           static_cast<unsigned char>(needle_[i])) ++i;
                    if (i == length) return true;
                    bits &= bits - 1;
                }
                text.remove_prefix(16);
            }
        }
#endif
        // Boyer–Moore–Horspool skips windows without building a lower-case copy of each message body.
        for (size_t end = length - 1; end < text.size();) {
            const auto last = fold_ascii(static_cast<unsigned char>(text[end]));
            if (last == static_cast<unsigned char>(needle_.back())) {
                auto remaining = length - 1;
                const auto start = end + 1 - length;
                while (remaining && fold_ascii(static_cast<unsigned char>(text[start + remaining - 1])) ==
                       static_cast<unsigned char>(needle_[remaining - 1])) --remaining;
                if (!remaining) return true;
            }
            end += shifts_[last];
        }
        return false;
    }

private:
    std::string needle_, numericAnchor_;
    std::wstring unicodeNeedle_, decoded_, folded_;
    bool requiresNonAscii_{}, asciiCase_{};
    std::array<size_t,256> shifts_;
};

void mail_contains(sqlite3_context* result,int,sqlite3_value** args) noexcept {
    if (sqlite3_value_type(args[0]) == SQLITE_NULL || sqlite3_value_type(args[1]) == SQLITE_NULL) return;
    const auto* text = reinterpret_cast<const char*>(sqlite3_value_text(args[0]));
    if (!text) { sqlite3_result_error_nomem(result); return; }
    const auto length = static_cast<size_t>(sqlite3_value_bytes(args[0]));
    auto* pattern = static_cast<SearchPattern*>(sqlite3_get_auxdata(result,1));
    try {
        if (pattern) {
            sqlite3_result_int(result,pattern->occurs_in({text,length}));
            return;
        }
        const auto* needle = reinterpret_cast<const char*>(sqlite3_value_text(args[1]));
        if (!needle) { sqlite3_result_error_nomem(result); return; }
        auto compiled = std::make_unique<SearchPattern>(
            std::string_view(needle,static_cast<size_t>(sqlite3_value_bytes(args[1]))));
        sqlite3_result_int(result,compiled->occurs_in({text,length}));
        sqlite3_set_auxdata(result,1,compiled.release(),[](void* data) { delete static_cast<SearchPattern*>(data); });
    } catch (const std::bad_alloc&) {
        sqlite3_result_error_nomem(result);
    } catch (const std::exception& error) {
        sqlite3_result_error(result,error.what(),-1);
    }
}

void register_search_function(sqlite3* db) {
    check(db,sqlite3_create_function_v2(db,"fw3_mail_contains",2,SQLITE_UTF8 | SQLITE_DETERMINISTIC,nullptr,
                                       mail_contains,nullptr,nullptr,nullptr));
}

class Query {
public:
    Query(sqlite3* db, const char* sql) : db_(db) {
        check(db_, sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr));
    }
    ~Query() { sqlite3_finalize(stmt_); }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    int columns() const { return sqlite3_column_count(stmt_); }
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
    bool is_null(int col) const { return sqlite3_column_type(stmt_,col) == SQLITE_NULL; }
    std::string_view text_view(int col) const {
        const auto* ptr = sqlite3_column_text(stmt_, col);
        return ptr ? std::string_view(reinterpret_cast<const char*>(ptr),sqlite3_column_bytes(stmt_,col)) : std::string_view{};
    }
    std::string text(int col) const { return std::string(text_view(col)); }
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

auto open_archive_db(const fs::path& path, int flags,int busyMs = 5000) {
    sqlite3* db{};
    const int result = sqlite3_open_v2(utf8(path.wstring()).c_str(),&db,flags,nullptr);
    std::unique_ptr<sqlite3,decltype(&sqlite3_close)> connection(db,sqlite3_close);
    check(db,result);
    check(db,sqlite3_busy_timeout(db,busyMs));
    check(db,sqlite3_db_config(db,SQLITE_DBCONFIG_TRUSTED_SCHEMA,0,nullptr));
    return connection;
}

struct PageCacheBudget {
    std::uint64_t maxMiB, totalMemoryDivisor, availableMemoryDivisor, mailboxDivisor;
};

std::optional<int> page_cache_limit(sqlite3* db,PageCacheBudget profile) {
    MEMORYSTATUSEX memory{sizeof(MEMORYSTATUSEX)};
    if (!GlobalMemoryStatusEx(&memory)) return std::nullopt;
    Query count(db,"PRAGMA main.page_count");
    Query size(db,"PRAGMA main.page_size");
    if (!count.next() || !size.next()) return std::nullopt;
    constexpr std::uint64_t MiB = 1024 * 1024;
    const auto mailboxBytes = std::uint64_t(count.number(0)) * std::uint64_t(size.number(0));
    const auto budget = std::min({
        profile.maxMiB * MiB,
        std::uint64_t(memory.ullTotalPhys) / profile.totalMemoryDivisor,
        std::uint64_t(memory.ullAvailPhys) / profile.availableMemoryDivisor,
        mailboxBytes / profile.mailboxDivisor
    });
    return static_cast<int>(std::max<std::uint64_t>(2,budget / MiB) * 1024);
}

Id archive_schema(sqlite3* db) {
    Query app(db,"PRAGMA application_id");
    Query version(db,"PRAGMA user_version");
    if (!app.next() || app.number(0) != applicationId || !version.next() || !supported_schema(version.number(0)))
        throw std::runtime_error("Unsupported FW3 Mail archive");
    return version.number(0);
}

bool has_legacy_search_index(sqlite3* db) {
    Query table(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='message_search'");
    return table.next();
}

void create_mail_search(sqlite3* db);
void rebuild_mail_search(sqlite3* db);

constexpr auto create_unread_index =
    "CREATE INDEX IF NOT EXISTS message_unread ON messages(id) WHERE unread=1";

bool has_unread_index(sqlite3* db) {
    Query index(db,"SELECT 1 FROM sqlite_master WHERE type='index' AND name='message_unread'");
    return index.next();
}

bool has_trash_origins(sqlite3* db) {
    Query q(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='trash_origins'");
    return q.next();
}

void remap_trash_origins(sqlite3* db,std::string_view from,std::string_view to,bool subtree) {
    Query q(db,subtree ? "UPDATE OR IGNORE trash_origins SET folder=?2||substr(folder,length(?1)+1) "
                        "WHERE folder=?1 OR (folder>=?1||'/' AND folder<?1||'0')"
                      : "UPDATE OR IGNORE trash_origins SET folder=?2 WHERE folder=?1");
    q.text(1,from);
    q.text(2,to);
    q.next();
}

void ensure_trash_origins(sqlite3* db) {
    check(db,sqlite3_exec(db,R"sql(CREATE TABLE IF NOT EXISTS trash_origins(
        id INTEGER NOT NULL,
        folder TEXT NOT NULL REFERENCES folders(name) ON DELETE CASCADE,
        trash_folder TEXT NOT NULL DEFAULT 'Trash' CHECK(trash_folder='Trash'),
        PRIMARY KEY(id,folder),
        FOREIGN KEY(trash_folder,id) REFERENCES locations(folder,id) ON DELETE CASCADE
    ) WITHOUT ROWID;
    CREATE INDEX IF NOT EXISTS trash_origins_folder ON trash_origins(folder);
    )sql",nullptr,nullptr,nullptr));
}

void record_trash_origins(sqlite3* db,Id id,std::string_view source = {}) {
    ensure_trash_origins(db);
    Query q(db,"INSERT OR IGNORE INTO trash_origins(id,folder) SELECT id,folder FROM locations "
               "WHERE id=?1 AND folder<>'Trash' AND (?2='' OR folder=?2)");
    q.number(1,id);
    q.text(2,source);
    q.next();
}

void bind_mail_content(Query& out,std::string_view raw,bool packedSchema,const std::optional<std::string>& prepacked = {}) {
    const auto computed = packedSchema && !prepacked ? pack_mail(raw) : std::string{};
    const auto& packed = prepacked ? *prepacked : computed;
    const bool usePacked = packedSchema && !packed.empty();
    out.blob(2,usePacked ? std::string_view(packed) : raw);
    if (packedSchema) out.number(3,usePacked ? static_cast<Id>(raw.size()) : 0);
}

class Savepoint {
public:
    explicit Savepoint(sqlite3* db,bool immediate = false)
        : db_(db), immediate_(immediate && sqlite3_get_autocommit(db)) {
        check(db_,sqlite3_exec(db_,immediate_ ? "BEGIN IMMEDIATE" : "SAVEPOINT mail_change",nullptr,nullptr,nullptr));
    }
    ~Savepoint() {
        if (active_) sqlite3_exec(db_,immediate_ ? "ROLLBACK" : "ROLLBACK TO mail_change; RELEASE mail_change",
                                  nullptr,nullptr,nullptr);
    }
    void commit() {
        check(db_,sqlite3_exec(db_,immediate_ ? "COMMIT" : "RELEASE mail_change",nullptr,nullptr,nullptr));
        active_ = false;
    }
private:
    sqlite3* db_;
    bool immediate_;
    bool active_ = true;
};

class FolderMutationCancellation {
public:
    FolderMutationCancellation(sqlite3* db,int busyMs,std::stop_token stop)
        : db_(db), busyMs_(busyMs), stop_(stop) {
        check();
        if (!stop_.stop_possible()) return;
        sqlite3_progress_handler(db_,1000,[](void* context) {
            return static_cast<int>(static_cast<FolderMutationCancellation*>(context)->stop_.stop_requested());
        },this);
        sqlite3_busy_handler(db_,[](void* context,int attempts) {
            auto& operation = *static_cast<FolderMutationCancellation*>(context);
            if (!attempts) operation.busySince_ = GetTickCount64();
            const auto elapsed = GetTickCount64() - operation.busySince_;
            if (operation.stop_.stop_requested() || elapsed >= static_cast<ULONGLONG>(operation.busyMs_)) return 0;
            Sleep(static_cast<DWORD>(std::min<ULONGLONG>(10,operation.busyMs_ - elapsed)));
            return operation.stop_.stop_requested() ? 0 : 1;
        },this);
    }
    ~FolderMutationCancellation() {
        if (!stop_.stop_possible()) return;
        sqlite3_progress_handler(db_,0,nullptr,nullptr);
        sqlite3_busy_timeout(db_,busyMs_);
    }
    void check() const {
        if (stop_.stop_requested()) throw std::runtime_error("폴더 변경을 취소했습니다.");
    }
private:
    sqlite3* db_;
    int busyMs_;
    std::stop_token stop_;
    ULONGLONG busySince_{};
};

struct NoBusyWait {
    sqlite3* db;
    int previousTimeout;
    NoBusyWait(sqlite3* connection,int timeout) : db(connection), previousTimeout(timeout) {
        sqlite3_busy_timeout(db,0);
    }
    ~NoBusyWait() { sqlite3_busy_timeout(db,previousTimeout); }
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
void write_file(const fs::path& path, std::string_view bytes, bool replace, std::stop_token stop) {
    constexpr auto cancelled = "파일 저장을 취소했습니다.";
    if (stop.stop_requested()) throw std::runtime_error(cancelled);
    if (bytes.size() > MAXDWORD) throw std::length_error("저장할 파일이 너무 큽니다.");
    const auto fail = [](DWORD error,const char* operation) {
        switch (error) {
        case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL:
            throw std::runtime_error("디스크 여유 공간이 부족해 파일을 저장할 수 없습니다.");
        case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION:
            throw std::runtime_error("다른 프로그램에서 파일을 사용하고 있습니다.");
        case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT:
            throw std::runtime_error("대상 파일 또는 폴더에 쓰기 권한이 없습니다.");
        case ERROR_PATH_NOT_FOUND:
            throw std::runtime_error("저장할 폴더를 찾을 수 없습니다.");
        default:
            throw std::runtime_error(std::string(operation) + " (Windows 오류 " + std::to_string(error) + ")");
        }
    };
    const auto temporary = path.parent_path() / (L".fw3-" + wide(random_hex(12)) + L".tmp");
    const auto file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) fail(GetLastError(),"저장할 임시 파일을 만들 수 없습니다.");
    const size_t block = stop.stop_possible() ? 1024 * 1024 : MAXDWORD;
    DWORD writeError{};
    while (!bytes.empty() && !stop.stop_requested()) {
        const auto length = static_cast<DWORD>(std::min(bytes.size(),block));
        DWORD count{};
        if (!WriteFile(file,bytes.data(),length,&count,nullptr)) {
            writeError = GetLastError();
            break;
        }
        if (count != length) {
            writeError = ERROR_WRITE_FAULT;
            break;
        }
        bytes.remove_prefix(length);
    }
    if (!writeError && !stop.stop_requested() && !FlushFileBuffers(file)) writeError = GetLastError();
    if (!CloseHandle(file) && !writeError) writeError = GetLastError();
    if (stop.stop_requested()) {
        DeleteFileW(temporary.c_str());
        throw std::runtime_error(cancelled);
    }
    if (!writeError && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
        return;
    auto error = writeError ? writeError : GetLastError();
    DeleteFileW(temporary.c_str());
    if (!writeError && (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS))
        throw std::system_error(static_cast<int>(error),std::system_category(),"Output file already exists");
    if (!writeError && replace && error == ERROR_ACCESS_DENIED) {
        // A replace can report access denied when an open destination blocks deletion.
        const auto target = CreateFileW(path.c_str(),DELETE,FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (target != INVALID_HANDLE_VALUE) CloseHandle(target);
        else if (GetLastError() == ERROR_SHARING_VIOLATION) error = ERROR_SHARING_VIOLATION;
    }
    fail(error,"파일을 저장할 수 없습니다.");
}

std::wstring safe_filename(std::wstring name,const wchar_t* fallback) {
    for (auto& ch : name)
        if (ch < 32 || wcschr(L"<>:\"/\\|?*",ch)) ch = L'_';
    constexpr size_t limit = 220;
    if (name.size() > limit) {
        const auto dot = name.find_last_of(L'.');
        const auto extension = dot != name.npos && name.size()-dot <= 24 ? name.substr(dot) : std::wstring{};
        name.resize(limit-extension.size());
        if (IS_HIGH_SURROGATE(name.back())) name.pop_back();
        name += extension;
    }
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
    if (name.empty()) return fallback;
    const auto base = name.substr(0,name.find(L'.'));
    const auto stem = base.substr(0,base.find_last_not_of(L' ')+1);
    for (const auto reserved : {L"CON",L"PRN",L"AUX",L"NUL",L"CONIN$",L"CONOUT$"})
        if (_wcsicmp(stem.c_str(),reserved) == 0) return L"_" + name;
    if (stem.size() == 4 && (_wcsnicmp(stem.c_str(),L"COM",3) == 0 || _wcsnicmp(stem.c_str(),L"LPT",3) == 0) &&
        wcschr(L"123456789\u00b9\u00b2\u00b3",stem.back()))
        name.insert(name.begin(),L'_');
    return name;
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
    // Four encoded characters produce at most three bytes. Allow the final
    // incomplete group and let Crypt32 validate and report the exact length.
    if (bytes.size() > MAXDWORD) throw std::runtime_error("Invalid base64");
    DWORD length = static_cast<DWORD>(((bytes.size()+3)/4)*3);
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

std::optional<ArchiveIdentity> archive_identity(HANDLE handle) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle,&info) || (!info.nFileIndexHigh && !info.nFileIndexLow)) return {};
    return ArchiveIdentity{info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow};
}

std::optional<ArchiveIdentity> archive_identity(const fs::path& path) {
    const auto handle = CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    const auto identity = archive_identity(handle);
    CloseHandle(handle);
    return identity;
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

std::wstring read_only_setting(const fs::path& path) {
    auto key = fs::absolute(path).lexically_normal().make_preferred().native();
    CharLowerBuffW(key.data(),static_cast<DWORD>(key.size()));
    return L"MailboxReadOnly-" + wide(sha256(utf8(key)));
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

std::wstring mailbox_label_setting(const fs::path& path) {
    return L"MailboxLabel-" + wide(sha256(utf8(path.lexically_normal().native())));
}

std::wstring read_mailbox_label(const fs::path& path) {
    return read_store_setting(mailbox_label_setting(path).c_str());
}

bool store_is_read_only(const fs::path& path) {
    if (path.empty()) return false;
    DWORD value{}, bytes = sizeof(value);
    return fw3::data::read(L"FW3 MailClient",read_only_setting(path).c_str(),&value,bytes) &&
           bytes == sizeof(value) && value == 1;
}

void set_store_read_only(const fs::path& path,bool readOnly) {
    const MailboxSettingsLock lock;
    const auto primary = default_store_path();
    const auto paths = connected_store_paths();
    if (same_store_path(path,primary) || std::ranges::none_of(paths,[&](const auto& connected) {
            return same_store_path(connected,path);
        })) throw std::runtime_error("연결된 추가 사서함만 읽기 전용으로 설정할 수 있습니다.");
    const DWORD value = readOnly ? 1 : 0;
    if (!fw3::data::write(L"FW3 MailClient",read_only_setting(path).c_str(),&value,sizeof(value)))
        throw std::runtime_error("읽기 전용 설정을 저장할 수 없습니다.");
}

fs::path default_store_path() {
    const auto usable = [](const fs::path& path,bool allowNew) {
        if (store_is_read_only(path)) return false;
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const auto error = GetLastError();
            return allowNew && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
        }
        if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) return false;
        try {
            auto db = open_archive_db(path,SQLITE_OPEN_READONLY,25);
            archive_schema(db.get());
            Query schema(db.get(),"SELECT m.id,c.raw,f.name,l.folder FROM messages m,contents c,folders f,locations l LIMIT 0");
            return true;
        } catch (const SqliteFailure& error) {
            // A short-lived writer should not change which mailbox receives drafts and new mail.
            return error.busy();
        } catch (const std::runtime_error&) {
            return false;
        }
    };
    for (const auto& path : connected_store_paths())
        if (usable(path,false)) return path;
    for (const auto name : {L"mail.fw3mail",L"mail-default.fw3mail"}) {
        const auto path = data_directory() / name;
        if (usable(path,true)) return path;
    }
    throw std::runtime_error("기본 사서함을 열거나 새로 만들 수 없습니다. 사서함의 파일과 접근 권한을 확인하세요.");
}

fs::path google_store_path(std::string_view account) {
    return data_directory() / L"Google Mail" / wide(sha256(account) + ".fw3mail");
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

MailboxSettingsLock::MailboxSettingsLock()
    : mutex_(CreateMutexW(nullptr,FALSE,L"Local\\FW3.MailClient.ConnectedMailboxes")) {
    if (!mutex_) throw std::runtime_error("사서함 목록을 열 수 없습니다.");
    const auto status = WaitForSingleObject(mutex_,0);
    if (status == WAIT_OBJECT_0 || status == WAIT_ABANDONED) return;
    CloseHandle(mutex_);
    throw std::runtime_error("다른 창에서 사서함 목록을 변경 중입니다. 잠시 후 다시 시도하세요.");
}

MailboxSettingsLock::~MailboxSettingsLock() {
    ReleaseMutex(mutex_);
    CloseHandle(mutex_);
}

void set_default_store_path(const fs::path& path) {
    const MailboxSettingsLock lock;
    if (store_is_read_only(path)) throw std::runtime_error("읽기 전용을 해제한 뒤 기본 사서함으로 지정하세요.");
    const Store verified(path,true,250);
    auto paths = connected_store_paths();
    const auto selected = std::ranges::find_if(paths,[&](const auto& entry) { return same_store_path(entry,path); });
    if (selected == paths.end()) throw std::runtime_error("먼저 사서함 파일을 연결하세요.");
    if (selected == paths.begin()) return;
    std::rotate(paths.begin(),selected,selected + 1);
    save_connected_store_paths(paths);
}

void delete_store_file(const fs::path& path) {
    if (store_is_read_only(path)) throw std::runtime_error("읽기 전용 사서함은 삭제할 수 없습니다.");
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

StoreStorageInfo store_storage_info(const fs::path& path) {
    // Opening even a read-only SQLite snapshot can create the shared-memory sidecar.
    const auto bytes = [](const fs::path& file,bool sidecar) -> std::optional<Id> {
        std::error_code error;
        const auto size = fs::file_size(file,error);
        if (!error && size <= INT64_MAX) return static_cast<Id>(size);
        if (sidecar && error == std::errc::no_such_file_or_directory) return 0;
        return std::nullopt;
    };
    const auto main = bytes(path,false);
    const auto wal = bytes(path.native()+L"-wal",true);
    const auto shared = bytes(path.native()+L"-shm",true);
    const auto rollback = bytes(path.native()+L"-journal",true);
    const auto disk = main && wal && shared && rollback ?
        std::optional<Id>{*main+*wal+*shared+*rollback} : std::nullopt;
    auto db = open_archive_db(path,SQLITE_OPEN_READONLY);
    check(db.get(),sqlite3_exec(db.get(),"BEGIN",nullptr,nullptr,nullptr));
    const auto schema = archive_schema(db.get());
    Query pageSize(db.get(),"PRAGMA page_size");
    Query pageCount(db.get(),"PRAGMA page_count");
    Query freePages(db.get(),"PRAGMA freelist_count");
    pageSize.next();
    pageCount.next();
    freePages.next();
    return {pageSize.number(0) * pageCount.number(0),pageSize.number(0) * freePages.number(0),
            schema == schemaVersion,disk,wal,main};
}

void compact_store_file(const fs::path& source, const fs::path& output,std::stop_token stop,
                        const std::function<void(CompactProgress)>& progress) try {
    const auto cancel_if_requested = [&] {
        if (stop.stop_requested()) throw std::runtime_error("사서함 압축을 취소했습니다.");
    };
    const auto report = [&](CompactStage stage,Id completed = 0,Id total = 0) {
        if (progress) progress({stage,completed,total});
        cancel_if_requested();
    };
    const auto watch = [&](sqlite3* db) {
        sqlite3_progress_handler(db,1000,[](void* token) {
            return static_cast<std::stop_token*>(token)->stop_requested() ? 1 : 0;
        },&stop);
    };
    const auto vacuum_into = [&](sqlite3* db,const fs::path& destination,CompactStage stage) {
        struct CopyProgress {
            const fs::path& destination;
            const std::function<void(CompactProgress)>& update;
            const std::stop_token& stop;
            CompactStage stage;
            ULONGLONG nextPoll{};
            Id lastBytes{};
            std::exception_ptr error;
        } state{destination,progress,stop,stage};
        struct RestoreWatch {
            sqlite3* db;
            const decltype(watch)& apply;
            ~RestoreWatch() { apply(db); }
        } restore{db,watch};
        if (progress) {
            sqlite3_progress_handler(db,1000,[](void* context) noexcept {
                auto& copy = *static_cast<CopyProgress*>(context);
                if (copy.stop.stop_requested()) return 1;
                const auto now = GetTickCount64();
                if (now < copy.nextPoll) return 0;
                copy.nextPoll = now + 250;
                WIN32_FILE_ATTRIBUTE_DATA info{};
                if (!GetFileAttributesExW(copy.destination.c_str(),GetFileExInfoStandard,&info)) return 0;
                const auto bytes = static_cast<Id>((std::uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow);
                if (bytes <= copy.lastBytes) return 0;
                copy.lastBytes = bytes;
                try { copy.update({copy.stage,0,0,bytes}); }
                catch (...) {
                    copy.error = std::current_exception();
                    return 1;
                }
                return 0;
            },&state);
        }
        try {
            Query vacuum(db,"VACUUM main INTO ?1");
            vacuum.text(1,utf8(fs::absolute(destination).native()));
            vacuum.next();
        } catch (...) {
            if (state.error) std::rethrow_exception(state.error);
            throw;
        }
    };
    cancel_if_requested();
    if (fs::exists(output)) throw std::runtime_error("Choose a new path for the compacted mailbox");
    // Windows limits each component to 255 UTF-16 units. SQLite also needs the -journal sidecar.
    constexpr size_t maxMailboxFilename = 255 - std::wstring_view(L"-journal").size();
    if (output.filename().native().size() > maxMailboxFilename)
        throw std::runtime_error("사서함 파일 이름이 너무 깁니다. 파일 이름을 줄여 주세요.");
    const auto temporary = output.parent_path() / (L".fw3compact-" + wide(random_hex(8)) + L".tmp");
    struct Temporary {
        const fs::path& path;
        bool owned{};
        ~Temporary() { if (owned) DeleteFileW(path.c_str()); }
    } cleanup{temporary};
    auto original = open_archive_db(source,SQLITE_OPEN_READONLY);
    const auto schema = archive_schema(original.get());
    const bool likelyUpgrade = schema != schemaVersion || has_legacy_search_index(original.get());
    const auto staging = CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                                     FILE_ATTRIBUTE_NORMAL,nullptr);
    if (staging == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not create the compacted mailbox staging file");
    cleanup.owned = true;
    CloseHandle(staging);
    // Both formats can start with a consistent copy containing only the live pages.
    report(likelyUpgrade ? CompactStage::copying : CompactStage::rebuilding);
    {
        watch(original.get());
        // A legacy copy will free pages when it replaces raw bodies or the old search index.
        // Set the page map for VACUUM INTO so those pages can be reclaimed without a second copy.
        if (likelyUpgrade) {
            const bool needsPageMap = [&] {
                Query mode(original.get(),"PRAGMA main.auto_vacuum");
                return mode.next() && mode.number(0) == 0;
            }();
            if (needsPageMap)
                check(original.get(),sqlite3_exec(original.get(),"PRAGMA main.auto_vacuum=INCREMENTAL",nullptr,nullptr,nullptr));
        }
        vacuum_into(original.get(),temporary,likelyUpgrade ? CompactStage::copying : CompactStage::rebuilding);
    }
    original.reset();
    const auto rebuilt = fs::path(temporary.native() + L".rebuild");
    Temporary rebuiltCleanup{rebuilt};
    {
        auto copy = open_archive_db(temporary,SQLITE_OPEN_READWRITE);
        watch(copy.get());
        const auto exec_copy = [&](const char* sql) {
            check(copy.get(),sqlite3_exec(copy.get(),sql,nullptr,nullptr,nullptr));
        };
        const bool upgradeSearch = has_legacy_search_index(copy.get());
        const bool upgradeContents = archive_schema(copy.get()) != schemaVersion;
        if (upgradeSearch || upgradeContents) {
            // Keep pages being rewritten and relocated in the staging cache while memory permits.
            constexpr PageCacheBudget conversionCache{128,128,32,4};
            if (const auto limit = page_cache_limit(copy.get(),conversionCache))
                exec_copy(("PRAGMA main.cache_size=-" + std::to_string(*limit)).c_str());
            exec_copy("PRAGMA journal_mode=OFF");
            // FULL already has the page map. Switch only the staging file to
            // incremental reclamation so the upgrade never needs to VACUUM it again.
            bool fullAutoVacuum{};
            {
                Query mode(copy.get(),"PRAGMA main.auto_vacuum");
                fullAutoVacuum = mode.next() && mode.number(0) == 1;
            }
            if (fullAutoVacuum) exec_copy("PRAGMA main.auto_vacuum=INCREMENTAL");
        }
        bool packedAny = false;
        if (upgradeContents) {
            report(CompactStage::compressing);
            check(copy.get(),sqlite3_db_config(copy.get(),SQLITE_DBCONFIG_ENABLE_TRIGGER,0,nullptr));
            exec_copy("BEGIN; ALTER TABLE contents ADD COLUMN raw_size INTEGER NOT NULL DEFAULT 0;");
            Query next(copy.get(),"SELECT id,raw FROM contents WHERE id>?1 AND length(raw) BETWEEN ?2 AND ?3 "
                                  "ORDER BY id");
            next.number(2,minPackedMessageBytes);
            next.number(3,maxMessageBytes);
            Query update(copy.get(),"UPDATE contents SET raw=?2,raw_size=?3 WHERE id=?1");
            Id after = std::numeric_limits<Id>::min();
            Id processed{}, reported{};
            auto nextReport = std::chrono::steady_clock::now();
            struct MessageToPack { Id id; std::string raw, packed; };
            constexpr size_t batchBytes = 16*1024*1024, batchMessages = 32;
            const auto workers = std::clamp(std::thread::hardware_concurrency()/2,1u,4u);
            std::vector<MessageToPack> batch;
            batch.reserve(batchMessages);
            for (;;) {
                cancel_if_requested();
                batch.clear();
                size_t bytes{};
                next.number(1,after);
                while (batch.size() < batchMessages && bytes < batchBytes && next.next()) {
                    cancel_if_requested();
                    const auto raw = next.blob_view(1);
                    if (!batch.empty() && raw.size() > batchBytes - bytes) break;
                    after = next.number(0);
                    bytes += raw.size();
                    batch.push_back({after,std::string(raw),{}});
                }
                next.reset();
                if (batch.empty()) break;

                // SQLite reads and writes stay on this thread. Workers only compress owned MIME bytes.
                std::atomic<size_t> item{};
                const auto compress = [&] {
                    while (!stop.stop_requested()) {
                        const auto index = item.fetch_add(1,std::memory_order_relaxed);
                        if (index >= batch.size()) break;
                        auto& row = batch[index];
                        row.packed = pack_mail(row.raw);
                    }
                };
                std::array<std::future<void>,3> tasks;
                if (bytes >= 1024*1024 && batch.size() >= 4) {
                    for (unsigned i = 1; i < workers; ++i)
                        tasks[i-1] = std::async(std::launch::async,compress);
                }
                compress();
                for (auto& task : tasks)
                    if (task.valid()) task.get();
                for (const auto& row : batch) {
                    cancel_if_requested();
                    if (progress) {
                        ++processed;
                        const auto now = std::chrono::steady_clock::now();
                        if (now >= nextReport) {
                            report(CompactStage::compressing,processed);
                            reported = processed;
                            nextReport = now + std::chrono::milliseconds(250);
                        }
                    }
                    if (row.packed.empty()) continue;
                    update.number(1,row.id);
                    update.blob(2,row.packed);
                    update.number(3,static_cast<Id>(row.raw.size()));
                    update.next();
                    update.reset();
                    packedAny = true;
                }
            }
            if (reported != processed) report(CompactStage::compressing,processed);
            exec_copy("PRAGMA user_version=2; COMMIT;");
            check(copy.get(),sqlite3_db_config(copy.get(),SQLITE_DBCONFIG_ENABLE_TRIGGER,1,nullptr));
        }
        if (upgradeSearch) {
            report(CompactStage::indexing);
            Savepoint transaction(copy.get());
            rebuild_mail_search(copy.get());
            transaction.commit();
        }
        if (packedAny || upgradeSearch) {
            report(CompactStage::rebuilding);
            const bool incremental = [&] {
                Query mode(copy.get(),"PRAGMA main.auto_vacuum");
                return mode.next() && mode.number(0) == 2;
            }();
            if (incremental) {
                const auto read_pragma = [&](const char* sql) {
                    Query query(copy.get(),sql);
                    return query.next() ? query.number(0) : Id{};
                };
                const auto available = read_pragma("PRAGMA main.freelist_count");
                const auto live = read_pragma("PRAGMA main.page_count") - available;
                const auto pageBytes = read_pragma("PRAGMA main.page_size");
                std::error_code spaceError;
                const auto extraSpace = live > 0 && available >= live
                    ? fs::space(fs::absolute(temporary).parent_path(),spaceError).available : 0;
                // When most pages are free, rebuilding only the live data can avoid moving and
                // writing the same pages repeatedly. Leave room for the copy and SQLite's sorting.
                if (pageBytes > 0 && live > 0 && !spaceError &&
                    extraSpace / static_cast<std::uint64_t>(pageBytes) / 2 >= static_cast<std::uint64_t>(live)) {
                    const auto target = CreateFileW(rebuilt.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
                                                    FILE_ATTRIBUTE_NORMAL,nullptr);
                    if (target == INVALID_HANDLE_VALUE)
                        throw std::runtime_error("Could not create the mailbox rebuild file");
                    rebuiltCleanup.owned = true;
                    CloseHandle(target);
                    vacuum_into(copy.get(),rebuilt,CompactStage::rebuilding);
                    report(CompactStage::rebuilding,available,available);
                } else if (available && progress) {
                    Query vacuum(copy.get(),"PRAGMA main.incremental_vacuum");
                    Id reclaimed{};
                    // SQLite yields once per vacuum iteration. Sample the clock in batches.
                    auto nextReport = std::chrono::steady_clock::now();
                    while (vacuum.next()) {
                        if (++reclaimed % 256 != 0) continue;
                        const auto now = std::chrono::steady_clock::now();
                        if (now >= nextReport) {
                            report(CompactStage::rebuilding,std::min(reclaimed,available),available);
                            nextReport = now + std::chrono::milliseconds(250);
                        }
                    }
                    report(CompactStage::rebuilding,available,available);
                } else if (available) {
                    exec_copy("PRAGMA main.incremental_vacuum;");
                }
            } else exec_copy("VACUUM;");
        }
        if ((upgradeSearch || upgradeContents) && !rebuiltCleanup.owned) exec_copy("PRAGMA journal_mode=DELETE;");
    }
    auto& ready = rebuiltCleanup.owned ? rebuiltCleanup : cleanup;
    report(CompactStage::publishing);
    const HANDLE file = CreateFileW(ready.path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,
                                    nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not open the compacted mailbox for flushing");
    const auto flushed = FlushFileBuffers(file);
    CloseHandle(file);
    if (!flushed) throw std::runtime_error("Could not flush the compacted mailbox to disk");
    cancel_if_requested();
    if (!MoveFileExW(ready.path.c_str(),output.c_str(),MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Could not publish the compacted mailbox");
    ready.owned = false;
} catch (const SqliteFailure& error) {
    if (stop.stop_requested()) throw std::runtime_error("사서함 압축을 취소했습니다.");
    if (error.full()) throw std::runtime_error("디스크 여유 공간이 부족해 사서함 사본을 만들지 못했습니다.");
    throw;
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("사서함 압축을 취소했습니다.");
    throw;
}

StorageConversion convert_store_storage(const fs::path& source,std::stop_token stop,
                                       const std::function<void(CompactProgress)>& progress) {
    using File = std::unique_ptr<void,decltype(&CloseHandle)>;
    const auto path = fs::absolute(source).lexically_normal();
    if (store_is_read_only(path)) throw std::runtime_error("읽기 전용 사서함은 변환할 수 없습니다.");
    const auto cancelled = [&] {
        if (stop.stop_requested()) throw std::runtime_error("사서함 변환을 취소했습니다.");
    };
    const auto lock = [&] {
        // SQLite must not open the source between the final check and the rename.
        const auto handle = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                                        FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            throw std::system_error(GetLastError(),std::system_category(),"Could not lock the mailbox");
        return File(handle,CloseHandle);
    };
    const auto stamp = [](HANDLE file) {
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file,&info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            throw std::runtime_error("이 경로의 사서함 파일은 직접 변환할 수 없습니다.");
        return std::array{info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow,
            info.ftLastWriteTime.dwHighDateTime,info.ftLastWriteTime.dwLowDateTime,info.nFileSizeHigh,info.nFileSizeLow};
    };
    const auto check_sidecars = [&](bool clean) {
        for (const auto suffix : {L"-journal",L"-wal",L"-shm"}) {
            auto sidecar = path;
            sidecar += suffix;
            std::error_code error;
            const auto bytes = fs::file_size(sidecar,error);
            if (error == std::errc::no_such_file_or_directory) continue;
            if (error) throw std::system_error(error,"Could not check the mailbox journal");
            if (bytes && std::wstring_view(suffix) != L"-shm")
                throw std::runtime_error("사서함에 복구할 작업 기록이 있습니다. 메일 앱에서 사서함을 열었다가 정상 종료한 뒤 다시 시도하세요.");
            if (clean) fs::remove(sidecar);
        }
    };
    cancelled();
    auto sourceLock = lock();
    const auto original = stamp(sourceLock.get());
    check_sidecars(false);
    sourceLock.reset();
    const auto info = store_storage_info(path);
    if (info.compressedFormat) throw std::runtime_error("이미 무손실 압축 저장 형식인 사서함입니다.");
    const auto nonce = wide(random_hex(8));
    const auto stage = path.parent_path() / (L".fw3storage-" + nonce + L".tmp");
    const auto backup = path.parent_path() / (L"FW3-legacy-" + nonce + L".fw3mail");
    struct Staging {
        const fs::path& path;
        bool owned{};
        ~Staging() { if (owned) DeleteFileW(path.c_str()); }
    } staging{stage};
    compact_store_file(path,stage,stop,progress);
    staging.owned = true;
    const auto after = static_cast<Id>(fs::file_size(stage));
    StorageConversion result{info.mainBytes.value_or(info.databaseBytes),after,backup};
    cancelled();
    sourceLock = lock();
    if (stamp(sourceLock.get()) != original)
        throw std::runtime_error("변환하는 동안 원본 사서함이 변경되었습니다. 다시 시도하세요.");
    check_sidecars(true);
    const auto stagedHandle = CreateFileW(stage.c_str(),DELETE | WRITE_DAC,FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (stagedHandle == INVALID_HANDLE_VALUE)
        throw std::system_error(GetLastError(),std::system_category(),"Could not open the staged mailbox");
    const File ready(stagedHandle,CloseHandle);
    DWORD securityBytes{};
    GetKernelObjectSecurity(sourceLock.get(),DACL_SECURITY_INFORMATION,nullptr,0,&securityBytes);
    if (!securityBytes)
        throw std::system_error(GetLastError(),std::system_category(),"Could not inspect mailbox permissions");
    const auto security = std::make_unique<std::byte[]>(securityBytes);
    if (!GetKernelObjectSecurity(sourceLock.get(),DACL_SECURITY_INFORMATION,security.get(),securityBytes,&securityBytes) ||
        !SetKernelObjectSecurity(ready.get(),DACL_SECURITY_INFORMATION,security.get()))
        throw std::system_error(GetLastError(),std::system_category(),"Could not preserve mailbox permissions");
    const auto pathBytes = path.native().size() * sizeof(wchar_t);
    const auto renameBytes = offsetof(FILE_RENAME_INFO,FileName) + pathBytes + sizeof(wchar_t);
    const auto renameBuffer = std::make_unique<std::byte[]>(renameBytes);
    auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(renameBuffer.get());
    // POSIX replacement permits replacing the path while our source handle is held open.
    constexpr DWORD replaceExisting = 1, posixReplacement = 2;
    rename->Flags = replaceExisting | posixReplacement;
    rename->FileNameLength = static_cast<DWORD>(pathBytes);
    std::copy(path.native().begin(),path.native().end(),rename->FileName);
    rename->FileName[path.native().size()] = L'\0';
    cancelled();
    if (!CreateHardLinkW(backup.c_str(),path.c_str(),nullptr))
        throw std::system_error(GetLastError(),std::system_category(),"Could not preserve the original mailbox");
    if (!SetFileInformationByHandle(ready.get(),FileRenameInfoEx,rename,static_cast<DWORD>(renameBytes))) {
        const auto error = GetLastError();
        DeleteFileW(backup.c_str());
        throw std::system_error(error,std::system_category(),"Could not replace the mailbox");
    }
    staging.owned = false;
    return result;
}

Store::Store(fs::path file,bool existingOnly,int busyMs,CacheUse cacheUse,OpenMode mode) : busyMs_(busyMs) {
    const bool staging = mode == OpenMode::newStagingArchive;
    if (staging && (file.empty() || existingOnly))
        throw std::invalid_argument("Staging requires a new archive path");
    if (file.empty()) file = default_store_path();
    const bool readOnly = mode == OpenMode::readOnly || (!staging && store_is_read_only(file));
    if (!readOnly && !existingOnly && file.has_parent_path()) fs::create_directories(file.parent_path());
    try {
        const int access = readOnly ? SQLITE_OPEN_READONLY : (SQLITE_OPEN_READWRITE | (existingOnly ? 0 : SQLITE_OPEN_CREATE));
        check(db_, sqlite3_open_v2(utf8(file.wstring()).c_str(), &db_,
                                  access | SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_URI,nullptr));
        check(db_, sqlite3_busy_timeout(db_,busyMs));
        register_search_function(db_);
        sqlite3_db_config(db_, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, nullptr);
        if (readOnly) {
            packedContents_ = archive_schema(db_) == schemaVersion;
            adjust_cache(cacheUse);
            return;
        }
        {
            Query app(db_, "PRAGMA application_id");
            Query version(db_, "PRAGMA user_version");
            app.next();
            version.next();
            if (staging && (app.number(0) || version.number(0)))
                throw std::invalid_argument("A staging archive cannot replace an existing mailbox");
            if (app.number(0) && (app.number(0) != applicationId || !supported_schema(version.number(0))))
                throw std::runtime_error("Unsupported FW3 Mail archive");
            if (!app.number(0)) {
                if (existingOnly) throw std::runtime_error("FW3 Mail 사서함 파일을 선택하세요.");
                Query tables(db_, "SELECT count(*) FROM sqlite_master");
                if (tables.next() && tables.number(0)) throw std::runtime_error("Not an FW3 Mail archive");
            }
        }
        if (staging) {
            // The caller discards this entire archive on failure and flushes it before publishing.
            exec("PRAGMA foreign_keys=ON; PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF;");
        } else {
            exec("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL;"
                 "PRAGMA journal_size_limit=8388608;");
        }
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
                PRAGMA application_id=1180119885; PRAGMA user_version=2;)sql");
            exec(create_unread_index);
            if (!staging) {
                try {
                    Savepoint index(db_);
                    create_mail_search(db_);
                    index.commit();
                } catch (const SqliteFailure& error) {
                    const std::string_view reason(error.what());
                    if (reason != "no such module: fts5" && reason != "no such tokenizer: trigram") throw;
                }
            }
            commit();
        }
        adjust_cache(cacheUse);
    } catch (...) { sqlite3_close(db_); throw; }
}
Store::~Store() { sqlite3_close(db_); }
bool Store::is_read_only() const noexcept { return sqlite3_db_readonly(db_,"main") == 1; }
void Store::exec(const char* sql) const { check(db_, sqlite3_exec(db_, sql, nullptr, nullptr, nullptr)); }
void Store::begin() {
    if (is_read_only()) throw std::runtime_error("읽기 전용 사서함은 변경할 수 없습니다.");
    exec("BEGIN IMMEDIATE");
}
void Store::begin_read() const { exec("BEGIN"); }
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

bool Store::has_normalized_pst_folders() const {
    Query marker(db_, "SELECT 1 FROM sqlite_master WHERE type='table' AND name='fw3_pst_root_folders'");
    return marker.next();
}

bool Store::normalize_pst_folders() {
    Savepoint transaction(db_);
    if (has_normalized_pst_folders()) return false;

    std::map<std::string, bool, std::less<>> folders;
    {
        Query q(db_, "SELECT name,EXISTS(SELECT 1 FROM locations WHERE folder=folders.name) FROM folders");
        while (q.next()) folders.emplace(q.text(0),q.number(1) != 0);
    }

    constexpr std::string_view pstPrefix = "PST/";
    auto first = folders.lower_bound(pstPrefix);
    if (first == folders.end() || !first->first.starts_with(pstPrefix)) return false;
    const auto archiveRoot = first->first.substr(0,first->first.find('/',pstPrefix.size()));
    if (archiveRoot.size() == pstPrefix.size() || !folders.contains(archiveRoot)) return false;
    const auto childPrefix = archiveRoot + '/';
    for (auto it = first; it != folders.end() && it->first.starts_with(pstPrefix); ++it) {
        if (it->first != archiveRoot && !it->first.starts_with(childPrefix))
            throw std::runtime_error("PST 원본이 여러 개 들어 있는 사서함은 교정할 수 없습니다.");
    }

    std::unordered_set<std::string_view> emptyDefaults;
    for (const auto name : {inbox,drafts,sent,archive,trash}) {
        const auto root = folders.find(name);
        if (root == folders.end() || root->second) continue;
        const auto prefix = std::string(name) + '/';
        const auto descendant = folders.lower_bound(prefix);
        if (descendant == folders.end() || !descendant->first.starts_with(prefix)) emptyDefaults.insert(name);
    }

    std::map<std::string,std::string> moves;
    std::unordered_set<std::string_view> destinations;
    for (auto it = folders.lower_bound(archiveRoot); it != folders.end() &&
            (it->first == archiveRoot || it->first.starts_with(childPrefix)); ++it) {
        const auto& [source, occupied] = *it;
        if (source == archiveRoot && !occupied) continue;
        auto target = source.substr(source == archiveRoot ? pstPrefix.size() : childPrefix.size());
        if (target.empty() || target.front() == '/' ||
                (folders.contains(target) && !emptyDefaults.contains(target)))
            throw std::runtime_error("PST 폴더를 옮길 수 없습니다. 경로가 기존 폴더와 겹칩니다: " + target);
        const auto move = moves.emplace(source,std::move(target)).first;
        if (!destinations.insert(move->second).second)
            throw std::runtime_error("PST 폴더를 옮길 수 없습니다. 대상 경로가 중복됩니다: " + move->second);
    }

    Query remove(db_, "DELETE FROM folders WHERE name=?1");
    const auto remove_folder = [&](std::string_view name) {
        remove.reset();
        remove.text(1,name);
        remove.next();
    };
    for (const auto name : emptyDefaults)
        if (!destinations.contains(name)) remove_folder(name);
    Query transfer(db_, "UPDATE locations SET folder=?2 WHERE folder=?1");
    const bool recoverable = has_trash_origins(db_);
    for (const auto& [source,target] : moves) {
        create_folder(target);
        transfer.reset();
        transfer.text(1,source);
        transfer.text(2,target);
        transfer.next();
        if (recoverable && target != trash) remap_trash_origins(db_,source,target,false);
        remove_folder(source);
    }
    if (!folders.at(archiveRoot)) remove_folder(archiveRoot);
    if (const auto root = folders.find("PST"); root != folders.end() && !root->second) remove_folder(root->first);
    exec("CREATE TABLE fw3_pst_root_folders (marker INTEGER)");
    transaction.commit();
    return true;
}

Id Store::data_version() const {
    Query q(db_, "PRAGMA data_version");
    if (!q.next()) throw std::runtime_error("Could not check mailbox updates");
    return q.number(0);
}
void Store::enable_view_revision() {
    Query exists(db_,"SELECT count(*) FROM sqlite_master WHERE type='table' "
                     "AND name IN ('fw3_view_revision','fw3_content_revision','fw3_date_groups_revision')");
    if (!exists.next()) return;
    const auto installed = exists.number(0);
    if (installed == 3) return;
    exists.reset();
    Savepoint transaction(db_);
    exec(R"sql(
        CREATE TABLE IF NOT EXISTS fw3_date_groups_revision(
            id INTEGER PRIMARY KEY CHECK(id=1), membership INTEGER NOT NULL, read_state INTEGER NOT NULL);
        INSERT OR IGNORE INTO fw3_date_groups_revision VALUES(1,0,0);
        CREATE TRIGGER IF NOT EXISTS fw3_date_groups_message_update AFTER UPDATE ON messages
            WHEN old.id IS NOT new.id OR old.sort_date IS NOT new.sort_date OR old.unread IS NOT new.unread
        BEGIN
            UPDATE fw3_date_groups_revision
            SET membership=membership+(old.id IS NOT new.id OR old.sort_date IS NOT new.sort_date),
                read_state=read_state+(old.unread IS NOT new.unread) WHERE id=1;
        END;
    )sql");
    for (const auto table : {"locations","messages"}) {
        for (const auto action : {"INSERT","DELETE","UPDATE"}) {
            if (std::string_view(table) == "messages" && std::string_view(action) == "UPDATE") continue;
            const auto sql = std::string("CREATE TRIGGER IF NOT EXISTS fw3_date_groups_") + table + '_' + action +
                " AFTER " + action + " ON " + table +
                " BEGIN UPDATE fw3_date_groups_revision SET membership=membership+1 WHERE id=1; END;";
            exec(sql.c_str());
        }
    }
    if (installed == 2) {
        transaction.commit();
        return;
    }
    exec("CREATE TABLE IF NOT EXISTS fw3_view_revision(id INTEGER PRIMARY KEY CHECK(id=1),revision INTEGER NOT NULL);"
         "INSERT OR IGNORE INTO fw3_view_revision VALUES(1,0);"
         "CREATE TABLE IF NOT EXISTS fw3_content_revision("
         "id INTEGER PRIMARY KEY REFERENCES messages ON DELETE CASCADE,revision INTEGER NOT NULL);");
    for (const auto table : {"folders","locations","messages"}) {
        for (const auto action : {"INSERT","UPDATE","DELETE"}) {
            const auto sql = std::string("CREATE TRIGGER IF NOT EXISTS fw3_view_") + table + '_' + action +
                " AFTER " + action + " ON " + table +
                " BEGIN UPDATE fw3_view_revision SET revision=revision+1 WHERE id=1; END;";
            exec(sql.c_str());
        }
    }
    // Existing mail starts at revision zero. Only raw content changes stamp a message.
    exec("DROP TRIGGER IF EXISTS fw3_view_contents_INSERT;"
         "DROP TRIGGER IF EXISTS fw3_view_contents_UPDATE;"
         "DROP TRIGGER IF EXISTS fw3_view_contents_DELETE;");
    for (const auto action : {"INSERT","UPDATE"}) {
        const auto sql = std::string("CREATE TRIGGER fw3_view_contents_") + action + " AFTER " + action +
            " ON contents BEGIN UPDATE fw3_view_revision SET revision=revision+1 WHERE id=1;"
            " INSERT OR REPLACE INTO fw3_content_revision SELECT new.id,revision FROM fw3_view_revision WHERE id=1; END;";
        exec(sql.c_str());
    }
    exec("CREATE TRIGGER fw3_view_contents_DELETE AFTER DELETE ON contents "
         "BEGIN UPDATE fw3_view_revision SET revision=revision+1 WHERE id=1;"
         " INSERT OR REPLACE INTO fw3_content_revision SELECT old.id,revision FROM fw3_view_revision"
         " WHERE id=1 AND EXISTS(SELECT 1 FROM messages WHERE id=old.id); END;");
    transaction.commit();
}

Id Store::view_revision() const {
    Query q(db_,"SELECT revision FROM fw3_view_revision WHERE id=1");
    if (!q.next()) throw std::runtime_error("Could not read mailbox view revision");
    return q.number(0);
}

bool Store::try_enable_view_revision() {
    if (is_read_only()) return true;
    const NoBusyWait nowait(db_,busyMs_);
    try {
        enable_view_revision();
        return true;
    } catch (const SqliteFailure& error) {
        if (!error.busy()) throw;
        return false;
    }
}

namespace {
Id read_content_revision(sqlite3* db,Id id) {
    Query table(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='fw3_content_revision'");
    if (!table.next()) return 0;
    Query revision(db,"SELECT revision FROM fw3_content_revision WHERE id=?1");
    revision.number(1,id);
    return revision.next() ? revision.number(0) : 0;
}
}

Id Store::content_revision(Id id) const { return read_content_revision(db_,id); }

std::optional<Id> Store::try_content_revision(Id id) const {
    const NoBusyWait nowait(db_,busyMs_);
    try { return content_revision(id); }
    catch (const SqliteFailure& error) {
        if (!error.busy()) throw;
        return std::nullopt;
    }
}

std::optional<Id> Store::try_view_revision() const {
    const NoBusyWait nowait(db_,busyMs_);
    try {
        return view_revision();
    } catch (const SqliteFailure& error) {
        if (error.busy()) return std::nullopt;
        if (sqlite3_errcode(db_) == SQLITE_ERROR) {
            Query exists(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='fw3_view_revision'");
            if (!exists.next()) return std::nullopt;
        }
        throw;
    }
}
void Store::create_folder(std::string_view folder) {
    if (folder.empty() || folder.size() > 4096 || folder.find('\0') != folder.npos)
        throw std::runtime_error("Invalid folder name");
    Query q(db_, "INSERT OR IGNORE INTO folders VALUES (?1)");
    q.text(1, folder);
    q.next();
}

namespace {
std::string_view folder_parent(std::string_view path) {
    const auto divider = path.rfind('/');
    return divider == path.npos ? std::string_view{} : path.substr(0,divider);
}

void validate_folder_name(std::string_view path,bool includeDefaultFolders = false) {
    if (!is_managed_mailbox_folder(path,includeDefaultFolders) || path.size() > 4096)
        throw std::runtime_error("이 폴더는 변경할 수 없습니다.");
    const auto divider = path.rfind('/');
    const auto name = wide(path.substr(divider + 1));
    if (name.empty() || name.size() > 120 || name == L"." || name == L".." ||
        std::iswspace(name.front()) || std::iswspace(name.back()) ||
        std::ranges::any_of(name,[](wchar_t ch) { return std::iswcntrl(ch) || ch == L'\\'; }))
        throw std::runtime_error("사용할 수 있는 폴더 이름을 입력하세요.");
}

std::string_view validate_local_folder(std::string_view path) {
    if (!path.starts_with("Local/"))
        throw std::runtime_error("기본 메일함 아래의 폴더만 변경할 수 있습니다.");
    validate_folder_name(path);
    return folder_parent(path);
}

bool folder_tree_exists(sqlite3* db,std::string_view path) {
    Query q(db,"SELECT 1 FROM folders WHERE name=?1 OR (name>=?1||'/' AND name<?1||'0') LIMIT 1");
    q.text(1,path);
    return q.next();
}

void check_folder_contents(sqlite3* db,std::string_view path) {
    Query q(db,R"sql(SELECT 1 FROM locations l JOIN messages m ON m.id=l.id
        WHERE (l.folder=?1 OR (l.folder>=?1||'/' AND l.folder<?1||'0'))
          AND (m.account<>'' OR EXISTS(SELECT 1 FROM sending WHERE id=l.id)) LIMIT 1)sql");
    q.text(1,path);
    if (q.next()) throw std::runtime_error("동기화된 메일이나 발송 처리 중인 메일이 들어 있는 폴더는 변경할 수 없습니다.");
}
}

bool is_mailbox_folder(std::string_view path) noexcept {
    return !path.empty() && path.front() != '/' && path.back() != '/' && path.find('\0') == path.npos &&
        path.substr(0,path.find('/')).find('@') == path.npos && path != localRoot;
}

bool is_managed_mailbox_folder(std::string_view path,bool includeDefaultFolders) noexcept {
    if (!is_mailbox_folder(path)) return false;
    if (includeDefaultFolders) return true;
    constexpr std::string_view protectedFolders[]{inbox,drafts,sent,archive,trash,"PST"};
    return std::ranges::none_of(protectedFolders,[path](std::string_view name) {
        return path.size() == name.size() && _strnicmp(path.data(),name.data(),name.size()) == 0;
    });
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

void Store::rename_local_folder(std::string_view oldPath,std::string_view newPath,std::stop_token stop) {
    validate_local_folder(oldPath);
    validate_local_folder(newPath);
    rename_mailbox_folder(oldPath,newPath,false,stop);
}

void Store::create_mailbox_folder(std::string_view path,bool includeDefaultFolders) {
    validate_folder_name(path,includeDefaultFolders);
    const auto parent = folder_parent(path);
    Savepoint transaction(db_);
    if (!parent.empty() && parent != localRoot && !folder_tree_exists(db_,parent))
        throw std::runtime_error("상위 폴더를 찾을 수 없습니다.");
    Query duplicate(db_,"SELECT 1 FROM folders WHERE name=?1 COLLATE NOCASE OR "
        "substr(name,1,length(?1)+1)=(?1||'/') COLLATE NOCASE LIMIT 1");
    duplicate.text(1,path);
    if (duplicate.next()) throw std::runtime_error("같은 이름의 폴더가 있습니다.");
    create_folder(path);
    transaction.commit();
}

void Store::rename_mailbox_folder(std::string_view oldPath,std::string_view newPath,bool includeDefaultFolders,
                                  std::stop_token stop) try {
    if (!is_managed_mailbox_folder(oldPath,includeDefaultFolders))
        throw std::runtime_error("이 폴더는 변경할 수 없습니다.");
    validate_folder_name(newPath,includeDefaultFolders);
    if (folder_parent(oldPath) != folder_parent(newPath))
        throw std::runtime_error("이름 변경으로 상위 폴더를 바꿀 수 없습니다.");
    if (oldPath == newPath) return;
    const FolderMutationCancellation cancellation(db_,busyMs_,stop);
    Savepoint transaction(db_,true);
    relocate_mailbox_folder(oldPath,newPath);
    cancellation.check();
    transaction.commit();
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("폴더 이름 변경을 취소했습니다.");
    throw;
}

std::string Store::move_mailbox_folder(std::string_view path,std::string_view parent,bool includeDefaultFolders,
                                       std::stop_token stop) try {
    if (!is_managed_mailbox_folder(path,includeDefaultFolders))
        throw std::runtime_error("이 폴더는 이동할 수 없습니다.");
    if (!parent.empty() && parent != localRoot && !is_mailbox_folder(parent))
        throw std::runtime_error("이 위치로 폴더를 이동할 수 없습니다.");
    if (parent == path || parent.starts_with(std::string(path) + '/'))
        throw std::runtime_error("폴더를 자기 자신이나 하위 폴더로 이동할 수 없습니다.");
    if (parent == folder_parent(path)) return std::string(path);
    auto target = parent.empty() ? std::string{} : std::string(parent) + '/';
    target += path.substr(path.rfind('/') + 1);
    // Imported folder names are already stored and do not need to satisfy the rename dialog's rules.
    if (!is_managed_mailbox_folder(target,includeDefaultFolders) || target.size() > 4096)
        throw std::runtime_error("이 위치로 폴더를 이동할 수 없습니다.");
    if (path.starts_with(target + '/'))
        throw std::runtime_error("같은 이름의 폴더가 있습니다.");
    const FolderMutationCancellation cancellation(db_,busyMs_,stop);
    Savepoint transaction(db_,true);
    if (!parent.empty() && parent != localRoot && !folder_tree_exists(db_,parent))
        throw std::runtime_error("상위 폴더를 찾을 수 없습니다.");
    relocate_mailbox_folder(path,target);
    cancellation.check();
    transaction.commit();
    return target;
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("폴더 이동을 취소했습니다.");
    throw;
}

void Store::relocate_mailbox_folder(std::string_view oldPath,std::string_view newPath) {
    if (!folder_tree_exists(db_,oldPath)) throw std::runtime_error("변경할 폴더를 찾을 수 없습니다.");
    check_folder_contents(db_,oldPath);
    Query duplicate(db_,"SELECT 1 FROM folders WHERE name<>?1 AND NOT (name>=?1||'/' AND name<?1||'0') "
                         "AND (name=?2 COLLATE NOCASE OR substr(name,1,length(?2)+1)=(?2||'/') COLLATE NOCASE)");
    duplicate.text(1,oldPath); duplicate.text(2,newPath);
    if (duplicate.next()) throw std::runtime_error("같은 이름의 폴더가 있습니다.");
    if (newPath.size() > oldPath.size()) {
        Query tooLong(db_,"SELECT 1 FROM folders WHERE (name>=?1||'/' AND name<?1||'0') "
                          "AND length(CAST(name AS BLOB))>?2 LIMIT 1");
        tooLong.text(1,oldPath);
        tooLong.number(2,4096 - static_cast<Id>(newPath.size() - oldPath.size()));
        if (tooLong.next()) throw std::runtime_error("변경 후 하위 폴더 경로가 너무 깁니다.");
    }
    Query create(db_,"INSERT INTO folders SELECT ?2||substr(name,length(?1)+1) FROM folders "
                     "WHERE name=?1 OR (name>=?1||'/' AND name<?1||'0')");
    create.text(1,oldPath); create.text(2,newPath); create.next();
    const bool recoverable = has_trash_origins(db_);
    if (recoverable && oldPath == trash) exec("DELETE FROM trash_origins");
    Query transfer(db_,"UPDATE locations SET folder=?2||substr(folder,length(?1)+1) "
                       "WHERE folder=?1 OR (folder>=?1||'/' AND folder<?1||'0')");
    transfer.text(1,oldPath); transfer.text(2,newPath); transfer.next();
    if (recoverable) remap_trash_origins(db_,oldPath,newPath,true);
    Query remove(db_,"DELETE FROM folders WHERE name=?1 OR (name>=?1||'/' AND name<?1||'0')");
    remove.text(1,oldPath); remove.next();
}

Id Store::delete_mailbox_folder(std::string_view path,bool includeDefaultFolders,std::stop_token stop) try {
    if (!is_managed_mailbox_folder(path,includeDefaultFolders))
        throw std::runtime_error("이 폴더는 삭제할 수 없습니다.");
    const FolderMutationCancellation cancellation(db_,busyMs_,stop);
    Savepoint transaction(db_,true);
    if (!folder_tree_exists(db_,path)) throw std::runtime_error("삭제할 폴더를 찾을 수 없습니다.");
    check_folder_contents(db_,path);
    if (path == trash) {
        Query occupied(db_,"SELECT 1 FROM locations WHERE folder=?1 OR (folder>=?1||'/' AND folder<?1||'0') LIMIT 1");
        occupied.text(1,path);
        if (occupied.next()) throw std::runtime_error("휴지통을 삭제하려면 먼저 들어 있는 메일을 다른 폴더로 이동하세요.");
        Query remove(db_,"DELETE FROM folders WHERE name=?1 OR (name>=?1||'/' AND name<?1||'0')");
        remove.text(1,path);
        remove.next();
        cancellation.check();
        transaction.commit();
        return 0;
    }
    Query trashFolder(db_,"SELECT 1 FROM folders WHERE name=?1");
    trashFolder.text(1,trash);
    const bool hasTrash = trashFolder.next();
    trashFolder.reset();
    create_folder(trash);
    Query recover(db_,R"sql(INSERT OR IGNORE INTO locations(folder,id)
        SELECT ?2,l.id FROM locations l
        WHERE (l.folder=?1 OR (l.folder>=?1||'/' AND l.folder<?1||'0'))
          AND NOT EXISTS (SELECT 1 FROM locations other WHERE other.id=l.id AND
              other.folder<>?1 AND (other.folder<?1||'/' OR other.folder>=?1||'0')))sql");
    recover.text(1,path);
    recover.text(2,trash);
    recover.next();
    const auto moved = sqlite3_changes(db_);
    Query unlink(db_,"DELETE FROM locations WHERE folder=?1 OR (folder>=?1||'/' AND folder<?1||'0')");
    unlink.text(1,path);
    unlink.next();
    Query remove(db_,"DELETE FROM folders WHERE name=?1 OR (name>=?1||'/' AND name<?1||'0')");
    remove.text(1,path);
    remove.next();
    if (!hasTrash && !moved) {
        remove.reset();
        remove.text(1,trash);
        remove.next();
    }
    cancellation.check();
    transaction.commit();
    return moved;
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("폴더 삭제를 취소했습니다.");
    throw;
}

namespace {
struct SearchFilter {
    std::string sql = "FROM locations l JOIN messages m ON m.id=l.id WHERE l.folder=?1";
    std::string match;
    bool hasIndex{};
};

constexpr auto mailboxFolder =
    "coalesce((SELECT folder FROM locations WHERE id=m.id AND folder=?1),"
    "(SELECT folder FROM locations WHERE id=m.id ORDER BY folder LIMIT 1))";

void append_match_term(std::string& match, std::string_view term) {
    match += '"';
    for (const char ch : term) {
        if (ch == '"') match += '"';
        match += ch;
    }
    match += '"';
}

std::string compact_index_match(std::string_view search) {
    std::vector<size_t> boundaries;
    for (size_t offset = 0; offset < search.size(); ++offset) {
        if ((static_cast<unsigned char>(search[offset]) & 0xc0) != 0x80)
            boundaries.push_back(offset);
    }
    boundaries.push_back(search.size());
    const auto grams = boundaries.size() - 3;
    constexpr size_t maxTerms = 12;
    const auto terms = std::min(grams,maxTerms);
    std::string match;
    for (size_t term = 0; term < terms; ++term) {
        const auto start = terms == 1 ? 0 : term * (grams - 1) / (terms - 1);
        if (term) match += " AND ";
        append_match_term(match,search.substr(boundaries[start],boundaries[start + 3] - boundaries[start]));
    }
    return match;
}

SearchFilter search_filter(sqlite3* db, std::string_view search, bool headersOnly, bool wholeMailbox,
                           SearchField field, bool scanAllInRowOrder = false) {
    SearchFilter filter;
    if (wholeMailbox)
        filter.sql = scanAllInRowOrder
            ? "FROM messages m NOT INDEXED WHERE EXISTS(SELECT 1 FROM locations WHERE id=m.id)"
            : "FROM messages m WHERE EXISTS(SELECT 1 FROM locations WHERE id=m.id)";
    if (search.empty()) {
        filter.sql += " AND ?2=''";
        return filter;
    }
    const auto characters = std::ranges::count_if(search,[](unsigned char ch) { return (ch & 0xc0) != 0x80; });
    Query indexed(db,"SELECT name FROM sqlite_master WHERE type='table' "
                     "AND name IN ('message_search_compact','message_search') ORDER BY name DESC LIMIT 1");
    filter.hasIndex = indexed.next();
    const bool compact = filter.hasIndex && indexed.text(0) == "message_search_compact";
    // SQLite and Windows can disagree on Unicode case pairs. Only the current index
    // is used for digit-based pruning; legacy indexes may lack maintenance triggers.
    std::string_view indexedNeedle;
    if (filter.hasIndex && characters >= 3 && search.find('\0') == search.npos) {
        if (unicode_case_needle(search).empty()) indexedNeedle = search;
        else if (compact) indexedNeedle = numeric_search_anchor(search);
    }
    if (!indexedNeedle.empty()) {
        if (compact) {
            // The index finds candidates. The exact checks below verify order, adjacency and field scope.
            filter.match = compact_index_match(indexedNeedle);
        } else {
            if (field == SearchField::sender) filter.match = "sender : ";
            else if (field == SearchField::recipients) filter.match = "recipients : ";
            else if (headersOnly) filter.match = "{subject sender recipients} : ";
            append_match_term(filter.match,indexedNeedle);
        }
        // Drive the join from FTS so broad searches do not materialize a second set of candidate IDs.
        const std::string table = compact ? "message_search_compact" : "message_search";
        filter.sql = "FROM " + table + " AS hit CROSS JOIN ";
        if (!wholeMailbox) filter.sql += "locations l ON l.folder=?1 AND l.id=hit.rowid CROSS JOIN ";
        filter.sql += "messages m ON m.id=hit.rowid WHERE hit." + table + " MATCH ?5";
        if (wholeMailbox) filter.sql += " AND EXISTS(SELECT 1 FROM locations WHERE id=m.id)";
    }
    if (field != SearchField::all) {
        filter.sql += field == SearchField::sender ? " AND fw3_mail_contains(m.sender,?2)"
                                                   : " AND fw3_mail_contains(m.recipients,?2)";
        return filter;
    }
    filter.sql += " AND (fw3_mail_contains(m.subject,?2) OR fw3_mail_contains(m.sender,?2)"
                  " OR fw3_mail_contains(m.recipients,?2)";
    if (!headersOnly) filter.sql += " OR fw3_mail_contains(m.body,?2)";
    filter.sql += ')';
    return filter;
}
}

std::vector<Row> Store::list(std::string_view folder, std::string_view search, int limit, int offset,
                             bool headersOnly, bool wholeMailbox, SearchField field) const {
    if (search.empty() && !wholeMailbox) {
        auto page = summaries({.folder=folder,.search=search},limit,offset);
        std::vector<Row> rows;
        rows.reserve(page.size());
        for (auto& entry : page) rows.push_back(std::move(entry.row));
        return rows;
    }
    const auto predicate = search_filter(db_,search,headersOnly,wholeMailbox,field);
    const auto sql = "WITH page AS (SELECT m.id,m.sort_date " + predicate.sql +
        " ORDER BY m.sort_date DESC,m.id DESC LIMIT ?3 OFFSET ?4) SELECT m.id,m.subject,m.sender,m.date," +
        (wholeMailbox ? mailboxFolder : "?1") + ",m.account,m.source,m.unread,m.flagged,m.recipients "
        "FROM page JOIN messages m ON m.id=page.id ORDER BY page.sort_date DESC,page.id DESC";
    Query q(db_, sql.c_str());
    q.text(1, folder); q.text(2, search); q.number(3, limit); q.number(4, offset);
    if (!predicate.match.empty()) q.text(5,predicate.match);
    std::vector<Row> out;
    while (q.next()) out.push_back(read_row(q));
    return out;
}
namespace {
bool prefer_unread_index(sqlite3* db,SummaryFilter filter) {
    if (!has_unread_index(db)) return false;
    if (filter.wholeMailbox) return true;

    // A sparse unread index is cheaper than looking up every message in the folder.
    Query outside(db,"SELECT 1 FROM messages INDEXED BY message_unread WHERE unread=1 LIMIT 1 OFFSET ?1");
    outside.number(1,32);
    if (!outside.next()) return true;
    Query membership(db,"SELECT count(*) FROM locations WHERE folder=?1");
    membership.text(1,filter.folder);
    if (!membership.next() || membership.number(0) <= 64) return false;
    outside.reset();
    outside.number(1,membership.number(0)/2);
    return !outside.next();
}

SearchFilter summary_filter(sqlite3* db, SummaryFilter filter,bool scanAllInRowOrder = false) {
    if (filter.unreadOnly && filter.search.empty() && prefer_unread_index(db,filter)) {
        return {filter.wholeMailbox
            ? "FROM messages m INDEXED BY message_unread WHERE m.unread=1 AND ?2='' "
              "AND EXISTS(SELECT 1 FROM locations WHERE id=m.id)"
            : "FROM messages m INDEXED BY message_unread CROSS JOIN locations l ON l.folder=?1 AND l.id=m.id "
              "WHERE m.unread=1 AND ?2=''"};
    }
    auto result = search_filter(db,filter.search,false,filter.wholeMailbox,filter.field,scanAllInRowOrder);
    if (filter.unreadOnly) result.sql += " AND m.unread=1";
    return result;
}

void bind_summary(Query& query, SummaryFilter filter, const SearchFilter& predicate) {
    if (!filter.wholeMailbox) query.text(1,filter.folder);
    query.text(2,filter.search);
    if (!predicate.match.empty()) query.text(5,predicate.match);
}

const char* summary_key(SummaryOrder order) {
    if (order == SummaryOrder::sender) return "sender";
    if (order == SummaryOrder::recipients) return "recipients";
    if (order == SummaryOrder::subject) return "subject";
    return "sort_date";
}

enum class DateGroupPlan { folder, coveringIndex, dateRanges };

bool can_group_by_date_index(SummaryFilter filter) {
    return filter.order == SummaryOrder::date && filter.search.empty() && !filter.unreadOnly && !filter.wholeMailbox;
}

bool has_date_index(sqlite3* db) {
    Query available(db,"SELECT 1 FROM sqlite_master WHERE type='index' AND name='message_date'");
    return available.next();
}

DateGroupPlan date_group_plan(sqlite3* db,SummaryFilter filter) {
    if (!can_group_by_date_index(filter)) return DateGroupPlan::folder;
    Query members(db,"SELECT count(*) FROM locations WHERE folder=?1");
    members.text(1,filter.folder);
    if (!members.next()) return DateGroupPlan::folder;
    const auto count = members.number(0);
    if (count < 1024 || !has_date_index(db)) return DateGroupPlan::folder;
    Query outside(db,"SELECT 1 FROM messages INDEXED BY message_date LIMIT 1 OFFSET ?1");
    outside.number(1,count > INT64_MAX / 2 ? INT64_MAX : 2 * count);
    if (!outside.next()) return DateGroupPlan::dateRanges;
    if (count < 4096) return DateGroupPlan::folder;
    // For large folders that occupy at least a fifth of the mailbox, a covering
    // scan avoids thousands of reads from message records that may contain large bodies.
    outside.reset();
    outside.number(1,count > INT64_MAX / 5 ? INT64_MAX : 5 * count);
    return outside.next() ? DateGroupPlan::folder : DateGroupPlan::coveringIndex;
}
}

std::vector<Summary> Store::summaries(SummaryFilter filter, int limit, int offset, int folderCount,
                                      std::optional<SummaryCursor> after,std::optional<SummaryDayRange> days) const {
    const auto direction = filter.ascending ? " ASC" : " DESC";
    const bool byDate = filter.order == SummaryOrder::date;
    const auto read = [](Query& query) {
        std::vector<Summary> rows;
        while (query.next()) rows.push_back({read_row(query),query.text(10)});
        return rows;
    };
    constexpr auto columns = "SELECT m.id,m.subject,m.sender,m.date,?1,m.account,m.source,m.unread,m.flagged,m.recipients,";
    // The persisted UTC date keys contain digits or are empty. Use the date index to try
    // filling a short page before sorting an entire folder. A sparse folder uses the full query.
    constexpr int probePageEnd = 512;
    const int skipped = after ? 0 : offset;
    if (byDate && filter.search.empty() && !filter.wholeMailbox && !filter.unreadOnly &&
        (folderCount < 0 || folderCount >= probePageEnd) &&
        limit > 0 && limit <= probePageEnd && skipped >= 0 && skipped <= probePageEnd - limit) {
        const auto order = std::string("sort_date") + direction + ",id" + direction;
        // A cached page can serve as a cursor only in the same mailbox revision.
        const auto seek = after
            ? std::string(" WHERE (sort_date,id)") + (filter.ascending ? '>' : '<') +
              "(?5,?6) AND (SELECT revision FROM fw3_view_revision WHERE id=1)=?7"
            : std::string{};
        // Limit and sort the covering-index rows before reading message metadata.
        // Only the requested page needs lookups in the messages table.
        const auto sql = std::string("WITH candidates AS (SELECT id,sort_date FROM messages") + seek +
            " ORDER BY " + order + " LIMIT ?2), page AS (SELECT c.id,c.sort_date FROM candidates c "
            "CROSS JOIN locations l ON l.folder=?1 AND l.id=c.id ORDER BY c.sort_date" +
            direction + ",c.id" + direction + " LIMIT ?3 OFFSET ?4) " + columns +
            "page.sort_date FROM page CROSS JOIN messages m ON m.id=page.id"
            " ORDER BY page.sort_date" + direction + ",page.id" + direction;
        Query query(db_,sql.c_str());
        query.text(1,filter.folder);
        query.number(2,(skipped + limit) * 8);
        query.number(3,limit);
        query.number(4,skipped);
        if (after) {
            query.text(5,after->date);
            query.number(6,after->id);
            query.number(7,after->revision);
        }
        auto rows = read(query);
        if (rows.size() == static_cast<size_t>(limit)) return rows;
    }

    if (days && byDate && filter.search.empty() && !filter.wholeMailbox) {
        const auto [firstDay,lastDay] = std::minmax(days->firstDay,days->lastDay);
        // A Korean calendar day starts at 15:00 UTC on the preceding date.
        const auto date = [](std::string_view day) {
            return std::string(day.substr(0,4)) + '-' + std::string(day.substr(4,2)) + '-' + std::string(day.substr(6,2));
        };
        const auto sql = std::string("WITH page AS (SELECT m.id,m.sort_date FROM messages m CROSS JOIN locations l "
            "ON l.folder=?1 AND l.id=m.id WHERE (SELECT revision FROM fw3_view_revision WHERE id=1)=?6 "
            "AND m.sort_date >= strftime('%Y%m%d',?2,'-1 day')||'150000' AND m.sort_date < strftime('%Y%m%d',?5)||'150000'") +
            (filter.unreadOnly ? " AND m.unread=1" : "") +
            " ORDER BY m.sort_date" + direction + ",m.id" + direction + " LIMIT ?3 OFFSET ?4) " + columns +
            "page.sort_date FROM page JOIN messages m ON m.id=page.id ORDER BY page.sort_date" + direction + ",page.id" + direction;
        Query query(db_,sql.c_str());
        query.text(1,filter.folder);
        query.text(2,date(firstDay));
        query.number(3,limit);
        query.number(4,days->offset);
        query.text(5,date(lastDay));
        query.number(6,days->revision);
        auto rows = read(query);
        if (rows.size() == static_cast<size_t>(limit)) return rows;
    }

    const auto predicate = summary_filter(db_,filter);
    const auto groupKey = byDate ? std::string{} : ",m." + std::string(summary_key(filter.order)) + " AS sort_key";
    const auto innerOrder = byDate ? std::string{} : std::string("sort_key COLLATE NOCASE") + direction + ',';
    const auto pageOrder = byDate ? std::string{} : std::string("page.sort_key COLLATE NOCASE") + direction + ',';
    const auto sql = "WITH page AS (SELECT m.id,m.sort_date" + groupKey + ' ' + predicate.sql +
        " ORDER BY " + innerOrder + "m.sort_date" + direction + ",m.id" + direction + " LIMIT ?3 OFFSET ?4) " +
        columns + "page.sort_date FROM page JOIN messages m ON m.id=page.id"
        " ORDER BY " + pageOrder + "page.sort_date" + direction + ",page.id" + direction;
    Query query(db_,sql.c_str());
    bind_summary(query,filter,predicate);
    query.number(3,limit);
    query.number(4,offset);
    return read(query);
}

namespace {
constexpr auto koreanDayBounds =
    "SELECT strftime('%Y%m%d',?1,?2),strftime('%Y%m%d',?1,?3)||'150000',"
    "strftime('%Y%m%d',?1,?2)||'150000'";

bool bind_korean_day(Query& bounds,std::string_view date) {
    if (date.size() != 14 || date.find_first_not_of("0123456789") != date.npos) return false;
    const auto utcDay = std::string(date.substr(0,4)) + '-' + std::string(date.substr(4,2)) + '-' + std::string(date.substr(6,2));
    const bool nextDay = date.substr(8,2) >= "15";
    bounds.text(1,utcDay);
    bounds.text(2,nextDay ? "+1 day" : "+0 days");
    bounds.text(3,nextDay ? "+0 days" : "-1 day");
    return bounds.next() && !bounds.is_null(0) && !bounds.is_null(1);
}

std::optional<std::vector<DayGroup>> read_indexed_days(sqlite3* db,SummaryFilter filter,std::stop_token stop) {
    Query latest(db,"SELECT sort_date FROM messages INDEXED BY message_date WHERE sort_date<?1 ORDER BY sort_date DESC LIMIT 1");
    Query count(db,"SELECT count(*) FROM messages m INDEXED BY message_date CROSS JOIN locations l "
                   "ON l.folder=?1 AND l.id=m.id WHERE m.sort_date>=?2 AND m.sort_date<?3");
    Query bounds(db,koreanDayBounds);
    // A SQLite BLOB sorts after every TEXT date key, including the empty date.
    latest.blob(1,{});
    count.blob(3,{});
    count.text(1,filter.folder);
    std::vector<DayGroup> groups;
    Id total = 0;
    size_t days = 0;
    while (!stop.stop_requested() && latest.next()) {
        const auto date = latest.text_view(0);
        DayGroup group;
        std::string lower;
        if (!date.empty()) {
            if (!bind_korean_day(bounds,date)) return std::nullopt;
            group.day = bounds.text(0);
            lower = bounds.text(1);
            if (date < lower || date >= bounds.text_view(2)) return std::nullopt;
            bounds.reset();
        }
        count.text(2,lower);
        if (!count.next()) return std::nullopt;
        group.count = count.number(0);
        total += group.count;
        if (group.count) groups.push_back(std::move(group));
        if (lower.empty()) break;
        // Widely scattered dates are cheaper to group in one SQL statement.
        if (++days >= 64 && total / 8 < static_cast<Id>(days)) return std::nullopt;
        count.reset();
        count.text(3,lower);
        latest.reset();
        latest.text(1,lower);
    }
    if (filter.ascending) std::ranges::reverse(groups);
    return groups;
}

std::vector<DayGroup> read_summary_groups(sqlite3* db,SummaryFilter filter,DateGroupPlan plan,std::stop_token stop = {}) {
    auto predicate = summary_filter(db,filter);
    if (filter.order == SummaryOrder::subject) {
        const auto sql = "SELECT count(*) " + predicate.sql;
        Query count(db,sql.c_str());
        bind_summary(count,filter,predicate);
        if (count.next() && count.number(0)) return {{std::string{},count.number(0)}};
        return {};
    }
    if (plan == DateGroupPlan::dateRanges) {
        if (auto groups = read_indexed_days(db,filter,stop)) return std::move(*groups);
    }
    if (plan != DateGroupPlan::folder) {
        predicate.sql = "FROM messages m INDEXED BY message_date CROSS JOIN locations l "
                        "WHERE l.folder=?1 AND l.id=m.id AND ?2=''";
    }
    // Stored dates are UTC. Group dates before converting the groups that cross midnight in Korea.
    const auto sql = (filter.order == SummaryOrder::date
        ? "WITH utc_groups AS (SELECT substr(m.sort_date,1,8) AS utc_day,substr(m.sort_date,9,2)>='15' AS next_day,"
          "count(*) AS total " + predicate.sql + " GROUP BY utc_day,next_day) "
          "SELECT coalesce(CASE WHEN next_day THEN strftime('%Y%m%d',substr(utc_day,1,4)||'-'||substr(utc_day,5,2)"
          "||'-'||substr(utc_day,7,2),'+1 day') ELSE utc_day END,'') AS group_key,sum(total) FROM utc_groups"
        : std::string("SELECT m.") + summary_key(filter.order) + " AS group_key,count(*) " + predicate.sql) +
        " GROUP BY group_key COLLATE NOCASE ORDER BY group_key COLLATE NOCASE" + (filter.ascending ? " ASC" : " DESC");
    Query query(db,sql.c_str());
    bind_summary(query,filter,predicate);
    std::vector<DayGroup> groups;
    while (query.next()) groups.push_back({query.text(0),query.number(1)});
    return groups;
}

Id read_summary_position(sqlite3* db,SummaryFilter filter,Id id) {
    {
        Query member(db,"SELECT 1 FROM locations WHERE folder=?1 AND id=?2");
        member.text(1,filter.folder);
        member.number(2,id);
        if (!member.next()) return -1;
    }
    const auto predicate = summary_filter(db,filter);
    const auto direction = filter.ascending ? "<=" : ">=";
    const bool byDate = filter.order == SummaryOrder::date;
    const std::string key = summary_key(filter.order);
    const auto order = byDate ? std::string("m.sort_date,m.id") : "m." + key + " COLLATE NOCASE,m.sort_date,m.id";
    const auto sql = "SELECT count(*),coalesce(max(m.id=?3),0) " + predicate.sql +
        " AND (" + order + ")" + direction + "(SELECT " + (byDate ? std::string{} : key + ',') +
        "sort_date,id FROM messages WHERE id=?3)";
    Query q(db,sql.c_str());
    bind_summary(q,filter,predicate);
    q.number(3,id);
    return q.next() && q.number(1) ? q.number(0)-1 : -1;
}

std::optional<Id> read_position_in_day(sqlite3* db,SummaryFilter filter,Id id,
                                       const std::vector<DayGroup>& groups,bool boundScan) {
    Query target(db,"SELECT m.sort_date FROM locations l JOIN messages m ON m.id=l.id WHERE l.folder=?1 AND l.id=?2");
    target.text(1,filter.folder);
    target.number(2,id);
    if (!target.next()) return Id{-1};
    const auto date = target.text_view(0);
    Query bounds(db,koreanDayBounds);
    if (!bind_korean_day(bounds,date) || bounds.is_null(2)) return std::nullopt;
    const auto day = bounds.text_view(0), edge = bounds.text_view(filter.ascending ? 1 : 2);
    Id preceding = 0;
    for (const auto& group : groups) {
        if (group.day != day) {
            preceding += group.count;
            continue;
        }
        // Earlier groups already contribute their full count. The date index
        // only has to count memberships between this day's edge and the target.
        const auto range = filter.ascending ? "m.sort_date>=?2 AND (m.sort_date,m.id)<(?3,?4)"
                                            : "m.sort_date<?2 AND (m.sort_date,m.id)>(?3,?4)";
        constexpr Id maxCandidates = 1024;
        const auto sql = boundScan
            ? std::string("SELECT coalesce(sum(EXISTS(SELECT 1 FROM locations WHERE folder=?1 AND id=c.id)),0),count(*) "
                          "FROM (SELECT m.id FROM messages m INDEXED BY message_date WHERE ") + range + " LIMIT ?5) c"
            : std::string("SELECT count(*) FROM messages m INDEXED BY message_date "
                          "CROSS JOIN locations l ON l.folder=?1 AND l.id=m.id WHERE ") + range;
        Query count(db,sql.c_str());
        count.text(1,filter.folder);
        count.text(2,edge);
        count.text(3,date);
        count.number(4,id);
        // A small folder can sit inside a very busy day. Cap the global probe
        // and fall back to the folder query when it does not cover the full range.
        if (boundScan) count.number(5,maxCandidates+1);
        if (count.next() && (!boundScan || count.number(1) <= maxCandidates) && count.number(0) < group.count)
            return preceding + count.number(0);
        break;
    }
    return std::nullopt;
}

auto open_summary_snapshot(const fs::path& file,std::stop_token& stop) {
    auto connection = open_archive_db(file,SQLITE_OPEN_READONLY);
    const auto db = connection.get();
    register_search_function(db);
    check(db,sqlite3_busy_timeout(db,250));
    sqlite3_progress_handler(db,1000,[](void* token) {
        return static_cast<int>(static_cast<std::stop_token*>(token)->stop_requested());
    },&stop);
    check(db,sqlite3_exec(db,"BEGIN",nullptr,nullptr,nullptr));
    archive_schema(db);
    return connection;
}

std::optional<Id> summary_revision(sqlite3* db) {
    Query view(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='fw3_view_revision'");
    if (!view.next()) return std::nullopt;
    Query revision(db,"SELECT revision FROM fw3_view_revision WHERE id=1");
    return revision.next() ? std::optional{revision.number(0)} : std::nullopt;
}

std::optional<std::array<Id,2>> date_groups_revision(sqlite3* db,bool unreadOnly) {
    Query table(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='fw3_date_groups_revision'");
    if (!table.next()) return std::nullopt;
    Query revision(db,"SELECT membership,read_state FROM fw3_date_groups_revision WHERE id=1");
    if (!revision.next()) return std::nullopt;
    return std::array{revision.number(0),unreadOnly ? revision.number(1) : Id{}};
}

}

FolderSummary Store::browse_summaries(const fs::path& file,SummaryFilter filter,Id selected,std::stop_token stop,Id anchor,
                                     FolderBrowseCache* cache) {
    if (stop.stop_requested()) return {};
    auto connection = open_summary_snapshot(file,stop);
    auto* db = connection.get();
    const auto revision = summary_revision(db);
    const auto groupsRevision = cache && revision && filter.order == SummaryOrder::date &&
        filter.search.empty() && !filter.wholeMailbox ? date_groups_revision(db,filter.unreadOnly) : std::nullopt;
    FolderBrowseCache::Entry* cached = nullptr;
    if (groupsRevision) {
        const auto identity = archive_identity(file);
        if (cache->file != identity) {
            cache->entries.clear();
            cache->file = identity;
        }
        if (!identity) cache = nullptr;
        else {
            const auto found = std::ranges::find_if(cache->entries,[&](const auto& entry) {
                return entry.folder == filter.folder && entry.unread == filter.unreadOnly;
            });
            if (found != cache->entries.end()) {
                if (found->revision != *groupsRevision) cache->entries.erase(found);
                else {
                    std::rotate(found,std::next(found),cache->entries.end());
                    cached = &cache->entries.back();
                }
            }
        }
    } else cache = nullptr;
    std::vector<DayGroup> groups;
    bool rankByDate{}, boundRank{};
    if (cached) {
        groups = cached->groups;
        if (cached->ascending != filter.ascending) std::ranges::reverse(groups);
        rankByDate = cached->rankByDate;
        boundRank = cached->boundRank;
    } else {
        const auto plan = date_group_plan(db,filter);
        groups = read_summary_groups(db,filter,plan,stop);
        boundRank = plan == DateGroupPlan::folder;
        rankByDate = !groups.empty() && (!boundRank || (can_group_by_date_index(filter) && has_date_index(db)));
        if (cache && !stop.stop_requested() && groups.size() <= 4096) {
            if (cache->entries.size() == 8) cache->entries.erase(cache->entries.begin());
            cache->entries.push_back({std::string(filter.folder),groups,*groupsRevision,filter.unreadOnly,filter.ascending,rankByDate,boundRank});
        }
    }
    const auto locate = [&](Id id) -> Id {
        if (!id || stop.stop_requested()) return -1;
        if (rankByDate) {
            if (const auto rank = read_position_in_day(db,filter,id,groups,boundRank)) return *rank;
        }
        return read_summary_position(db,filter,id);
    };
    const auto position = locate(selected);
    const auto anchorPosition = anchor == selected ? position : locate(anchor);
    return {std::move(groups),revision.value_or(unavailableMailboxRevision),position,anchorPosition};
}

std::optional<FolderUnreadSnapshot> Store::folder_unread_snapshot(const fs::path& file,std::stop_token stop,
    bool prepareIndex,std::optional<FolderUnreadRevision> previous) {
    if (stop.stop_requested()) return std::nullopt;
    const auto identity = prepareIndex ? archive_identity(file) : std::nullopt;
    auto connection = open_summary_snapshot(file,stop);
    FolderUnreadSnapshot result;
    const auto readRevision = [&]() -> std::optional<FolderUnreadRevision> {
        if (identity && archive_identity(file) == identity)
            if (const auto revision = date_groups_revision(connection.get(),true))
                return FolderUnreadRevision{*identity,*revision};
        return std::nullopt;
    };
    result.revision = readRevision();
    if (previous && previous == result.revision) return std::nullopt;
    bool indexed = has_unread_index(connection.get());
    if (!indexed && prepareIndex && !store_is_read_only(file)) {
        // Release the read snapshot before trying to acquire the mailbox's write lock.
        connection.reset();
        try {
            auto writer = open_archive_db(file,SQLITE_OPEN_READWRITE);
            auto* db = writer.get();
            check(db,sqlite3_busy_timeout(db,0));
            archive_schema(db);
            sqlite3_progress_handler(db,1000,[](void* token) {
                return static_cast<int>(static_cast<std::stop_token*>(token)->stop_requested());
            },&stop);
            if (!stop.stop_requested())
                check(db,sqlite3_exec(db,create_unread_index,nullptr,nullptr,nullptr));
        } catch (const std::exception&) {
            // Counts are still available when the mailbox is busy or read-only.
        }
        if (stop.stop_requested()) return std::nullopt;
        connection = open_summary_snapshot(file,stop);
        result.revision = readRevision();
        indexed = has_unread_index(connection.get());
    }
    Query query(connection.get(),indexed
        ? "SELECT l.folder,count(*) FROM messages m INDEXED BY message_unread CROSS JOIN locations l "
          "WHERE m.unread=1 AND l.id=m.id GROUP BY l.folder ORDER BY l.folder"
        : "SELECT l.folder,count(*) FROM locations l JOIN messages m ON m.id=l.id "
          "WHERE m.unread=1 GROUP BY l.folder ORDER BY l.folder");
    while (query.next()) result.counts.push_back({query.text(0),query.number(1)});
    if (stop.stop_requested()) return std::nullopt;
    return result;
}

SummarySearch Store::search_summaries(const fs::path& file,SummaryFilter filter,std::stop_token stop,
                                     MailSearchCache* cache) {
    if (stop.stop_requested()) return {};
    const auto identity = cache && !filter.search.empty() ? archive_identity(file) : std::nullopt;
    auto connection = open_summary_snapshot(file,stop);
    auto* db = connection.get();
    SummarySearch result;
    const auto revision = summary_revision(db);
    result.revision = revision.value_or(unavailableMailboxRevision);
    // The GUI enumerates every match. In the fallback scan, walking message
    // records in storage order is cheaper than reading the body by date index.
    const auto predicate = summary_filter(db,filter,!filter.search.empty() && filter.order == SummaryOrder::date);
    result.searchIndexMissing = !filter.search.empty() && !predicate.hasIndex;
    const bool cacheable = identity && revision && archive_identity(file) == identity;
    // Keep only complete results from the current archive snapshot. A cancelled
    // query must never replace a usable prefix or publish a partial result.
    const MailSearchCache::Entry* previous = nullptr;
    if (cacheable) {
        auto& recent = cache->recent;
        if (!recent.empty() && (recent.back().file != *identity || recent.back().revision != *revision))
            recent.clear();
        for (auto it = recent.begin(); it != recent.end(); ++it) {
            if (it->folder != filter.folder || it->unread != filter.unreadOnly ||
                it->ascending != filter.ascending || it->order != filter.order ||
                it->field != filter.field || it->wholeMailbox != filter.wholeMailbox) continue;
            if (it->search == filter.search) {
                std::rotate(it,it + 1,recent.end());
                auto hit = recent.back().result;
                hit.searchIndexMissing = result.searchIndexMissing;
                return hit;
            }
            if (it->scanned && predicate.match.empty() && it->result.ids.size() <= 4096 &&
                (!previous || previous->result.ids.size() > it->result.ids.size()) &&
                refines_search(filter.search,it->search)) previous = &*it;
        }
    }
    const bool refine = previous != nullptr;
    const bool byDate = filter.order == SummaryOrder::date;
    const auto key = std::string(summary_key(filter.order));
    const auto direction = filter.ascending ? " ASC" : " DESC";
    const auto group = byDate ? "substr(m.sort_date,1,8),substr(m.sort_date,9,2)>='15'" : "m." + key;
    const auto order = byDate ? std::string{} : "m." + key + " COLLATE NOCASE" + direction + ',';
    const auto sql = "SELECT m.id," + group + ' ' + predicate.sql +
        (refine ? " AND m.id=?3" : " ORDER BY " + order + "m.sort_date" + direction + ",m.id" + direction);
    Query matches(db,sql.c_str());
    bind_summary(matches,filter,predicate);
    std::optional<Query> nextDay;
    std::string previousUtcDay;
    bool previousRollover{};
    const auto appendGroup = [&](std::string groupKey) {
        if (result.groups.empty() || sqlite3_stricmp(result.groups.back().day.c_str(),groupKey.c_str()) != 0)
            result.groups.push_back({std::move(groupKey),0});
    };
    const auto add_match = [&] {
        auto groupKey = matches.text(1);
        if (byDate) {
            // Results are already sorted in UTC order. Resolve the KST day once per contiguous UTC range.
            const bool rollover = matches.number(2) != 0;
            if (result.groups.empty() || previousUtcDay != groupKey || previousRollover != rollover) {
                previousUtcDay = groupKey;
                previousRollover = rollover;
                if (rollover) {
                    if (!nextDay) nextDay.emplace(db,
                        "SELECT coalesce(strftime('%Y%m%d',substr(?1,1,4)||'-'||substr(?1,5,2)||'-'||substr(?1,7,2),'+1 day'),'')");
                    nextDay->text(1,groupKey);
                    groupKey = nextDay->next() ? nextDay->text(0) : std::string{};
                    nextDay->reset();
                }
                appendGroup(std::move(groupKey));
            }
        } else if (filter.order == SummaryOrder::subject) {
            if (result.groups.empty()) appendGroup({});
        } else appendGroup(std::move(groupKey));
        ++result.groups.back().count;
        result.ids.push_back(matches.number(0));
    };
    if (refine) {
        // With the same revision and sort order, the previous IDs are already in result order.
        for (const auto id : previous->result.ids) {
            if (stop.stop_requested()) break;
            matches.number(3,id);
            if (matches.next()) add_match();
            matches.reset();
        }
    } else {
        while (!stop.stop_requested() && result.ids.size() < static_cast<size_t>(INT_MAX) && matches.next())
            add_match();
    }
    if (cacheable && !stop.stop_requested()) {
        constexpr size_t maxEntries = 8, maxEntryBytes = 512 * 1024;
        size_t bytes = filter.folder.size() + filter.search.size() + result.ids.size() * sizeof(Id)
                     + result.groups.size() * sizeof(DayGroup);
        for (const auto& bucket : result.groups) {
            if (bytes > maxEntryBytes) break;
            bytes += bucket.day.size();
        }
        if (bytes <= maxEntryBytes) {
            auto& recent = cache->recent;
            if (recent.size() == maxEntries) recent.erase(recent.begin());
            recent.push_back({*identity,*revision,std::string(filter.folder),std::string(filter.search),
                filter.unreadOnly,filter.ascending,filter.wholeMailbox,filter.order,filter.field,predicate.match.empty(),result});
        }
    }
    return result;
}

std::vector<Summary> Store::summaries_by_id(std::string_view folder,std::span<const Id> ids,bool wholeMailbox) const {
    const auto sql = std::string("SELECT m.id,m.subject,m.sender,m.date,") + (wholeMailbox ? mailboxFolder : "?1")
        + ",m.account,m.source,m.unread,m.flagged,m.recipients,m.sort_date FROM messages m WHERE m.id=?2 AND "
        + (wholeMailbox ? "EXISTS(SELECT 1 FROM locations WHERE id=?2)"
                        : "EXISTS(SELECT 1 FROM locations WHERE folder=?1 AND id=?2)");
    Query row(db_,sql.c_str());
    row.text(1,folder);
    std::vector<Summary> result;
    result.reserve(ids.size());
    for (const auto id : ids) {
        row.number(2,id);
        if (row.next()) result.push_back({read_row(row),row.text(10)});
        else result.emplace_back(); // Keep each result at its original list position until the next refresh.
        row.reset();
    }
    return result;
}

int Store::cache_bytes() const noexcept {
    int bytes{}, peak{};
    return sqlite3_db_status(db_,SQLITE_DBSTATUS_CACHE_USED,&bytes,&peak,0) == SQLITE_OK ? bytes : 0;
}

void Store::adjust_cache(CacheUse use) {
    if (use == CacheUse::metadata) {
        if (cacheLimitKiB_ != 2048) {
            exec("PRAGMA main.cache_size=-2048; PRAGMA shrink_memory;");
            cacheLimitKiB_ = 2048;
        }
        return;
    }
    // SQLite's logical file size includes committed pages still in the WAL.
    constexpr PageCacheBudget interactive{256,64,16,16}, normal{32,256,128,64};
    const NoBusyWait nowait(db_,busyMs_);
    try {
        const auto limit = page_cache_limit(db_,use == CacheUse::interactive ? interactive : normal);
        if (!limit || cacheLimitKiB_ == *limit) return;
        exec(("PRAGMA main.cache_size=-" + std::to_string(*limit)).c_str());
        cacheLimitKiB_ = *limit;
    } catch (const std::exception&) {
        const auto error = sqlite3_errcode(db_);
        if (error != SQLITE_BUSY && error != SQLITE_LOCKED) throw;
    }
}

namespace {
void create_mail_search(sqlite3* db) {
    check(db,sqlite3_exec(db,R"sql(
        CREATE VIRTUAL TABLE IF NOT EXISTS message_search_compact USING
            fts5(subject,sender,recipients,body,content='messages',content_rowid='id',
                 tokenize='trigram',detail=none,columnsize=0);
        CREATE TRIGGER IF NOT EXISTS search_compact_insert AFTER INSERT ON messages BEGIN
            INSERT INTO message_search_compact(rowid,subject,sender,recipients,body)
            VALUES(new.id,new.subject,new.sender,new.recipients,new.body);
        END;
        CREATE TRIGGER IF NOT EXISTS search_compact_delete AFTER DELETE ON messages BEGIN
            INSERT INTO message_search_compact(message_search_compact,rowid,subject,sender,recipients,body)
            VALUES('delete',old.id,old.subject,old.sender,old.recipients,old.body);
        END;
        CREATE TRIGGER IF NOT EXISTS search_compact_update AFTER UPDATE OF subject,sender,recipients,body ON messages BEGIN
            INSERT INTO message_search_compact(message_search_compact,rowid,subject,sender,recipients,body)
            VALUES('delete',old.id,old.subject,old.sender,old.recipients,old.body);
            INSERT INTO message_search_compact(rowid,subject,sender,recipients,body)
            VALUES(new.id,new.subject,new.sender,new.recipients,new.body);
        END;
    )sql",nullptr,nullptr,nullptr));
}
void rebuild_mail_search(sqlite3* db) {
    check(db,sqlite3_exec(db,R"sql(
        DROP TRIGGER IF EXISTS search_insert;
        DROP TRIGGER IF EXISTS search_delete;
        DROP TRIGGER IF EXISTS search_update;
        DROP TABLE IF EXISTS message_search;
    )sql",nullptr,nullptr,nullptr));
    create_mail_search(db);
    check(db,sqlite3_exec(db,"INSERT INTO message_search_compact(message_search_compact) VALUES('rebuild')",nullptr,nullptr,nullptr));
}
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
    rebuild_mail_search(db_);
    Query count(db_,"SELECT count(*) FROM messages");
    const auto size = count.next() ? count.number(0) : 0;
    if (stop.stop_requested()) throw std::runtime_error("데이터 스캔을 취소했습니다.");
    sqlite3_progress_handler(db_,0,nullptr,nullptr);
    transaction.commit();
    return size;
}
Row Store::row(Id id,std::string_view folder,bool wholeMailbox) const {
    if (wholeMailbox) {
        static const auto sql = std::string("SELECT m.id,m.subject,m.sender,m.date,") + mailboxFolder +
            ",m.account,m.source,m.unread,m.flagged,m.recipients FROM messages m "
            "WHERE m.id=?2 AND EXISTS(SELECT 1 FROM locations WHERE id=?2)";
        Query selected(db_,sql.c_str());
        selected.text(1,folder); selected.number(2,id);
        if (!selected.next()) throw std::runtime_error("메일을 찾을 수 없습니다.");
        return read_row(selected);
    }
    Query q(db_,folder.empty()
        ? "SELECT m.id,m.subject,m.sender,m.date,(SELECT folder FROM locations WHERE id=m.id LIMIT 1),"
          "m.account,m.source,m.unread,m.flagged,m.recipients FROM messages m WHERE id=?1"
        : "SELECT m.id,m.subject,m.sender,m.date,l.folder,m.account,m.source,m.unread,m.flagged,m.recipients "
          "FROM locations l JOIN messages m ON m.id=l.id WHERE l.id=?1 AND l.folder=?2");
    q.number(1, id);
    if (!folder.empty()) q.text(2,folder);
    if (!q.next()) throw std::runtime_error(folder.empty() ? "Message ID does not exist" : "이 폴더에서 메일을 찾을 수 없습니다.");
    return read_row(q);
}
namespace {
std::string read_raw_message(sqlite3* db,Id id,bool packed) {
    Query q(db,packed ? "SELECT raw,raw_size FROM contents WHERE id=?1" :
                                 "SELECT raw,0 FROM contents WHERE id=?1");
    q.number(1, id);
    if (!q.next()) throw std::runtime_error("Message ID does not exist");
    return unpack_mail(q.blob_view(0),q.number(1));
}
}

std::string Store::raw(Id id) const { return read_raw_message(db_,id,packedContents_); }

std::string Store::read_raw(const fs::path& file,Id id,std::optional<Id> expectedRevision) {
    auto db = open_archive_db(file,SQLITE_OPEN_READONLY);
    check(db.get(),sqlite3_busy_timeout(db.get(),250));
    check(db.get(),sqlite3_exec(db.get(),"BEGIN",nullptr,nullptr,nullptr));
    const auto schema = archive_schema(db.get());
    if (expectedRevision && read_content_revision(db.get(),id) != *expectedRevision)
        throw std::runtime_error("메일 내용이 변경되었습니다. 메일을 다시 열고 첨부 파일을 선택하세요.");
    return read_raw_message(db.get(),id,schema == schemaVersion);
}

MailAddresses Store::read_mail_addresses(const fs::path& file,Id id) {
    auto db = open_archive_db(file,SQLITE_OPEN_READONLY);
    check(db.get(),sqlite3_busy_timeout(db.get(),250));
    check(db.get(),sqlite3_exec(db.get(),"BEGIN",nullptr,nullptr,nullptr));
    const auto schema = archive_schema(db.get());
    Query raw(db.get(),schema == schemaVersion
        ? "SELECT CASE WHEN raw_size=0 THEN substr(raw,1,?2) ELSE raw END,raw_size FROM contents WHERE id=?1"
        : "SELECT substr(raw,1,?2),0 FROM contents WHERE id=?1");
    raw.number(1,id);
    raw.number(2,maxMailHeaderBytes+1);
    if (!raw.next()) throw std::runtime_error("Message ID does not exist");
    const auto size = raw.number(1);
    return size ? parse_mail_addresses(unpack_mail(raw.blob_view(0),size))
                : parse_mail_addresses(raw.blob_view(0));
}
namespace {
bool has_packed_draft_versions(sqlite3* db) {
    Query columns(db,"PRAGMA table_info(draft_versions)");
    while (columns.next()) if (columns.text(1) == "raw_size") return true;
    return false;
}
}

void Store::remember_draft_version(Id id,std::string_view revision) {
    Savepoint transaction(db_);
    exec(R"sql(CREATE TABLE IF NOT EXISTS draft_versions(
        sequence INTEGER PRIMARY KEY, id INTEGER NOT NULL REFERENCES messages ON DELETE CASCADE,
        revision TEXT NOT NULL, raw BLOB NOT NULL, bytes INTEGER NOT NULL,
        packed BLOB, raw_size INTEGER NOT NULL DEFAULT 0, UNIQUE(id,revision));
        CREATE INDEX IF NOT EXISTS draft_versions_latest ON draft_versions(id,sequence DESC))sql");
    if (!has_packed_draft_versions(db_)) {
        exec("ALTER TABLE draft_versions ADD COLUMN packed BLOB;"
             "ALTER TABLE draft_versions ADD COLUMN raw_size INTEGER NOT NULL DEFAULT 0");
    }
    // Keep the existing compressed representation and leave packed rows empty
    // in the legacy column so earlier clients cannot mistake it for a message.
    Query add(db_,packedContents_
        ? "INSERT OR IGNORE INTO draft_versions(id,revision,raw,bytes,packed,raw_size) "
          "SELECT id,?2,CASE WHEN raw_size=0 THEN raw ELSE X'' END,length(raw),"
          "CASE WHEN raw_size<>0 THEN raw END,raw_size FROM contents WHERE id=?1"
        : "INSERT OR IGNORE INTO draft_versions(id,revision,raw,bytes) "
          "SELECT id,?2,raw,length(raw) FROM contents WHERE id=?1");
    add.number(1,id); add.text(2,revision); add.next();
    Query trim(db_,R"sql(DELETE FROM draft_versions WHERE id=?1 AND sequence NOT IN
        (SELECT sequence FROM draft_versions WHERE id=?1 ORDER BY sequence DESC LIMIT 3))sql");
    trim.number(1,id); trim.next();
    exec(R"sql(DELETE FROM draft_versions WHERE sequence IN (
        SELECT sequence FROM (
            SELECT sequence,SUM(bytes) OVER (ORDER BY sequence DESC) AS retained FROM draft_versions
        ) WHERE retained>201326592))sql");
    transaction.commit();
}
std::string Store::draft_version(Id id,std::string_view revision) {
    Query exists(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='draft_versions'");
    if (!exists.next()) return {};
    Query saved(db_,has_packed_draft_versions(db_)
        ? "SELECT CASE WHEN raw_size=0 THEN raw ELSE packed END,raw_size FROM draft_versions WHERE id=?1 AND revision=?2"
        : "SELECT raw,0 FROM draft_versions WHERE id=?1 AND revision=?2");
    saved.number(1,id); saved.text(2,revision);
    return saved.next() ? unpack_mail(saved.blob_view(0),saved.number(1)) : std::string{};
}
namespace {
std::optional<std::string> read_utf8_preview(sqlite3* db,Id id) {
    constexpr int characterLimit = 65537;
    constexpr int byteLimit = 4 * characterLimit + 1;
    sqlite3_blob* value{};
    const auto opened = sqlite3_blob_open(db,"main","messages","body",id,0,&value);
    const std::unique_ptr<sqlite3_blob,decltype(&sqlite3_blob_close)> blob(value,sqlite3_blob_close);
    if (opened == SQLITE_ERROR) return std::nullopt;
    check(db,opened);

    const auto size = sqlite3_blob_bytes(blob.get());
    if (!size) return std::string{};
    const auto count = std::min(size,byteLimit);
    std::string prefix(static_cast<size_t>(count),'\0');
    const auto read = sqlite3_blob_read(blob.get(),prefix.data(),count,0);
    if (read == SQLITE_ABORT) return std::nullopt;
    check(db,read);
    if (size <= characterLimit && prefix.find('\0') == prefix.npos) return prefix;

    // SQLite slices text by UTF-8 character and BLOB values by byte.
    Query type(db,"SELECT typeof(body) FROM messages WHERE id=?1");
    type.number(1,id);
    if (!type.next() || type.text(0) != "text") return std::nullopt;
    size_t offset = 0;
    for (int i = 0; i < characterLimit && offset < prefix.size() && prefix[offset]; ++i) {
        if (static_cast<unsigned char>(prefix[offset++]) < 0xc0) continue;
        while (offset < prefix.size() && (static_cast<unsigned char>(prefix[offset]) & 0xc0) == 0x80)
            ++offset;
    }
    // The extra byte lets us detect malformed sequences that run beyond the prefix.
    if (offset == prefix.size() && count < size) return std::nullopt;
    prefix.resize(offset);
    return prefix;
}
}

std::string Store::preview(Id id) const {
    if (!utf8Database_) {
        Query encoding(db_,"PRAGMA encoding");
        utf8Database_ = encoding.next() && encoding.text(0) == "UTF-8";
    }
    if (*utf8Database_) {
        if (const auto prefix = read_utf8_preview(db_,id)) return repair_korean(*prefix);
    }
    Query q(db_, "SELECT substr(body,1,65537) FROM messages WHERE id=?1");
    q.number(1,id);
    return q.next() ? repair_korean(q.text(0)) : std::string{};
}
Id Store::visit_contact_headers(const fs::path& file,
                               const std::function<void(std::string_view,std::string_view)>& consume,std::stop_token stop) {
    auto connection = open_summary_snapshot(file,stop);
    Query rows(connection.get(),"SELECT m.sender,m.recipients FROM messages m "
                               "WHERE EXISTS(SELECT 1 FROM locations WHERE id=m.id) ORDER BY m.id");
    Id count{};
    while (!stop.stop_requested() && rows.next()) {
        consume(rows.text_view(0),rows.text_view(1));
        ++count;
    }
    return count;
}

Id Store::scan_contacts(std::stop_token stop,const std::function<void(Id)>& progress,bool singleBatch) const {
    if (stop.stop_requested()) return 0;
    {
        Query ready(db_,"SELECT 1 FROM sqlite_master WHERE type='trigger' AND name='contact_scan_headers_update'");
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
                DROP TRIGGER IF EXISTS contact_scan_update;
                CREATE TRIGGER IF NOT EXISTS contact_scan_headers_update AFTER UPDATE OF sender,recipients ON messages
                    WHEN OLD.sender<>NEW.sender OR OLD.recipients<>NEW.recipients BEGIN
                    INSERT OR REPLACE INTO contact_scan_pending(message_id) VALUES(NEW.id);
                END;)sql");
            setup.commit();
        }
    }
    constexpr Id batchSize = 512;
    constexpr size_t maxCachedHeaders = 256;
    struct HeaderHash {
        using is_transparent = void;
        size_t operator()(std::string_view header) const { return std::hash<std::string_view>{}(header); }
    };
    std::unordered_set<std::string,HeaderHash,std::equal_to<>> parsedHeaders;
    parsedHeaders.reserve(maxCachedHeaders);
    std::unordered_set<std::wstring> distinct;
    bool started = false;
    while (!stop.stop_requested()) {
        std::map<std::wstring,fw3::contacts::Contact> found;
        parsedHeaders.clear();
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
                for (int column : {2,3}) {
                    const auto header = query.text_view(column);
                    if (header.empty()) continue;
                    // Repeating an identical header cannot change the merged contacts in this batch.
                    // Only keep short headers so unusually large recipient lists do not occupy the cache.
                    if (header.size() <= 4096) {
                        if (parsedHeaders.contains(header)) continue;
                        if (parsedHeaders.size() < maxCachedHeaders) parsedHeaders.emplace(header);
                    }
                    gather(wide(repair_korean(header)));
                }
            }
        };
        {
            Query history(db_,R"sql(SELECT m.id,p.ticket,m.sender,m.recipients
                FROM messages m LEFT JOIN contact_scan_pending p ON p.message_id=m.id
                WHERE m.id>(SELECT last_id FROM contact_scan_state WHERE singleton=1) ORDER BY m.id LIMIT ?1)sql");
            history.number(1,batchSize);
            consume(history);
        }
        const auto historicalLast = last;
        if (!rows) {
            Query pending(db_,R"sql(SELECT m.id,p.ticket,m.sender,m.recipients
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

Store::ContactScanResult Store::scan_mailbox_contacts(const fs::path& file,std::stop_token stop,
                                                      const std::function<void(Id)>& progress) {
    if (stop.stop_requested()) return ContactScanResult::finished;
    std::error_code error;
    if (!fs::is_regular_file(file,error)) return ContactScanResult::unavailable;
    std::optional<Store> store;
    try {
        {
            const Store snapshot(file,true,250,CacheUse::metadata,OpenMode::readOnly);
            Query ready(snapshot.db_,"SELECT 1 FROM sqlite_master WHERE type='trigger' AND name='contact_scan_headers_update'");
            const auto sql = ready.next()
                ? "SELECT EXISTS(SELECT 1 FROM messages WHERE id>coalesce((SELECT last_id FROM contact_scan_state WHERE singleton=1),0))"
                  " OR EXISTS(SELECT 1 FROM contact_scan_pending)"
                : "SELECT EXISTS(SELECT 1 FROM messages)";
            Query work(snapshot.db_,sql);
            if (work.next() && !work.number(0)) return ContactScanResult::finished;
        }
        if (stop.stop_requested()) return ContactScanResult::finished;
        store.emplace(file,true,250);
    } catch (const SqliteFailure& failure) {
        return failure.busy() ? ContactScanResult::retry : ContactScanResult::unavailable;
    } catch (const std::runtime_error&) {
        return ContactScanResult::unavailable;
    }
    try {
        store->scan_contacts(stop,progress);
        return ContactScanResult::finished;
    } catch (const SqliteFailure& failure) {
        return failure.busy() ? ContactScanResult::retry : ContactScanResult::unavailable;
    } catch (const std::exception&) {
        // The shared address book may be busy even if the mailbox is readable.
        return ContactScanResult::retry;
    }
}
bool Store::may_have_mime_parts(Id id,bool includeHtml) const {
    constexpr int headerBytes = 16 * 1024;
    Query query(db_,packedContents_ ?
        "SELECT CASE WHEN raw_size=0 AND length(raw)<=?2 THEN lower(CAST(raw AS TEXT)) END,raw_size FROM contents WHERE id=?1" :
        "SELECT CASE WHEN length(raw)<=?2 THEN lower(CAST(raw AS TEXT)) END,0 FROM contents WHERE id=?1");
    query.number(1,id);
    query.number(2,headerBytes);
    if (!query.next()) return false;
    if (query.number(1)) return true;
    const bool prefixOnly = query.is_null(0);
    auto raw = query.text(0);
    if (prefixOnly) {
        // substr(raw, ...) materializes the entire SQLite BLOB before slicing it.
        sqlite3_blob* value{};
        check(db_,sqlite3_blob_open(db_,"main","contents","raw",id,0,&value));
        const std::unique_ptr<sqlite3_blob,decltype(&sqlite3_blob_close)> blob(value,sqlite3_blob_close);
        const auto count = std::min(sqlite3_blob_bytes(blob.get()),headerBytes);
        raw.resize(static_cast<size_t>(count));
        check(db_,sqlite3_blob_read(blob.get(),raw.data(),count,0));
        for (auto& ch : raw) ch = static_cast<char>(fold_ascii(static_cast<unsigned char>(ch)));
    }
    const auto boundary = std::min(raw.find("\r\n\r\n"),raw.find("\n\n"));
    if (prefixOnly && boundary == raw.npos) return true;
    const auto headers = std::string_view(raw).substr(0,boundary);
    if (headers.find("content-disposition:") != headers.npos) return true;
    constexpr std::string_view field = "content-type:";
    const auto type = headers.find(field);
    if (type == headers.npos) return false;
    const auto start = headers.find_first_not_of(" \t\r\n",type+field.size());
    if (start == headers.npos) return false;
    const auto end = headers.find_first_of("; \t\r\n",start);
    const auto media = headers.substr(start,end == headers.npos ? end : end-start);
    return media != "text/plain" && (includeHtml || media != "text/html");
}
bool is_sent_folder(std::string_view folder) {
    if (const auto slash = folder.rfind('/'); slash != folder.npos) folder.remove_prefix(slash+1);
    std::string name(folder);
    for (auto& c : name) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    return name == "sent" || name == "sent mail" || name == "sent items" || name == "보낸 편지함" ||
        name == "보낸편지함" || name == "보낸메일함";
}

bool Store::in_sent_folder(Id id) const {
    Query folders(db_,"SELECT folder FROM locations WHERE id=?1");
    folders.number(1,id);
    while (folders.next())
        if (is_sent_folder(folders.text_view(0))) return true;
    return false;
}

namespace {
constexpr auto historyImageFlag = "(p.image OR p.embedded)";
}

const char* Store::file_history_image_column() const {
    Query columns(db_,"PRAGMA table_info(file_history_parts)");
    bool exists = false;
    while (columns.next()) {
        exists = true;
        if (columns.text_view(1) == "image") return historyImageFlag;
    }
    return exists ? "p.embedded" : nullptr;
}

void Store::ensure_file_history() const {
    if (file_history_image_column() == historyImageFlag) return;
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
    if (file_history_image_column() != historyImageFlag)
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

namespace {
constexpr auto markHistoryOutgoing = "INSERT INTO file_history_messages VALUES(?1,0,1) "
    "ON CONFLICT(id) DO UPDATE SET outgoing=1 WHERE outgoing=0";

class HistoryWriter {
public:
    explicit HistoryWriter(sqlite3* db)
        : db_(db), state_(db,"INSERT INTO file_history_messages VALUES(?1,2,?2) ON CONFLICT(id) DO UPDATE "
                            "SET ready=2,outgoing=max(outgoing,excluded.outgoing)"),
          clear_(db,"DELETE FROM file_history_parts WHERE id=?1") {}

    void index(Id id,const Message& message,bool outgoing) {
        state_.number(1,id); state_.number(2,outgoing); state_.next(); state_.reset();
        clear_.number(1,id); clear_.next(); clear_.reset();
        // Only MIME parts belong to file history. The viewer's remote image cache is separate.
        if (message.attachments.empty()) return;
        if (!part_) part_.emplace(db_,"INSERT INTO file_history_parts(id,part,name,bytes,embedded,image) VALUES(?1,?2,?3,?4,?5,?6)");
        auto& part = *part_;
        const auto embedded = inline_image_parts(message);
        for (size_t i = 0; i < message.attachments.size(); ++i) {
            const auto& file = message.attachments[i];
            part.number(1,id); part.number(2,i);
            part.text(3,file.name.empty() ? "attachment" : file.name);
            part.number(4,file.indexedBytes == SIZE_MAX ? file.data.size() : file.indexedBytes);
            part.number(5,embedded[i]); part.number(6,is_history_image(file)); part.next(); part.reset();
        }
    }

private:
    sqlite3* db_;
    Query state_, clear_;
    std::optional<Query> part_;
};
}

void Store::index_file_history(Id id,const Message& message,bool outgoing) const {
    HistoryWriter(db_).index(id,message,outgoing);
}

void Store::mark_file_history_outgoing(Id id) const {
    Query state(db_,markHistoryOutgoing);
    state.number(1,id); state.next();
}

bool Store::file_history_needs_scan() const {
    Query state(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='file_history_backfill'");
    const auto sql = state.next()
        ? "SELECT EXISTS(SELECT 1 FROM contents WHERE id>coalesce((SELECT last_id FROM file_history_backfill WHERE singleton=1),0))"
          " OR EXISTS(SELECT 1 FROM file_history_messages h JOIN contents c ON c.id=h.id WHERE h.ready<2)"
        : "SELECT EXISTS(SELECT 1 FROM contents)";
    Query work(db_,sql);
    return work.next() && work.number(0) != 0;
}

std::optional<Id> Store::try_file_history_revision() const {
    const NoBusyWait nowait(db_,busyMs_);
    try {
        Query present(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='file_history_catalog_revision'");
        if (!present.next()) return std::nullopt;
        Query row(db_,"SELECT revision FROM file_history_catalog_revision WHERE id=1");
        return row.next() ? std::optional{row.number(0)} : std::nullopt;
    } catch (const SqliteFailure& error) {
        if (!error.busy()) throw;
        return std::nullopt;
    }
}

void Store::enable_file_history_revision() {
    if (try_file_history_revision() || !file_history_image_column()) return;
    Savepoint setup(db_);
    exec("CREATE TABLE IF NOT EXISTS file_history_catalog_revision("
         "id INTEGER PRIMARY KEY CHECK(id=1),revision INTEGER NOT NULL);"
         "INSERT OR IGNORE INTO file_history_catalog_revision VALUES(1,0)");
    constexpr auto advance = " BEGIN UPDATE file_history_catalog_revision SET revision=revision+1 WHERE id=1; END;";
    for (const auto table : {"file_history_messages","file_history_parts","locations","folders","messages"}) {
        for (const auto action : {"INSERT","DELETE","UPDATE"}) {
            const auto trigger = std::string("CREATE TRIGGER IF NOT EXISTS file_history_catalog_") + table + '_' + action +
                " AFTER " + action +
                (std::string_view(table) == "messages" && std::string_view(action) == "UPDATE"
                 ? " OF id,account,sort_date,subject,date" : "") + " ON " + table + advance;
            exec(trigger.c_str());
        }
    }
    setup.commit();
}

void Store::scan_file_history(std::stop_token stop,const std::function<void()>& updated) {
    if (stop.stop_requested() || is_read_only()) return;
    auto path = wide(sqlite3_db_filename(db_,"main"));
    if (!path.empty()) CharLowerBuffW(path.data(),static_cast<DWORD>(path.size()));
    const auto mutexName = L"Local\\FW3MailFileHistory-" + wide(sha256(utf8(path)));
    const std::unique_ptr<void,decltype(&CloseHandle)> mutex(CreateMutexW(nullptr,FALSE,mutexName.c_str()),CloseHandle);
    if (!mutex) throw std::runtime_error("Could not serialize mailbox file history indexing");
    for (;;) {
        if (stop.stop_requested()) return;
        const auto wait = WaitForSingleObject(mutex.get(),120);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) break;
        if (wait != WAIT_TIMEOUT) throw std::runtime_error("Could not acquire mailbox file history index");
    }
    struct Release { HANDLE mutex; ~Release() { ReleaseMutex(mutex); } } release{mutex.get()};
    if (stop.stop_requested()) return;
    ensure_file_history();
    enable_file_history_revision();
    Id after{};
    {
        Query progress(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='file_history_backfill'");
        if (!progress.next()) {
            Savepoint setup(db_);
            exec(R"sql(
                CREATE TABLE IF NOT EXISTS file_history_backfill (
                    singleton INTEGER PRIMARY KEY CHECK(singleton=1), last_id INTEGER NOT NULL);
                INSERT OR IGNORE INTO file_history_backfill VALUES(1,0);
                CREATE INDEX IF NOT EXISTS file_history_pending ON file_history_messages(id) WHERE ready<2;
                CREATE TRIGGER IF NOT EXISTS file_history_queue_insert AFTER INSERT ON contents BEGIN
                    INSERT OR IGNORE INTO file_history_messages(id) VALUES(NEW.id);
                END;
                CREATE TRIGGER IF NOT EXISTS file_history_queue_update AFTER UPDATE OF raw ON contents BEGIN
                    INSERT OR IGNORE INTO file_history_messages(id) VALUES(NEW.id);
                END;
            )sql");
            setup.commit();
        }
        Query last(db_,"SELECT last_id FROM file_history_backfill WHERE singleton=1");
        if (last.next()) after = last.number(0);
    }
    // Once the historical scan is complete, the contents triggers queue every new or changed message.
    // A maximum watermark also makes older clients use the same pending queue.
    constexpr Id backfillComplete = INT64_MAX;
    bool backfill = after != backfillComplete;
    if (!backfill) after = 0;
    constexpr int batchLimit = 128;
    Query unindexed(db_,"SELECT c.id FROM contents c LEFT JOIN file_history_messages h ON h.id=c.id "
                        "WHERE c.id>?1 AND (h.ready IS NULL OR h.ready<2) ORDER BY c.id LIMIT ?2");
    unindexed.number(2,batchLimit);
    Query changed(db_,"SELECT h.id FROM file_history_messages h JOIN contents c ON c.id=h.id "
                      "WHERE h.ready<2 AND h.id>?1 ORDER BY h.id LIMIT ?2");
    changed.number(2,batchLimit);
    Query locations(db_,"SELECT folder FROM locations WHERE id=?1");
    Query advance(db_,"UPDATE file_history_backfill SET last_id=max(last_id,?1) WHERE singleton=1");
    HistoryWriter writer(db_);
    while (!stop.stop_requested()) {
        const auto revision = data_version();
        std::vector<Id> ids;
        {
            auto& pending = backfill ? unindexed : changed;
            pending.number(1,after);
            while (pending.next()) ids.push_back(pending.number(0));
            pending.reset();
        }
        if (ids.empty()) {
            if (!backfill) break;
            advance.number(1,backfillComplete); advance.next(); advance.reset();
            backfill = false;
            after = 0;
            continue;
        }
        std::vector<std::pair<Id,Message>> batch;
        batch.reserve(ids.size());
        // Amortize durable writes for small messages while bounding the work retried after a concurrent write.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(25);
        for (const auto id : ids) {
            if (stop.stop_requested()) return;
            Message metadata;
            if (may_have_mime_parts(id)) {
                try { metadata = parse_attachment_metadata(raw(id)); }
                catch (const std::exception&) { if (data_version() != revision) break; throw; }
            }
            metadata.body = std::string{};
            batch.emplace_back(id,std::move(metadata));
            if (std::chrono::steady_clock::now() >= deadline) break;
        }
        if (stop.stop_requested()) return;
        if (batch.empty() || data_version() != revision) continue;
        const auto lastIndexed = batch.back().first;
        begin();
        try {
            if (data_version() != revision) { rollback(); continue; }
            for (const auto& [id,message] : batch) {
                bool outgoing = false;
                locations.number(1,id);
                while (locations.next()) outgoing |= is_sent_folder(locations.text(0));
                locations.reset();
                writer.index(id,message,outgoing);
            }
            if (backfill) {
                advance.number(1,lastIndexed); advance.next(); advance.reset();
            }
            commit();
        } catch (...) { rollback(); throw; }
        after = lastIndexed;
        if (updated) updated();
    }
}

namespace {
constexpr auto historyColumns =
    "m.id,p.part,p.name,p.bytes,p.embedded,m.subject,m.sender,m.recipients,m.date,m.sort_date,h.outgoing,";
constexpr auto historyPageColumns =
    "m.id,p.part,p.name,p.bytes,p.embedded,m.subject,'','',m.date,m.sort_date,h.outgoing,";
constexpr auto historyIndexJoin =
    " FROM file_history_parts p JOIN file_history_messages h ON h.id=p.id";
constexpr auto historyJoin =
    " FROM file_history_parts p JOIN file_history_messages h ON h.id=p.id JOIN messages m ON m.id=p.id";
// Start with draft folders and use the (folder,id) key to avoid visiting every message location.
constexpr auto draftHistoryFilter = R"sql(
        AND p.id NOT IN (
            SELECT l.id FROM folders f CROSS JOIN locations l ON l.folder=f.name WHERE l.id IS NOT NULL AND
            (lower(f.name) IN ('draft','drafts','초안','임시보관함') OR
             lower(f.name) GLOB '*/draft' OR lower(f.name) GLOB '*/drafts' OR
             f.name GLOB '*/초안' OR f.name GLOB '*/임시보관함')))sql";

void exclude_history_accounts(std::string& select,std::span<const std::string> excludedAccounts) {
    if (!excludedAccounts.empty()) {
        select += " AND m.account NOT IN (?";
        for (size_t i = 1; i < excludedAccounts.size(); ++i) select += ",?";
        select += ')';
    }
}

std::string history_filter(const char* image,std::span<const std::string> excludedAccounts) {
    auto where = std::string(" WHERE h.ready>0 AND (?1=0 OR ") + image + ')' + draftHistoryFilter;
    exclude_history_accounts(where,excludedAccounts);
    return where;
}

std::string history_page_query(const char* image) {
    return std::string("SELECT ") + historyPageColumns + image + historyJoin + " WHERE p.id=?1 AND p.part=?2 AND h.ready>0";
}

void bind_history(Query& query,bool imagesOnly,std::span<const std::string> excludedAccounts) {
    query.number(1,imagesOnly);
    for (size_t i = 0; i < excludedAccounts.size(); ++i) query.text(static_cast<int>(i + 2),excludedAccounts[i]);
}

HistoryFile read_history_file(const Query& files) {
    return {files.number(0),static_cast<unsigned>(files.number(1)),files.text(2),repair_korean(files.text(5)),
        repair_korean(files.text(6)),repair_korean(files.text(7)),files.text(8),files.text(9),
        static_cast<std::uint64_t>(files.number(3)),files.number(10) != 0,files.number(4) != 0,files.number(11) != 0};
}
}

void Store::file_history(const std::function<void(HistoryFile)>& visit,std::stop_token stop,bool imagesOnly,
                         std::span<const std::string> excludedAccounts) const {
    const auto* image = file_history_image_column();
    if (!image) return;
    const auto select = std::string("SELECT ") + historyColumns + image + historyJoin + history_filter(image,excludedAccounts) +
        " ORDER BY m.sort_date DESC,m.id DESC,p.part";
    Query files(db_,select.c_str());
    bind_history(files,imagesOnly,excludedAccounts);
    while (!stop.stop_requested() && files.next())
        visit(read_history_file(files));
}

void Store::file_history_names(const std::function<void(HistoryFileName)>& visit,std::stop_token stop,
                               std::span<const std::string> excludedAccounts) const {
    const auto* image = file_history_image_column();
    if (!image) return;
    const auto select = std::string("SELECT m.id,p.part,p.name,CAST(m.sort_date AS INTEGER),p.bytes,h.outgoing,p.embedded,") +
        image + historyJoin + history_filter(image,excludedAccounts);
    Query files(db_,select.c_str());
    bind_history(files,false,excludedAccounts);
    while (!stop.stop_requested() && files.next()) {
        visit({{files.number(0),static_cast<unsigned>(files.number(1))},wide(files.text(2)),
            files.number(3),static_cast<std::uint64_t>(files.number(4)),files.number(5) != 0,
            files.number(7) != 0,files.number(6) != 0});
    }
}

void Store::file_history_subjects(std::span<const Id> ids,const std::function<void(Id,std::wstring)>& visit,
                                  std::stop_token stop) const {
    if (ids.empty() || stop.stop_requested()) return;
    Savepoint snapshot(db_);
    Query query(db_,"SELECT subject FROM messages WHERE id=?1");
    for (const auto id : ids) {
        if (stop.stop_requested()) break;
        query.number(1,id);
        if (query.next()) visit(id,wide(repair_korean(query.text_view(0))));
        query.reset();
    }
    snapshot.commit();
}

void Store::search_file_history(const std::function<bool(std::wstring_view)>& matches,
                                const std::function<void(HistoryFile)>& visit,
                                std::span<const std::string> excludedAccounts) const {
    const auto* image = file_history_image_column();
    if (!image) return;
    if (!matches) {
        const auto select = std::string("SELECT ") + historyPageColumns + image + historyJoin +
            history_filter(image,excludedAccounts) + " ORDER BY p.id,p.part";
        Query files(db_,select.c_str());
        bind_history(files,false,excludedAccounts);
        while (files.next()) visit(read_history_file(files));
        return;
    }
    // Both statements share one read snapshot while the candidate cursor is active.
    const auto select = std::string("SELECT p.id,p.part,p.name") + historyIndexJoin + " WHERE h.ready>0" +
        draftHistoryFilter + " ORDER BY p.id,p.part";
    Query names(db_,select.c_str());
    auto details = history_page_query(image);
    exclude_history_accounts(details,excludedAccounts);
    Query file(db_,details.c_str());
    for (size_t i = 0; i < excludedAccounts.size(); ++i) file.text(static_cast<int>(i + 3),excludedAccounts[i]);
    FileHistoryNameMatch<char> checkedNames;
    const auto matches_name = [&](std::string_view source) {
        auto name = wide(source);
        std::replace_if(name.begin(),name.end(),[](wchar_t ch) { return ch < 32; },L' ');
        return matches(name);
    };
    while (names.next()) {
        if (!checkedNames(names.text_view(2),matches_name)) continue;
        file.number(1,names.number(0));
        file.number(2,names.number(1));
        if (file.next()) visit(read_history_file(file));
        file.reset();
    }
}

std::vector<std::optional<HistoryFile>> Store::file_history_page(std::span<const HistoryFileKey> keys,
                                                                std::stop_token stop) const {
    if (keys.empty() || stop.stop_requested()) return {};
    const auto* image = file_history_image_column();
    if (!image) return std::vector<std::optional<HistoryFile>>(keys.size());
    const auto select = history_page_query(image);
    // Keep all lookups on the same SQLite snapshot while other sessions update mail.
    // Resetting the statement between keys then preserves the transaction and its read lock.
    Savepoint snapshot(db_);
    Query file(db_,select.c_str());
    std::vector<std::optional<HistoryFile>> result;
    result.reserve(keys.size());
    for (const auto& key : keys) {
        if (stop.stop_requested()) break;
        file.number(1,key.id); file.number(2,key.part);
        if (file.next()) result.emplace_back(read_history_file(file));
        else result.emplace_back(std::nullopt);
        file.reset();
    }
    snapshot.commit();
    return result;
}

std::optional<std::vector<HistoryFile>> Store::cached_file_history(Id id) const {
    Query schema(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='file_history_messages'");
    if (!schema.next()) return std::nullopt;
    Query state(db_,"SELECT 1 FROM file_history_messages WHERE id=?1 AND ready=2");
    state.number(1,id);
    if (!state.next()) return std::nullopt;
    std::vector<HistoryFile> result;
    // The optional image flag was appended to this table in newer mailboxes.
    Query files(db_,"SELECT * FROM file_history_parts WHERE id=?1 ORDER BY part");
    const bool hasImageFlag = files.columns() > 5;
    files.number(1,id);
    while (files.next()) {
        HistoryFile file;
        file.id=id; file.part=static_cast<unsigned>(files.number(1)); file.name=files.text(2);
        file.bytes=static_cast<std::uint64_t>(files.number(3)); file.embedded=files.number(4) != 0;
        file.image = !hasImageFlag || files.number(5) != 0;
        result.push_back(std::move(file));
    }
    return result;
}

Store::PreparedSave Store::prepare_save(std::string_view bytes,bool prepack) const {
    if (bytes.empty() || bytes.size() > maxMessageBytes) throw std::runtime_error("Invalid message size");
    PreparedSave prepared{bytes,parse_attachment_metadata(bytes),std::nullopt};
    if (prepack) prepared.packed = packedContents_ ? pack_mail(bytes) : std::string{};
    return prepared;
}

Id Store::save(std::string_view folder, std::string_view bytes, bool unread, bool flagged,
               std::string_view source, Id draft, std::string_view sortDate) {
    return save_prepared(folder,prepare_save(bytes,source.empty()),unread,flagged,source,draft,sortDate);
}

Id Store::save_prepared(std::string_view folder,const PreparedSave& prepared,bool unread,bool flagged,
                        std::string_view source,Id draft,std::string_view sortDate) {
    const auto& parsed = prepared.indexed;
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
    content.number(1,id);
    bind_mail_content(content,prepared.raw,packedContents_,prepared.packed);
    content.next();
    index_file_history(id,parsed,is_sent_folder(folder));
    Query location(db_, "INSERT OR IGNORE INTO locations VALUES(?1,?2)");
    location.text(1, folder); location.number(2, id); location.next();
    transaction.commit();
    return id;
}
void Store::mark(Id id, bool unread) {
    Query q(db_, "UPDATE messages SET unread=?1 WHERE id=?2");
    q.number(1, unread); q.number(2, id); q.next();
    if (!sqlite3_changes(db_)) throw std::runtime_error("Message ID does not exist");
}
bool Store::has_folder(std::string_view folder,bool occupiedOnly) const {
    Query q(db_,occupiedOnly ? "SELECT 1 FROM locations WHERE folder=?1 LIMIT 1" :
                               "SELECT 1 FROM folders WHERE name=?1");
    q.text(1,folder);
    return q.next();
}
Id Store::mark_folder_read(std::string_view folder,std::string_view account,std::string_view sourcePrefix,
                           std::stop_token stop) try {
    if (stop.stop_requested()) throw std::runtime_error("읽음 상태 변경을 취소했습니다.");
    struct Progress {
        sqlite3* db;
        ~Progress() { sqlite3_progress_handler(db,0,nullptr,nullptr); }
    } progress{db_};
    if (stop.stop_possible())
        sqlite3_progress_handler(db_,1000,[](void* state) {
            return static_cast<int>(static_cast<const std::stop_token*>(state)->stop_requested());
        },&stop);
    const auto sparse = [&] {
        if (!has_unread_index(db_)) return false;
        Query probe(db_,"SELECT 1 FROM messages INDEXED BY message_unread WHERE unread=1 LIMIT 1 OFFSET 32");
        return !probe.next();
    }();
    constexpr std::string_view filters =
        " AND (?2='' OR m.account=?2) AND (?3='' OR substr(m.source,1,length(?3))=?3)";
    const auto bind = [&](Query& query) {
        query.text(1,folder);
        query.text(2,account);
        query.text(3,sourcePrefix);
    };
    // The bounded probe keeps small-folder updates cheap even when other folders have many unread messages.
    const auto targets = std::string(sparse
        ? "SELECT m.id FROM messages m INDEXED BY message_unread CROSS JOIN locations l "
          "ON l.folder=?1 AND l.id=m.id WHERE m.unread=1"
        : "SELECT m.id FROM locations l CROSS JOIN messages m ON m.id=l.id WHERE l.folder=?1 AND m.unread<>0") +
        std::string(filters);
    if (sparse) {
        // An already-read folder does not need to acquire the mailbox's write lock.
        const auto sql = targets + " LIMIT 1";
        Query pending(db_,sql.c_str());
        bind(pending);
        if (!pending.next()) return 0;
    }
    if (stop.stop_requested()) throw std::runtime_error("읽음 상태 변경을 취소했습니다.");
    const auto sql = "UPDATE messages SET unread=0 WHERE id IN (" + targets + ')';
    Query update(db_,sql.c_str());
    bind(update);
    update.next();
    return sqlite3_changes(db_);
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("읽음 상태 변경을 취소했습니다.");
    throw;
}
void Store::flag(Id id, bool flagged) {
    row(id);
    Query q(db_, "UPDATE messages SET flagged=?1 WHERE id=?2");
    q.number(1, flagged); q.number(2, id); q.next();
}
void Store::move(Id id, std::string_view folder,std::string_view source) {
    Savepoint transaction(db_);
    const auto original = row(id,source);
    if (!original.local_mail_state()) throw std::runtime_error("Use a Gmail folder operation for a synced message");
    if (!original.account.empty() && !is_mailbox_folder(folder))
        throw std::runtime_error("사서함 안의 폴더를 선택하세요.");
    Query pending(db_, "SELECT 1 FROM sending WHERE id=?1");
    pending.number(1, id);
    if (pending.next()) throw std::runtime_error("Draft has a send in progress or an unknown delivery result");
    create_folder(folder);
    Query add(db_, "INSERT OR IGNORE INTO locations VALUES(?1,?2)");
    add.text(1, folder); add.number(2, id); add.next();
    if (folder == trash) record_trash_origins(db_,id);
    Query remove(db_, "DELETE FROM locations WHERE id=?1 AND folder<>?2");
    remove.number(1,id);
    remove.text(2,folder);
    remove.next();
    transaction.commit();
}
void Store::move_between_folders(Id id,std::string_view source,std::string_view target) {
    if (!is_mailbox_folder(source) || !is_mailbox_folder(target))
        throw std::runtime_error("사서함 안의 폴더를 선택하세요.");
    if (source == target) return;
    Savepoint transaction(db_);
    if (!row(id,source).local_mail_state()) throw std::runtime_error("동기화된 메일은 이 사서함의 폴더에 복사할 수 있습니다.");
    Query pending(db_,"SELECT 1 FROM sending WHERE id=?1");
    pending.number(1,id);
    if (pending.next()) throw std::runtime_error("발송 처리 중인 메일은 이동할 수 없습니다.");
    Query exists(db_,"SELECT 1 FROM folders WHERE name=?1");
    exists.text(1,target);
    if (!exists.next()) throw std::runtime_error("대상 폴더를 찾을 수 없습니다.");
    Query add(db_,"INSERT OR IGNORE INTO locations VALUES(?1,?2)");
    add.text(1,target);
    add.number(2,id);
    add.next();
    if (target == trash) record_trash_origins(db_,id,source);
    Query remove(db_,"DELETE FROM locations WHERE id=?1 AND folder=?2");
    remove.number(1,id);
    remove.text(2,source);
    remove.next();
    transaction.commit();
}

bool Store::has_restore_folders(Id id) const {
    if (!has_trash_origins(db_)) return false;
    Query q(db_,"SELECT 1 FROM trash_origins WHERE id=?1 LIMIT 1");
    q.number(1,id);
    return q.next();
}

void Store::restore(Id id,std::string_view target) {
    if (target == trash) throw std::runtime_error("휴지통이 아닌 복원 대상 폴더를 선택하세요.");
    if (!target.empty()) {
        move_between_folders(id,trash,target);
        return;
    }
    Savepoint transaction(db_);
    if (!row(id,trash).local_mail_state()) throw std::runtime_error("이 메일은 서버에서 복원해야 합니다.");
    Query pending(db_,"SELECT 1 FROM sending WHERE id=?1");
    pending.number(1,id);
    if (pending.next()) throw std::runtime_error("발송 처리 중인 메일은 이동할 수 없습니다.");
    if (!has_restore_folders(id)) throw std::runtime_error("원래 폴더를 찾을 수 없습니다. 복원할 폴더를 선택하세요.");
    Query add(db_,"INSERT OR IGNORE INTO locations(folder,id) SELECT folder,id FROM trash_origins WHERE id=?1");
    add.number(1,id);
    add.next();
    Query remove(db_,"DELETE FROM locations WHERE id=?1 AND folder='Trash'");
    remove.number(1,id);
    remove.next();
    transaction.commit();
}
TrashPurge Store::empty_local_trash(std::stop_token stop) try {
    const auto check_cancelled = [&] {
        if (stop.stop_requested()) throw std::runtime_error("휴지통 비우기를 취소했습니다.");
    };
    check_cancelled();
    Savepoint transaction(db_);
    struct Progress {
        sqlite3* db;
        ~Progress() { sqlite3_progress_handler(db,0,nullptr,nullptr); }
    } progress{db_};
    sqlite3_progress_handler(db_,1000,[](void* state) {
        return static_cast<int>(static_cast<const std::stop_token*>(state)->stop_requested());
    },&stop);
    constexpr auto availableTrash =
        " FROM locations t JOIN messages m ON m.id=t.id WHERE t.folder='Trash'"
        " AND NOT EXISTS (SELECT 1 FROM sending s WHERE s.id=t.id)";
    constexpr auto lastCopy =
        " AND NOT EXISTS (SELECT 1 FROM locations other WHERE other.id=t.id AND other.folder<>'Trash')";
    const auto discarded = std::string(availableTrash) +
        " AND m.account<>'' AND m.source GLOB 'pop3:*'" + lastCopy;
    const bool discardPop = [&] {
        const auto sql = "SELECT 1" + discarded + " LIMIT 1";
        Query found(db_,sql.c_str());
        return found.next();
    }();
    if (discardPop) {
        // Keep only the UIDL identity so a later receive can skip the server copy.
        exec("CREATE TABLE IF NOT EXISTS pop3_discarded(account TEXT NOT NULL,source TEXT NOT NULL,"
             " PRIMARY KEY(account,source)) WITHOUT ROWID");
        const auto sql = "INSERT OR IGNORE INTO pop3_discarded SELECT m.account,m.source" + discarded;
        exec(sql.c_str());
    }

    const auto localTrash = std::string(availableTrash) + " AND (m.account='' OR m.source GLOB 'pop3:*')";
    TrashPurge result;
    const auto deleteMessages = "DELETE FROM messages WHERE id IN (SELECT t.id" + localTrash + lastCopy + ')';
    exec(deleteMessages.c_str());
    result.deleted = sqlite3_changes(db_);
    const auto removeCopies = "DELETE FROM locations WHERE folder='Trash' AND id IN (SELECT t.id" + localTrash + ')';
    exec(removeCopies.c_str());
    result.removedCopies = sqlite3_changes(db_);
    {
        Query pending(db_,"SELECT count(*) FROM locations t JOIN messages m ON m.id=t.id "
                          "JOIN sending s ON s.id=t.id WHERE t.folder='Trash' AND (m.account='' OR m.source GLOB 'pop3:*')");
        if (pending.next()) result.pending = pending.number(0);
    }
    check_cancelled();
    transaction.commit();
    return result;
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("휴지통 비우기를 취소했습니다.");
    throw;
}
Id Store::copy_to_local(Id id,std::string_view folder,const Store* source) {
    validate_local_folder(folder);
    Savepoint transaction(db_);
    Query exists(db_,"SELECT 1 FROM folders WHERE name=?1");
    exists.text(1,folder);
    if (!exists.next()) throw std::runtime_error("대상 폴더를 찾을 수 없습니다.");
    const auto& origin = source ? *source : *this;
    const auto original = origin.row(id);
    const auto copied = save(folder,origin.raw(id),original.unread,original.flagged);
    transaction.commit();
    return copied;
}

void Store::copy_from_mailbox(const Store& source,std::span<const Id> ids,std::string_view folder,
                              std::optional<Id> expectedRevision,std::stop_token stop,
                              const std::function<void(size_t,size_t)>& progress,bool forMove) {
    const fs::path originPath(wide(sqlite3_db_filename(source.db_,"main")));
    const fs::path targetPath(wide(sqlite3_db_filename(db_,"main")));
    if (same_store_path(originPath,targetPath) || fs::equivalent(originPath,targetPath))
        throw std::invalid_argument("다른 사서함 파일을 선택하세요.");
    if (!is_mailbox_folder(folder) || folder == drafts || folder == trash)
        throw std::invalid_argument("복사할 수 있는 사서함 폴더를 선택하세요.");

    Savepoint snapshot(source.db_);
    if (expectedRevision && source.view_revision() != *expectedRevision)
        throw std::runtime_error("메일 목록이 바뀌었습니다. 다시 선택하세요.");
    Savepoint transaction(db_);
    {
        Query exists(db_,"SELECT 1 FROM folders WHERE name=?1");
        exists.text(1,folder);
        if (!exists.next()) throw std::runtime_error("대상 폴더를 찾을 수 없습니다.");
    }
    Query original(source.db_,source.packedContents_
        ? "SELECT m.unread,m.flagged,m.sort_date,c.raw,c.raw_size FROM messages m JOIN contents c ON c.id=m.id WHERE m.id=?1"
        : "SELECT m.unread,m.flagged,m.sort_date,c.raw,0 FROM messages m JOIN contents c ON c.id=m.id WHERE m.id=?1");
    Query date(db_,"UPDATE messages SET sort_date=?1 WHERE id=?2 AND sort_date<>?1");
    Query findTransfer(db_,"SELECT m.id FROM messages m JOIN locations l ON l.id=m.id "
                           "WHERE m.account='' AND m.source>=?1 AND m.source<?1||';' AND l.folder=?2");
    size_t done{};
    if (progress) progress(done,ids.size());
    for (const auto id : ids) {
        if (stop.stop_requested()) throw std::runtime_error("메일 복사를 취소했습니다.");
        original.number(1,id);
        if (!original.next()) throw std::runtime_error("복사할 메일을 찾을 수 없습니다.");
        const auto stored = original.blob_view(3);
        const auto size = original.number(4);
        const auto unpacked = size ? unpack_mail(stored,size) : std::string{};
        const auto raw = size ? std::string_view(unpacked) : stored;
        auto transferKey = forMove ? "transfer:" + sha256(utf8(originPath.native()) + '\n' +
            std::to_string(id) + '\n' + std::string(folder) + '\n' + sha256(raw)) : std::string{};
        if (forMove) {
            findTransfer.text(1,transferKey);
            findTransfer.text(2,folder);
            const bool exists = findTransfer.next();
            findTransfer.reset();
            if (exists) {
                original.reset();
                if (progress) progress(++done,ids.size());
                continue;
            }
            Query displaced(db_,"SELECT 1 FROM messages WHERE account='' AND source=?1");
            displaced.text(1,transferKey);
            if (displaced.next()) transferKey += ":" + random_hex(8);
        }
        const bool reusePacked = packedContents_ && size > 0;
        // Inspect the decoded MIME for the destination indexes while retaining its validated compressed bytes.
        auto prepared = prepare_save(raw,!reusePacked);
        if (reusePacked) prepared.packed.emplace(stored);
        const auto copied = save_prepared(folder,prepared,original.number(0) != 0,original.number(1) != 0,transferKey);
        date.text(1,original.text_view(2)); date.number(2,copied); date.next();
        date.reset();
        original.reset();
        if (progress) progress(++done,ids.size());
    }
    if (stop.stop_requested()) throw std::runtime_error("메일 복사를 취소했습니다.");
    snapshot.commit();
    transaction.commit();
}

void Store::relocate_remote(Id id, std::string_view origin, std::string_view destination, bool removeAll,
                            std::string_view destinationSource) {
    Savepoint transaction(db_);
    Query remove(db_, "DELETE FROM locations WHERE id=?1 AND (?2 OR folder=?3 COLLATE NOCASE)");
    remove.number(1, id); remove.number(2, removeAll); remove.text(3, origin); remove.next();
    if (!destination.empty()) {
        if (!destinationSource.empty()) {
            Query existing(db_, "SELECT id FROM messages WHERE account=(SELECT account FROM messages WHERE id=?1) AND source=?2");
            existing.number(1,id); existing.text(2,destinationSource);
            if (existing.next()) id = existing.number(0);
            else {
                Query update(db_, "UPDATE messages SET source=?2 WHERE id=?1");
                update.number(1,id); update.text(2,destinationSource); update.next();
            }
        }
        create_folder(destination);
        Query add(db_, "INSERT OR IGNORE INTO locations VALUES(?1,?2)");
        add.text(1, destination); add.number(2, id); add.next();
    }
    transaction.commit();
}
void Store::claim_send(Id id,const Message& message,std::string_view original,Id sourceDataVersion) {
    Savepoint transaction(db_);
    const auto current = row(id);
    if (!current.account.empty() || current.folder != drafts) throw std::runtime_error("Send requires a local draft");
    Query q(db_, "INSERT OR IGNORE INTO sending VALUES(?1)");
    q.number(1, id); q.next();
    if (!sqlite3_changes(db_))
        throw std::runtime_error("발송이 진행 중이거나 결과를 확인하지 못했습니다. 서버의 보낸 편지함을 확인하세요.");
    // The write lock is held now. Recheck the source only if another
    // connection committed while we were preparing the SMTP request.
    if (data_version() != sourceDataVersion && raw(id) != original)
        throw std::runtime_error("The draft changed after confirmation. Review it before sending.");
    exec("CREATE TABLE IF NOT EXISTS send_attempts(id INTEGER PRIMARY KEY REFERENCES sending ON DELETE CASCADE,"
         "sender TEXT NOT NULL,sent_date TEXT NOT NULL,message_id TEXT NOT NULL,token TEXT NOT NULL)");
    Query attempt(db_,"INSERT INTO send_attempts VALUES(?1,?2,?3,?4,?5)");
    attempt.number(1,id);
    attempt.text(2,message.from);
    attempt.text(3,message.date);
    attempt.text(4,message.messageId);
    attempt.text(5,random_hex(16));
    attempt.next();
    transaction.commit();
}
void Store::release_send(Id id) {
    Query q(db_, "DELETE FROM sending WHERE id=?1");
    q.number(1, id); q.next();
}
std::wstring Store::send_mutex_name(Id id) const {
    const auto file = wide(sqlite3_db_filename(db_,"main"));
    const auto handle = CreateFileW(file.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                    nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("사서함 파일을 확인할 수 없습니다.");
    BY_HANDLE_FILE_INFORMATION info{};
    const auto ok = GetFileInformationByHandle(handle,&info);
    CloseHandle(handle);
    if (!ok) throw std::runtime_error("사서함 파일 식별자를 확인할 수 없습니다.");
    return L"Local\\FW3MailSend-" + std::to_wstring(info.dwVolumeSerialNumber) + L"-" +
        std::to_wstring(info.nFileIndexHigh) + L"-" + std::to_wstring(info.nFileIndexLow) + L"-" + std::to_wstring(id);
}

std::optional<SendAttempt> Store::pending_send(Id id) const {
    Query pending(db_,"SELECT 1 FROM sending WHERE id=?1");
    pending.number(1,id);
    if (!pending.next()) return std::nullopt;
    Query table(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='send_attempts'");
    if (!table.next()) return SendAttempt{};
    Query q(db_,"SELECT sender,sent_date,message_id,token FROM send_attempts WHERE id=?1");
    q.number(1,id);
    return q.next() ? SendAttempt{q.text(0),q.text(1),q.text(2),q.text(3)} : SendAttempt{};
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
    std::string original,sender,date,messageId;
    {
        Savepoint snapshot(db_);
        if (!has_accepted_send(id)) return false;
        Query receipt(db_,"SELECT sender,sent_date,message_id FROM accepted_sends WHERE id=?1");
        receipt.number(1,id);
        if (!receipt.next()) return false;
        sender = receipt.text(0);
        date = receipt.text(1);
        messageId = receipt.text(2);
        original = raw(id);
        snapshot.commit();
    }
    auto message = parse(original);
    std::string{}.swap(original);
    message.from = std::move(sender);
    message.date = std::move(date);
    message.messageId = std::move(messageId);
    const auto bytes = compose(message,true);
    message = {};
    finish_send(id,bytes);
    return true;
}
void Store::finish_send(Id id, std::string_view bytes) {
    // Draft edits are blocked by the send record. Prepare the immutable payload before taking the writer lock.
    const auto prepared = prepare_save(bytes);
    begin();
    try {
        publish_accepted_send(id,prepared);
        commit();
    } catch (...) {
        rollback();
        throw;
    }
}
void Store::publish_accepted_send(Id id,const PreparedSave& prepared) {
    const auto current = row(id);
    if (!has_accepted_send(id)) {
        if (current.account.empty() && current.folder == sent) return;
        throw std::runtime_error("확인된 발송 기록이 없습니다.");
    }
    if (!current.account.empty() || current.folder != drafts)
        throw std::runtime_error("발송한 초안이 사서함에서 변경되었습니다.");
    const auto& parsed = prepared.indexed;
    remember_draft_version(id,sha256(raw(id)));
    ensure_file_history();
    Query q(db_, "UPDATE messages SET sender=?1,date=?2,sort_date=?3,recipients=?4 WHERE id=?5");
    q.text(1, parsed.from); q.text(2, parsed.date); q.text(3, date_key(parsed.date));
    q.text(4, indexed_recipients(parsed)); q.number(5, id); q.next();
    Query content(db_,packedContents_ ? "UPDATE contents SET raw=?2,raw_size=?3 WHERE id=?1" :
                                       "UPDATE contents SET raw=?2 WHERE id=?1");
    content.number(1,id); bind_mail_content(content,prepared.raw,packedContents_,prepared.packed); content.next();
    index_file_history(id,parsed,true);
    release_send(id);
    move(id, sent);
}
std::vector<bool> Store::remote_presence(std::string_view account,std::span<const std::string_view> sources,
                                        bool includeDiscardedPop) const {
    Savepoint snapshot(db_);
    bool hasDiscarded = false;
    if (includeDiscardedPop) {
        Query table(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='pop3_discarded'");
        hasDiscarded = table.next();
    }
    Query q(db_,hasDiscarded
        ? "SELECT 1 FROM messages WHERE account=?1 AND source=?2 AND source<>'' "
          "UNION ALL SELECT 1 FROM pop3_discarded WHERE account=?1 AND source=?2 LIMIT 1"
        : "SELECT 1 FROM messages WHERE account=?1 AND source=?2 AND source<>''");
    q.text(1,account);
    std::vector<bool> present;
    present.reserve(sources.size());
    for (const auto source : sources) {
        q.text(2,source);
        present.push_back(q.next());
        q.reset();
    }
    snapshot.commit();
    return present;
}
std::optional<Id> Store::receive_cursor(std::string_view account,std::string_view generation) const {
    Query table(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='receive_cursors'");
    if (!table.next()) return std::nullopt;
    Query q(db_,"SELECT uid FROM receive_cursors WHERE account=?1 AND generation=?2");
    q.text(1,account);
    q.text(2,generation);
    return q.next() ? std::optional<Id>{q.number(0)} : std::nullopt;
}

void Store::save_receive_cursor(std::string_view account,std::string_view generation,Id uid) {
    exec("CREATE TABLE IF NOT EXISTS receive_cursors(account TEXT NOT NULL,generation TEXT NOT NULL,"
         "uid INTEGER NOT NULL,PRIMARY KEY(account,generation)) WITHOUT ROWID");
    Query q(db_,"INSERT INTO receive_cursors VALUES(?1,?2,?3) ON CONFLICT(account,generation) DO UPDATE "
                "SET uid=excluded.uid WHERE excluded.uid>receive_cursors.uid");
    q.text(1,account);
    q.text(2,generation);
    q.number(3,uid);
    q.next();
}

namespace {
bool unchanged_remote_folder(sqlite3* db,std::string_view account,std::string_view folder,
                             std::span<const RemoteRow> messages,bool outgoing,std::stop_token stop) {
    std::unordered_map<std::string_view,std::pair<bool,bool>> expected;
    expected.reserve(messages.size());
    const auto cancel = [&] {
        if (stop.stop_requested()) throw std::runtime_error("메일 동기화를 취소했습니다.");
    };
    for (const auto& item : messages) {
        cancel();
        if (item.id.empty()) return false;
        const auto flags = std::pair{item.unread,item.flagged};
        const auto [row,inserted] = expected.emplace(item.id,flags);
        if (!inserted && row->second != flags) return false;
    }
    Savepoint snapshot(db);
    Query exists(db,"SELECT 1 FROM folders WHERE name=?1");
    exists.text(1,folder);
    if (!exists.next()) return false;

    Query current(db,outgoing
        ? "SELECT m.source,m.unread,m.flagged,h.outgoing FROM locations l CROSS JOIN messages m ON m.id=l.id "
          "LEFT JOIN file_history_messages h ON h.id=m.id WHERE l.folder=?1 AND m.account=?2"
        : "SELECT m.source,m.unread,m.flagged FROM locations l CROSS JOIN messages m ON m.id=l.id "
          "WHERE l.folder=?1 AND m.account=?2");
    current.text(1,folder);
    current.text(2,account);
    size_t matched = 0;
    while (current.next()) {
        cancel();
        const auto item = expected.find(current.text_view(0));
        const auto flags = std::pair{current.number(1) != 0,current.number(2) != 0};
        if (item == expected.end() || item->second != flags || (outgoing && !current.number(3))) return false;
        ++matched;
    }
    cancel();
    snapshot.commit();
    return matched == expected.size();
}
}

size_t Store::sync(std::string_view account,std::string_view folder,const std::vector<RemoteRow>& messages,
                 bool complete,std::stop_token stop,int* newMessages) {
    const auto cancel = [&] {
        if (stop.stop_requested()) throw std::runtime_error("메일 동기화를 취소했습니다.");
    };
    // Network batches may contain large MIME payloads. Do this work before
    // taking SQLite's write lock so foreground edits can proceed.
    std::vector<PreparedSave> prepared;
    for (const auto& item : messages) {
        cancel();
        if (!item.raw.empty()) prepared.push_back(prepare_save(item.raw));
    }
    const auto outgoing = is_sent_folder(folder);
    if (complete && prepared.empty() && file_history_image_column() == historyImageFlag &&
        unchanged_remote_folder(db_,account,folder,messages,outgoing,stop)) return 0;
    auto nextPrepared = prepared.cbegin();
    std::vector<const Message*> inserted;
    inserted.reserve(prepared.size());
    std::vector<Id> snapshot;
    if (complete) snapshot.reserve(messages.size());
    cancel();
    Savepoint transaction(db_);
    ensure_file_history();
    create_folder(folder);
    Query existing(db_,"SELECT id,unread,flagged FROM messages WHERE account=?1 AND source=?2 AND source<>''");
    existing.text(1,account);
    Query update(db_,"UPDATE messages SET unread=?1,flagged=?2 WHERE id=?3");
    Query location(db_,"INSERT OR IGNORE INTO locations VALUES(?1,?2)");
    location.text(1,folder);
    std::optional<Query> sentHistory, insertMessage, insertBody;
    std::optional<HistoryWriter> history;
    size_t addedLocations = 0;
    int arrivals = 0;
    for (const auto& item : messages) {
        cancel();
        const auto* payload = item.raw.empty() ? nullptr : &*nextPrepared++;
        Id id{};
        existing.text(2,item.id);
        if (existing.next()) {
            id = existing.number(0);
            const bool changed = (existing.number(1) != 0) != item.unread || (existing.number(2) != 0) != item.flagged;
            existing.reset();
            if (changed) {
                update.number(1,item.unread); update.number(2,item.flagged); update.number(3,id);
                update.next(); update.reset();
            }
            if (outgoing) {
                if (!sentHistory) sentHistory.emplace(db_,markHistoryOutgoing);
                sentHistory->number(1,id); sentHistory->next(); sentHistory->reset();
            }
        } else {
            existing.reset();
            if (!payload) throw std::runtime_error("서버 메일의 원문을 가져오지 못했습니다.");
            const auto& parsed = payload->indexed;
            if (!insertMessage) {
                insertMessage.emplace(db_,"INSERT INTO messages(account,source,sender,recipients,subject,date,sort_date,body,unread,flagged)"
                    " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10)");
                insertMessage->text(1,account);
                insertBody.emplace(db_,packedContents_ ? "INSERT INTO contents(id,raw,raw_size) VALUES(?1,?2,?3)" :
                    "INSERT INTO contents(id,raw) VALUES(?1,?2)");
                history.emplace(db_);
            }
            auto& q = *insertMessage;
            q.text(2, item.id); q.text(3, parsed.from); q.text(4, indexed_recipients(parsed));
            q.text(5, parsed.subject); q.text(6, parsed.date); q.text(7, date_key(parsed.date)); q.text(8, parsed.body);
            q.number(9, item.unread); q.number(10, item.flagged); q.next();
            id = sqlite3_last_insert_rowid(db_);
            q.reset();
            insertBody->number(1,id); bind_mail_content(*insertBody,payload->raw,packedContents_,payload->packed);
            insertBody->next(); insertBody->reset();
            history->index(id,parsed,outgoing);
            inserted.push_back(&parsed);
        }
        location.number(2,id); location.next();
        const bool added = sqlite3_changes(db_) != 0;
        addedLocations += added;
        arrivals += added && item.notifyArrival;
        location.reset();
        if (complete) snapshot.push_back(id);
    }
    insertBody.reset();
    if (complete) {
        std::ranges::sort(snapshot);
        std::vector<Id> missing;
        {
            // Compare the ordered folder index to the snapshot without staging rows in SQLite.
            Query current(db_,"SELECT id FROM locations WHERE folder=?1 ORDER BY id");
            current.text(1,folder);
            auto next = snapshot.begin();
            while (current.next()) {
                cancel();
                const auto id = current.number(0);
                while (next != snapshot.end() && *next < id) ++next;
                if (next == snapshot.end() || *next != id) missing.push_back(id);
            }
        }
        if (!missing.empty()) {
            Query remove(db_,"DELETE FROM locations WHERE folder=?1 AND id=?2 "
                             "AND EXISTS(SELECT 1 FROM messages WHERE id=?2 AND account=?3)");
            remove.text(1,folder);
            remove.text(3,account);
            for (const auto id : missing) {
                cancel();
                remove.number(2,id);
                remove.next();
                remove.reset();
            }
        }
    }
    cancel();
    transaction.commit();
    if (newMessages) *newMessages += arrivals;
    try {
        std::vector<fw3::contacts::Contact> contacts;
        for (const auto* parsed : inserted)
            for (const auto* address : {&parsed->from,&parsed->to,&parsed->cc})
                for (auto& contact : fw3::contacts::parse(wide(*address))) contacts.push_back(std::move(contact));
        if (!contacts.empty()) fw3::contacts::learn(contacts);
    } catch (const std::exception&) {}
    return addedLocations;
}
std::vector<fs::path> Store::google_mailbox_sources() const {
    Query table(db_,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='google_mailbox_sources'");
    if (!table.next()) return {};
    Query sources(db_,"SELECT path FROM google_mailbox_sources");
    std::vector<fs::path> paths;
    while (sources.next()) paths.emplace_back(wide(sources.text(0)));
    return paths;
}

bool Store::copy_google_mailbox(const fs::path& source,std::string_view account,std::stop_token stop) {
    if (account.empty() || account.find('@') == account.npos || account.find('/') != account.npos)
        throw std::runtime_error("Google 계정 주소가 올바르지 않습니다.");
    std::error_code error;
    if (fs::equivalent(source,fs::path(wide(sqlite3_db_filename(db_,"main"))),error)) return false;
    const auto copied = google_mailbox_sources();
    if (std::ranges::any_of(copied,[&](const fs::path& path) { return same_store_path(path,source); })) return false;
    if (!packedContents_) throw std::runtime_error("Google 계정 전용 사서함 형식이 올바르지 않습니다.");

    auto original = open_archive_db(source,SQLITE_OPEN_READONLY);
    check(original.get(),sqlite3_exec(original.get(),"BEGIN",nullptr,nullptr,nullptr));
    const auto schema = archive_schema(original.get());
    const auto cancel = [&] {
        if (stop.stop_requested()) throw std::runtime_error("Google 메일함 정리를 취소했습니다.");
    };
    Query folders(original.get(),"SELECT name FROM folders WHERE name>=?1||'/' AND name<?1||'0'");
    folders.text(1,account);
    if (!folders.next()) return false;
    Savepoint transaction(db_);
    create_folder(account);
    do { cancel(); create_folder(folders.text(0)); } while (folders.next());

    const auto statement = std::string("SELECT m.id,m.source,m.sender,m.recipients,m.subject,m.date,m.sort_date,m.body,")
        + "m.unread,m.flagged,c.raw," + (schema == schemaVersion ? "c.raw_size" : "0") +
        " FROM messages m JOIN contents c ON c.id=m.id WHERE m.account=?1 AND m.source<>''";
    Query rows(original.get(),statement.c_str()); rows.text(1,account);
    Query existing(db_,"SELECT id FROM messages WHERE account=?1 AND source=?2 AND source<>''");
    Query insert(db_,"INSERT INTO messages(account,source,sender,recipients,subject,date,sort_date,body,unread,flagged) "
                    "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10)");
    Query content(db_,"INSERT INTO contents(id,raw,raw_size) VALUES(?1,?2,?3)");
    Query locations(original.get(),"SELECT folder FROM locations WHERE id=?1 AND (folder=?2 OR (folder>=?2||'/' AND folder<?2||'0'))");
    Query link(db_,"INSERT OR IGNORE INTO locations(folder,id) VALUES(?1,?2)");
    while (rows.next()) {
        cancel();
        const auto identity = rows.text(1);
        existing.text(1,account); existing.text(2,identity);
        Id target = existing.next() ? existing.number(0) : 0;
        existing.reset();
        if (!target) {
            insert.text(1,account);
            for (int col = 1; col <= 7; ++col) insert.text(col + 1,rows.text(col));
            insert.number(9,rows.number(8)); insert.number(10,rows.number(9));
            insert.next(); insert.reset();
            target = sqlite3_last_insert_rowid(db_);
            content.number(1,target); content.blob(2,rows.blob_view(10)); content.number(3,rows.number(11));
            content.next(); content.reset();
        }
        locations.number(1,rows.number(0)); locations.text(2,account);
        while (locations.next()) {
            cancel();
            link.text(1,locations.text(0)); link.number(2,target); link.next(); link.reset();
        }
        locations.reset();
    }
    exec("CREATE TABLE IF NOT EXISTS google_mailbox_sources(path TEXT PRIMARY KEY COLLATE NOCASE)");
    Query remember(db_,"INSERT OR IGNORE INTO google_mailbox_sources VALUES(?1)");
    remember.text(1,utf8(source.native())); remember.next();
    transaction.commit();
    return true;
}

int Store::import_archive(const fs::path& file,std::stop_token stop,
                          const std::function<void(Id,Id)>& progress) try {
    if (!fs::is_regular_file(file)) throw std::runtime_error("Archive file does not exist");
    std::error_code equivalentError;
    if (fs::equivalent(file, fs::path(wide(sqlite3_db_filename(db_, "main"))), equivalentError))
        throw std::runtime_error("Choose an archive other than the current mailbox");
    auto original = open_archive_db(file,SQLITE_OPEN_READONLY);
    sqlite3_progress_handler(original.get(),2000,[](void* state) {
        return static_cast<int>(static_cast<std::stop_token*>(state)->stop_requested());
    },&stop);
    check(original.get(),sqlite3_exec(original.get(),"BEGIN",nullptr,nullptr,nullptr));
    const auto schema = archive_schema(original.get());
    Savepoint transaction(db_);
    const auto cancel = [&] {
        if (stop.stop_requested()) throw std::runtime_error("사서함 가져오기를 취소했습니다.");
    };
    {
        Query folders(original.get(),"SELECT name FROM folders");
        while (folders.next()) {
            cancel();
            create_folder(folders.text(0));
        }
    }
    Id total{}, done{};
    if (progress) {
        Query count(original.get(),"SELECT count(*) FROM locations");
        if (count.next()) total = count.number(0);
        progress(0,total);
    }
    std::optional<Query> oldOrigins, addOrigin;
    if (has_trash_origins(original.get())) oldOrigins.emplace(original.get(),
        "SELECT folder FROM trash_origins WHERE id=?1");
    int added = 0;
    const bool legacyImports = Query(db_,"SELECT 1 FROM messages WHERE account='' AND source<>'' "
                                        "AND source>='archive:' AND source<'archive;' LIMIT 1").next();
    Query find(db_,"SELECT id FROM messages WHERE account='' AND source=?1 AND source<>''");
    const auto findImported = [&](std::string_view source) -> Id {
        find.text(1,source);
        const auto id = find.next() ? find.number(0) : 0;
        find.reset();
        return id;
    };
    Query link(db_,"INSERT OR IGNORE INTO locations(folder,id) VALUES(?1,?2)");
    // Read identity and folder metadata first. Duplicate PST rows never need the MIME BLOB.
    Query q(original.get(),"SELECT l.folder,m.unread,m.flagged,m.source,m.id,m.account FROM locations l "
                          "JOIN messages m ON m.id=l.id JOIN contents c ON c.id=m.id ORDER BY m.id");
    Query payload(original.get(),schema == schemaVersion ? "SELECT raw,raw_size FROM contents WHERE id=?1"
                                                         : "SELECT raw,0 FROM contents WHERE id=?1");
    Id previous{}, importedPst{}, importedRemote{};
    std::string raw, remoteSource;
    std::optional<PreparedSave> prepared;
    bool loaded{};
    while (q.next()) {
        cancel();
        if (progress) progress(done++,total);
        const auto folder = q.text(0);
        auto source = q.text(3);
        const auto originalId = q.number(4);
        if (originalId != previous) {
            previous = originalId;
            importedPst = importedRemote = 0;
            prepared.reset();
            raw.clear();
            remoteSource.clear();
            if (loaded) {
                payload.reset();
                loaded = false;
            }
        }
        const auto load = [&] {
            if (loaded) return;
            payload.number(1,originalId);
            if (!payload.next()) throw std::runtime_error("사서함에서 메일 원문을 읽을 수 없습니다.");
            raw = unpack_mail(payload.blob_view(0),payload.number(1));
            loaded = true;
        };
        const bool pst = source.starts_with("pst:");
        const auto account = q.text_view(5);
        const bool remote = !pst && (source.starts_with("archive-remote:") || (!account.empty() && !source.empty()));
        if (remote) {
            if (remoteSource.empty()) {
                if (source.starts_with("archive-remote:") && account.empty()) remoteSource = source;
                else {
                    load();
                    remoteSource = "archive-remote:" + sha256(std::string(account) + '\n' + source + '\n' + sha256(raw));
                }
                importedRemote = findImported(remoteSource);
            }
            if (legacyImports) {
                load();
                if (findImported("archive:" + sha256(folder + '\n' + raw))) continue;
            }
            source = remoteSource;
        } else if (!pst) {
            load();
            source = "archive:" + sha256(folder + '\n' + raw);
        }
        Id id = remote ? importedRemote : importedPst;
        if (!id) {
            if (!remote && findImported(source)) continue;
            load();
            if (!prepared) {
                // Loading validated the packed payload. Reuse it when both mailboxes use that format.
                const bool reusePacked = packedContents_ && payload.number(1) > 0;
                prepared.emplace(prepare_save(raw,!reusePacked));
                if (reusePacked) prepared->packed.emplace(payload.blob_view(0));
            }
            id = save_prepared(folder,*prepared,q.number(1) != 0,q.number(2) != 0,source);
            if (pst) importedPst = id;
            if (remote) importedRemote = id;
            ++added;
        } else {
            link.text(1,folder);
            link.number(2,id);
            link.next();
            link.reset();
            if (is_sent_folder(folder)) mark_file_history_outgoing(id);
        }
        if (folder == trash && oldOrigins) {
            oldOrigins->number(1,originalId);
            while (oldOrigins->next()) {
                cancel();
                if (!addOrigin) {
                    ensure_trash_origins(db_);
                    addOrigin.emplace(db_,"INSERT OR IGNORE INTO trash_origins(id,folder) VALUES(?1,?2)");
                }
                addOrigin->number(1,id);
                addOrigin->text(2,oldOrigins->text(0));
                addOrigin->next();
                addOrigin->reset();
            }
            oldOrigins->reset();
        }
    }
    cancel();
    transaction.commit();
    if (progress) progress(done,total);
    return added;
} catch (...) {
    if (stop.stop_requested()) throw std::runtime_error("사서함 가져오기를 취소했습니다.");
    throw;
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
