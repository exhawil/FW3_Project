#include "Fw3MailContacts.hpp"
#include "Fw3Data.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <queue>
#include <set>
#include <stdexcept>
#include <winsqlite/winsqlite3.h>

namespace fw3::contacts {
namespace {
constexpr auto group = L"FW3 MailClient";
constexpr auto bookKey = L"AddressBook";
constexpr auto databaseName = L"AddressBook.sqlite";
constexpr DWORD byteLimit = 16 * 1024 * 1024;
constexpr std::wstring_view spaces = L" \t\r\n\u00a0";

std::wstring_view trim(std::wstring_view text) {
    const auto first = text.find_first_not_of(spaces);
    return first == text.npos ? std::wstring_view{} :
        text.substr(first,text.find_last_not_of(spaces) - first + 1);
}

bool safe_field(std::wstring_view value) {
    return value.size() <= 320 && value.find_first_of(L"\t\r\n") == value.npos &&
           value.find(L'\0') == value.npos;
}

struct LessAddress {
    using is_transparent = void;
    bool operator()(std::wstring_view a,std::wstring_view b) const {
        return CompareStringOrdinal(a.data(),static_cast<int>(a.size()),b.data(),static_cast<int>(b.size()),TRUE) == CSTR_LESS_THAN;
    }
};

void check(sqlite3* db,int status) {
    if (status != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
}

using Database = std::unique_ptr<sqlite3,decltype(&sqlite3_close)>;
Database open_book(const std::filesystem::path& path,int flags) {
    if (path.empty()) throw std::runtime_error("Address book folder is unavailable");
    const auto name = path.u8string();
    sqlite3* raw{};
    const auto status = sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()),&raw,flags,nullptr);
    Database db(raw,sqlite3_close);
    if (!raw) throw std::runtime_error("Could not open address book");
    check(raw,status);
    check(raw,sqlite3_busy_timeout(raw,350));
    return db;
}

class Query {
public:
    Query(sqlite3* db,const char* sql) : db_(db) {
        sqlite3_stmt* stmt{};
        const auto status = sqlite3_prepare_v2(db,sql,-1,&stmt,nullptr);
        statement_.reset(stmt);
        check(db,status);
    }
    void text(int column,std::wstring_view value) {
        check(db_,sqlite3_bind_text16(statement_.get(),column,value.empty() ? L"" : value.data(),
            static_cast<int>(value.size()*sizeof(wchar_t)),SQLITE_TRANSIENT));
    }
    std::wstring text(int column) const {
        const auto value = static_cast<const wchar_t*>(sqlite3_column_text16(statement_.get(),column));
        return value ? std::wstring(value,sqlite3_column_bytes16(statement_.get(),column)/sizeof(wchar_t)) : L"";
    }
    sqlite3_int64 number(int column) const { return sqlite3_column_int64(statement_.get(),column); }
    void number(int column,sqlite3_int64 value) {
        check(db_,sqlite3_bind_int64(statement_.get(),column,value));
    }
    bool next() {
        const auto status = sqlite3_step(statement_.get());
        if (status == SQLITE_ROW) return true;
        if (status == SQLITE_DONE) return false;
        check(db_,status);
        return false;
    }
    void reset() { check(db_,sqlite3_reset(statement_.get())); }
private:
    sqlite3* db_;
    std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> statement_{nullptr,sqlite3_finalize};
};

void execute(sqlite3* db,const char* sql) { check(db,sqlite3_exec(db,sql,nullptr,nullptr,nullptr)); }

class WriteTransaction {
public:
    explicit WriteTransaction(sqlite3* db) : db_(db) { execute(db_,"BEGIN IMMEDIATE"); }
    ~WriteTransaction() { if (active_) sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr); }
    void commit() { execute(db_,"COMMIT"); active_ = false; }
private:
    sqlite3* db_;
    bool active_{true};
};

std::wstring_view mail_id(std::wstring_view address) { return address.substr(0,address.find(L'@')); }

Contact named(std::wstring_view display,std::wstring_view email) {
    Contact result;
    result.email = email;
    display = trim(display);
    std::wstring unquoted;
    if (display.size() >= 2 && display.front() == L'"' && display.back() == L'"') {
        display = display.substr(1,display.size() - 2);
        for (size_t i = 0; i < display.size(); ++i) {
            if (display[i] == L'\\' && i + 1 < display.size()) ++i;
            unquoted += display[i];
        }
        display = trim(unquoted);
    }
    if (safe_field(display) && !same_address(display,email) && !same_address(display,mail_id(email)))
        result.name = display;
    return result;
}
}

bool valid_email(std::wstring_view email) {
    const auto at = email.find(L'@');
    if (at == 0 || at == email.npos || at == email.size() - 1 || email.size() > 254 ||
        email.find(L'@',at + 1) != email.npos) return false;
    constexpr std::wstring_view forbidden = L"<>(),:;[]\\\"";
    return std::ranges::all_of(email,[&](wchar_t c) {
        return c > 32 && c < 127 && forbidden.find(c) == forbidden.npos;
    });
}

bool same_address(std::wstring_view a,std::wstring_view b) {
    return a.size() == b.size() && (a.empty() || CompareStringOrdinal(a.data(),static_cast<int>(a.size()),
        b.data(),static_cast<int>(b.size()),TRUE) == CSTR_EQUAL);
}

std::vector<Contact> parse(std::wstring_view header,bool keepUnresolved) {
    std::vector<Contact> result;
    std::wstring_view rest = header;
    while (!(rest = trim(rest)).empty()) {
        size_t boundary = 0;
        bool quoted = false, escaped = false;
        for (; boundary < rest.size(); ++boundary) {
            const auto ch = rest[boundary];
            if (escaped) { escaped = false; continue; }
            if (quoted && ch == L'\\') { escaped = true; continue; }
            if (ch == L'"') quoted = !quoted;
            if (!quoted && (ch == L'<' || ch == L',' || ch == L';')) break;
        }
        const auto display = trim(rest.substr(0,boundary));
        if (boundary == rest.size() || rest[boundary] != L'<') {
            if (valid_email(display)) result.push_back(named({},display));
            else if (keepUnresolved && !display.empty()) result.push_back({std::wstring(display),{},{},{}});
            if (boundary == rest.size()) break;
            rest.remove_prefix(boundary + 1);
            continue;
        }
        const auto tail = rest.substr(boundary + 1);
        const auto close = tail.find_first_of(L"<>");
        if (close == tail.npos) break;
        const auto email = trim(tail.substr(0,close));
        if (valid_email(email)) result.push_back(named(display,email));
        if (tail[close] == L'<') {
            const auto inner = tail.find(L'>',close + 1);
            if (inner == tail.npos) break;
            rest = trim(tail.substr(inner + 1));
            if (rest.starts_with(L'>')) rest.remove_prefix(1);
        } else rest = tail.substr(close + 1);
    }
    return result;
}

std::wstring label(const Contact& contact) {
    if (contact.email.empty()) return contact.name;
    const auto id = mail_id(contact.email);
    if (contact.name.empty() || same_address(contact.name,id)) return std::wstring(id);
    return contact.name + L"(" + std::wstring(id) + L")";
}

std::wstring mailbox(const Contact& contact) {
    if (contact.name.empty()) return contact.email;
    std::wstring value = L"\"";
    for (const auto ch : contact.name) {
        if (ch == L'"' || ch == L'\\') value += L'\\';
        value += ch;
    }
    return value + L"\" <" + contact.email + L">";
}

namespace {
int suggestion_rank(std::wstring_view name,std::wstring_view email,std::wstring_view englishName,std::wstring_view query) {
    const std::wstring_view values[]{name,mail_id(email),englishName,email};
    for (const auto value : values) if (same_address(value,query)) return 0;
    for (const auto value : values) if (value.size() >= query.size() && same_address(value.substr(0,query.size()),query)) return 1;
    return 2;
}
}

std::vector<Contact> suggest(std::span<const Contact> entries,std::wstring_view query,size_t limit,
                            std::span<const Contact> excluded) {
    query = trim(query);
    if (query.empty() || !limit) return {};
    using Match = std::pair<int,const Contact*>;
    const auto better = [](const Match& a,const Match& b) {
        if (a.first != b.first) return a.first < b.first;
        return LessAddress{}(a.second->email,b.second->email);
    };
    std::priority_queue<Match,std::vector<Match>,decltype(better)> matches(better);
    for (const auto& entry : entries) {
        const auto score = suggestion_rank(entry.name,entry.email,entry.englishName,query);
        if (score == 2) continue;
        const Match item{score,&entry};
        if (matches.size() == limit && !better(item,matches.top())) continue;
        if (std::ranges::any_of(excluded,[&](const auto& contact) {
            return same_address(contact.email,entry.email);
        })) continue;
        if (matches.size() == limit) matches.pop();
        matches.push(item);
    }
    std::vector<Contact> result;
    result.reserve(matches.size());
    while (!matches.empty()) {
        result.push_back(*matches.top().second);
        matches.pop();
    }
    std::ranges::reverse(result);
    return result;
}

namespace {
std::vector<std::wstring_view> search_terms(std::wstring_view query) {
    std::vector<std::wstring_view> terms;
    while (!(query = trim(query)).empty()) {
        const auto end = query.find_first_of(spaces);
        terms.push_back(query.substr(0,end));
        if (end == query.npos) break;
        query.remove_prefix(end + 1);
    }
    return terms;
}

bool contact_field_matches(std::wstring_view field,std::wstring_view term) {
    return field.size() >= term.size() &&
        FindStringOrdinal(FIND_FROMSTART,field.data(),static_cast<int>(field.size()),
                          term.data(),static_cast<int>(term.size()),TRUE) >= 0;
}
}

std::vector<size_t> matching_indices(std::span<const Contact> entries,std::wstring_view query,std::stop_token stop,
                                     std::optional<std::span<const size_t>> candidates) {
    const auto terms = search_terms(query);
    std::vector<size_t> matches;
    const auto count = candidates ? candidates->size() : entries.size();
    if (terms.empty()) matches.reserve(count);
    for (size_t at = 0; at < count && !stop.stop_requested(); ++at) {
        const auto i = candidates ? (*candidates)[at] : at;
        if (i >= entries.size()) continue;
        const auto& c = entries[i];
        const std::wstring_view fields[]{c.name,c.email,c.englishName,c.organization,c.company,c.phone1,c.phone2};
        if (std::ranges::all_of(terms,[&](std::wstring_view term) {
            return std::ranges::any_of(fields,[&](std::wstring_view field) {
                return contact_field_matches(field,term);
            });
        })) matches.push_back(i);
    }
    return matches;
}

namespace {
std::vector<Contact> read_legacy() {
    DWORD size{};
    if (!data::read(group,bookKey,nullptr,size)) return {};
    if (size > byteLimit || size % sizeof(wchar_t)) throw std::runtime_error("Invalid address book");
    std::wstring text(size / sizeof(wchar_t),L'\0');
    if (!data::read(group,bookKey,text.data(),size)) throw std::runtime_error("Could not read address book");
    text.resize(size / sizeof(wchar_t));
    std::vector<Contact> result;
    for (std::wstring_view rest(text); !rest.empty();) {
        const auto end = rest.find(L'\n');
        auto line = rest.substr(0,end);
        Contact c;
        for (auto field : {&c.name,&c.email,&c.englishName,&c.organization,
                           &c.photo,&c.company,&c.address,&c.phone1,&c.phone2}) {
            const auto tab = line.find(L'\t');
            *field = line.substr(0,tab);
            line = tab == line.npos ? std::wstring_view{} : line.substr(tab + 1);
        }
        if (valid_email(c.email)) result.push_back(std::move(c));
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    return result;
}

constexpr auto contactColumns = "name,email,englishName,organization,photo,company,address,phone1,phone2";

void insert_contact(Query& query,const Contact& contact) {
    int column = 1;
    for (const auto* field : {&contact.name,&contact.email,&contact.englishName,&contact.organization,
                               &contact.photo,&contact.company,&contact.address,&contact.phone1,&contact.phone2})
        query.text(column++,*field);
    query.next();
    query.reset();
}

Contact read_contact(const Query& query) {
    return {query.text(0),query.text(1),query.text(2),query.text(3),query.text(4),
            query.text(5),query.text(6),query.text(7),query.text(8)};
}

bool initialized(sqlite3* db) {
    Query schema(db,"SELECT 1 FROM sqlite_master WHERE type='table' AND name='contacts'");
    return schema.next();
}

void create_pending_names(sqlite3* db) {
    execute(db,R"sql(CREATE TABLE IF NOT EXISTS pending_contact_names(email TEXT PRIMARY KEY COLLATE NOCASE) WITHOUT ROWID;
        CREATE TRIGGER IF NOT EXISTS pending_contact_name_delete AFTER DELETE ON contacts BEGIN
            DELETE FROM pending_contact_names WHERE email=old.email;
        END;
        CREATE TRIGGER IF NOT EXISTS pending_contact_name_set AFTER UPDATE OF name ON contacts WHEN new.name<>'' BEGIN
            DELETE FROM pending_contact_names WHERE email=new.email;
        END;)sql");
}

std::filesystem::path book_path() {
    const auto path = data::directory(group);
    return path.empty() ? path : path / databaseName;
}

void create_schema(sqlite3* db) {
    execute(db,R"sql(CREATE TABLE contacts(
        name TEXT NOT NULL DEFAULT '',email TEXT PRIMARY KEY COLLATE NOCASE,
        englishName TEXT NOT NULL DEFAULT '',organization TEXT NOT NULL DEFAULT '',
        photo TEXT NOT NULL DEFAULT '',company TEXT NOT NULL DEFAULT '',address TEXT NOT NULL DEFAULT '',
        phone1 TEXT NOT NULL DEFAULT '',phone2 TEXT NOT NULL DEFAULT ''
    ) WITHOUT ROWID;
    CREATE TABLE ignored(email TEXT PRIMARY KEY COLLATE NOCASE) WITHOUT ROWID;)sql");
    create_pending_names(db);
}

Database write_book(bool importLegacy = true) {
    const auto path = book_path();
    if (path.empty()) throw std::runtime_error("Address book folder is unavailable");
    std::filesystem::create_directories(path.parent_path());
    auto db = open_book(path,SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
    if (initialized(db.get())) return db;
    execute(db.get(),"PRAGMA journal_mode=WAL");
    WriteTransaction migration(db.get());
    if (!initialized(db.get())) {
        create_schema(db.get());
        if (importLegacy) {
            const auto sql = std::string("INSERT OR IGNORE INTO contacts(") + contactColumns + ") VALUES(?,?,?,?,?,?,?,?,?)";
            Query insert(db.get(),sql.c_str());
            for (const auto& contact : read_legacy()) insert_contact(insert,contact);
        }
    }
    migration.commit();
    return db;
}

bool automatic_address(std::wstring_view email) {
    if (!valid_email(email)) return false;
    const auto user = mail_id(email);
    if (user.starts_with(L'.') || user.ends_with(L'.') || user.find(L"..") != user.npos) return false;
    auto domain = email.substr(user.size() + 1);
    if (domain.find(L'.') == domain.npos || domain.ends_with(L'.')) return false;
    while (!domain.empty()) {
        const auto dot = domain.find(L'.');
        const auto label = domain.substr(0,dot);
        if (label.empty() || label.size() > 63 || label.starts_with(L'-') || label.ends_with(L'-') ||
            label.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != label.npos)
            return false;
        if (dot == domain.npos) break;
        domain.remove_prefix(dot+1);
    }
    std::wstring key;
    for (const auto ch : user.substr(0,user.find(L'+'))) {
        if (ch == L'-' || ch == L'_' || ch == L'.') continue;
        key += ch >= L'A' && ch <= L'Z' ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch;
    }
    constexpr std::wstring_view serviceAddresses[]{L"noreply",L"donotreply",L"autoreply",L"mailerdaemon",
        L"postmaster",L"bounce",L"bounces",L"notification",L"notifications",L"newsletter",L"newsletters"};
    return std::ranges::find(serviceAddresses,key) == std::end(serviceAddresses);
}

std::wstring_view automatic_name(std::wstring_view name) {
    name = trim(name);
    if (name.size() >= 2 && name.front() == L'\'' && name.back() == L'\'')
        name = trim(name.substr(1,name.size()-2));
    if (name.empty() || !safe_field(name) || name.find(L"=?") != name.npos ||
        name.find_first_of(L"?<>@\ufffd\ufffe\uffff") != name.npos) return {};
    for (size_t i = 0; i < name.size(); ++i) {
        const auto ch = name[i];
        if (ch < 32 || (ch >= 0x7f && ch <= 0x9f) || (ch >= 0x202a && ch <= 0x202e) ||
            (ch >= 0x2066 && ch <= 0x2069)) return {};
        // Common UTF-8 sequences misread as Windows-1252, for example HÃ³a and Nguyá»…n.
        if (i + 1 < name.size()) {
            const auto next = name[i+1];
            if ((ch == L'\u00c3' || ch == L'\u00c2') && next >= 0x00a0 && next <= 0x00bf) return {};
            if (ch == L'\u00e1' && (next == L'\u00ba' || next == L'\u00bb') && i + 2 < name.size()) {
                const auto last = name[i+2];
                if ((last >= 0x00a0 && last <= 0x00bf) || (last >= 0x2010 && last <= 0x2122)) return {};
            }
        }
        if (ch >= 0xd800 && ch <= 0xdbff) {
            if (++i == name.size() || name[i] < 0xdc00 || name[i] > 0xdfff) return {};
        } else if (ch >= 0xdc00 && ch <= 0xdfff) return {};
    }
    return name;
}

constexpr auto autoInsert = "INSERT INTO contacts(email,name) SELECT ?1,?2 "
    "WHERE NOT EXISTS(SELECT 1 FROM ignored WHERE email=?1) "
    "ON CONFLICT(email) DO UPDATE SET name=excluded.name WHERE contacts.name='' AND excluded.name<>'' "
    "AND EXISTS(SELECT 1 FROM pending_contact_names WHERE email=?1)";

void learn_contacts(sqlite3* db,Query& insert,Query& pending,std::span<const Contact> candidates) {
    for (const auto& c : candidates) {
        if (!automatic_address(c.email)) continue;
        const auto name = automatic_name(c.name);
        insert.text(1,c.email);
        insert.text(2,name);
        insert.next();
        const bool addedWithoutName = name.empty() && sqlite3_changes(db) != 0;
        insert.reset();
        if (addedWithoutName) {
            pending.text(1,c.email);
            pending.next();
            pending.reset();
        }
    }
}
}

namespace {
Database read_book(std::stop_token stop) {
    if (stop.stop_requested()) return {nullptr,sqlite3_close};
    const auto path = book_path();
    if (path.empty()) return {nullptr,sqlite3_close};
    std::error_code error;
    const bool hasBook = std::filesystem::is_regular_file(path,error);
    if (!hasBook && !std::filesystem::is_regular_file(path.parent_path() / L"AddressBook.bin",error))
        return {nullptr,sqlite3_close};
    auto db = hasBook ? open_book(path,SQLITE_OPEN_READONLY) : write_book();
    return db;
}

void cancel_book_read(sqlite3* db,std::stop_token& stop) {
    if (!stop.stop_possible()) return;
    check(db,sqlite3_busy_handler(db,[](void* context,int attempts) -> int {
        const auto& token = *static_cast<std::stop_token*>(context);
        if (token.stop_requested() || attempts >= 35) return 0;
        Sleep(10);
        return !token.stop_requested();
    },&stop));
    sqlite3_progress_handler(db,4096,[](void* context) -> int {
        return static_cast<std::stop_token*>(context)->stop_requested();
    },&stop);
}

int order_name(std::wstring_view left,std::wstring_view right) noexcept {
    if (left.empty() || right.empty()) return static_cast<int>(right.empty()) - static_cast<int>(left.empty());
    return CompareStringOrdinal(left.data(),static_cast<int>(left.size()),right.data(),
        static_cast<int>(right.size()),TRUE)-CSTR_EQUAL;
}

void register_contact_order(sqlite3* db) {
    check(db,sqlite3_create_collation16(db,L"fw3_display_name",SQLITE_UTF16,nullptr,
        [](void*,int leftLength,const void* left,int rightLength,const void* right) {
            return order_name({static_cast<const wchar_t*>(left),static_cast<size_t>(leftLength)/sizeof(wchar_t)},
                              {static_cast<const wchar_t*>(right),static_cast<size_t>(rightLength)/sizeof(wchar_t)});
        }));
}

std::wstring_view contact_value(sqlite3_value* value) {
    const auto* text = static_cast<const wchar_t*>(sqlite3_value_text16(value));
    return text ? std::wstring_view(text,static_cast<size_t>(sqlite3_value_bytes16(value))/sizeof(wchar_t))
                : std::wstring_view{};
}
}

bool display_less(const Contact& left,const Contact& right) noexcept {
    return contact_less(left,right,{});
}

bool contact_less(const Contact& left,const Contact& right,ContactOrder order) noexcept {
    const auto key = [field=order.field](const Contact& contact) -> std::wstring_view {
        switch (field) {
        case ContactSort::photo: return contact.photo.empty() ? L"" : L"1";
        case ContactSort::email: return contact.email;
        case ContactSort::organization: return contact.organization.empty() ? contact.company : contact.organization;
        case ContactSort::phone: return contact.phone1.empty() ? contact.phone2 : contact.phone1;
        default: return contact.name.empty() ? contact.email : contact.name;
        }
    };
    const auto compared = order_name(key(left),key(right));
    return compared ? (order.ascending ? compared < 0 : compared > 0) : order_name(left.email,right.email) < 0;
}

std::vector<Contact> read(std::stop_token stop) {
    auto db = read_book(stop);
    if (!db) return {};
    cancel_book_read(db.get(),stop);
    if (!initialized(db.get())) return read_legacy();
    const auto sql = std::string("SELECT ") + contactColumns + " FROM contacts";
    Query query(db.get(),sql.c_str());
    std::vector<Contact> contacts;
    while (!stop.stop_requested() && query.next()) contacts.push_back(read_contact(query));
    return contacts;
}

ContactPage read_page(size_t start,size_t limit,std::stop_token stop,std::wstring_view filter,ContactOrder order) {
    auto terms = search_terms(filter);
    auto db = read_book(stop);
    if (!db || !limit) return {};
    cancel_book_read(db.get(),stop);
    execute(db.get(),"BEGIN");
    const auto clamp_start = [&](size_t total) { return total ? std::min(start,(total-1)/limit*limit) : 0; };
    if (!initialized(db.get())) {
        auto entries = read_legacy();
        if (!terms.empty()) {
            std::vector<Contact> matching;
            for (const auto idx : matching_indices(entries,filter,stop)) matching.push_back(std::move(entries[idx]));
            entries = std::move(matching);
        }
        const auto total = entries.size();
        std::ranges::sort(entries,[order](const Contact& left,const Contact& right) {
            return contact_less(left,right,order);
        });
        start = clamp_start(total);
        const auto count = std::min(limit,total-start);
        auto first = entries.begin()+start;
        return {{std::make_move_iterator(first),std::make_move_iterator(first+count)},total,start};
    }
    register_contact_order(db.get());
    const auto column = [&] {
        switch (order.field) {
        case ContactSort::photo: return "CASE WHEN photo<>'' THEN '1' ELSE '' END";
        case ContactSort::email: return "email";
        case ContactSort::organization: return "coalesce(nullif(organization,''),company)";
        case ContactSort::phone: return "coalesce(nullif(phone1,''),phone2)";
        default: return "coalesce(nullif(name,''),email)";
        }
    }();
    const auto ordering = std::string(" ORDER BY sortValue COLLATE fw3_display_name") + (order.ascending ? " ASC" : " DESC") +
        ",key COLLATE fw3_display_name";
    if (!terms.empty()) {
        check(db.get(),sqlite3_create_function_v2(db.get(),"fw3_contact_match",7,SQLITE_UTF16 | SQLITE_DETERMINISTIC,
            &terms,[](sqlite3_context* context,int count,sqlite3_value** fields) {
                const auto& terms = *static_cast<const std::vector<std::wstring_view>*>(sqlite3_user_data(context));
                const auto matches = std::ranges::all_of(terms,[&](std::wstring_view term) {
                    return std::ranges::any_of(std::span(fields,static_cast<size_t>(count)),[&](sqlite3_value* value) {
                        return contact_field_matches(contact_value(value),term);
                    });
                });
                sqlite3_result_int(context,matches);
            },nullptr,nullptr,nullptr));
        const auto sql = std::string("WITH matches AS (SELECT email AS key,") + column + " AS sortValue"
            " FROM contacts WHERE fw3_contact_match(name,email,englishName,organization,company,phone1,phone2)),"
            " totals AS (SELECT count(*) AS total FROM matches),"
            " bounds AS (SELECT total,min(?2,max(total-1,0)/?1*?1) AS start FROM totals),"
            " page AS (SELECT * FROM matches" + ordering +
            " LIMIT ?1 OFFSET (SELECT start FROM bounds)) SELECT " + contactColumns +
            ",bounds.total,bounds.start,c.email IS NOT NULL FROM bounds LEFT JOIN page ON 1"
            " LEFT JOIN contacts c ON c.email=page.key" + ordering;
        Query page(db.get(),sql.c_str());
        page.number(1,static_cast<sqlite3_int64>(limit));
        page.number(2,static_cast<sqlite3_int64>(start));
        ContactPage result;
        while (!stop.stop_requested() && page.next()) {
            result.total = static_cast<size_t>(page.number(9));
            result.start = static_cast<size_t>(page.number(10));
            if (page.number(11)) result.entries.push_back(read_contact(page));
        }
        return result;
    }
    Query count(db.get(),"SELECT count(*) FROM contacts");
    ContactPage result;
    if (count.next()) result.total = static_cast<size_t>(count.number(0));
    result.start = clamp_start(result.total);
    const auto sql = std::string("SELECT ") + contactColumns +
        " FROM (SELECT email AS key," + column + " AS sortValue FROM contacts" + ordering + " LIMIT ?1 OFFSET ?2) page"
        " CROSS JOIN contacts c ON c.email=page.key" + ordering;
    Query query(db.get(),sql.c_str());
    query.number(1,static_cast<sqlite3_int64>(limit));
    query.number(2,static_cast<sqlite3_int64>(result.start));
    while (!stop.stop_requested() && query.next()) result.entries.push_back(read_contact(query));
    return result;
}

std::vector<Contact> suggest(std::wstring_view query,size_t limit,std::span<const Contact> excluded,std::stop_token stop) {
    query = trim(query);
    if (query.empty() || !limit) return {};
    struct Criteria {
        std::wstring_view query;
        std::set<std::wstring_view,LessAddress> excluded;
    } criteria{query,{}};
    for (const auto& contact : excluded) criteria.excluded.insert(contact.email);
    auto db = read_book(stop);
    if (!db) return {};
    cancel_book_read(db.get(),stop);
    if (!initialized(db.get())) return suggest(read_legacy(),query,limit,excluded);
    register_contact_order(db.get());
    check(db.get(),sqlite3_create_function_v2(db.get(),"fw3_suggestion_rank",3,SQLITE_UTF16 | SQLITE_DETERMINISTIC,
        &criteria,[](sqlite3_context* context,int,sqlite3_value** fields) {
            const auto& criteria = *static_cast<const Criteria*>(sqlite3_user_data(context));
            const auto email = contact_value(fields[1]);
            auto rank = suggestion_rank(contact_value(fields[0]),email,contact_value(fields[2]),criteria.query);
            if (rank < 2 && criteria.excluded.contains(email)) rank = 2;
            sqlite3_result_int(context,rank);
        },nullptr,nullptr,nullptr));
    const auto sql = std::string("SELECT ") + contactColumns +
        " FROM (SELECT email AS key,fw3_suggestion_rank(name,email,englishName) AS rank FROM contacts"
        " WHERE rank<2 ORDER BY rank,key COLLATE fw3_display_name LIMIT ?1) matches"
        " CROSS JOIN contacts c ON c.email=matches.key ORDER BY rank,key COLLATE fw3_display_name";
    Query matches(db.get(),sql.c_str());
    matches.number(1,static_cast<sqlite3_int64>(limit));
    std::vector<Contact> result;
    while (!stop.stop_requested() && matches.next()) result.push_back(read_contact(matches));
    return result;
}

std::optional<Contact> find(std::wstring_view email) {
    const auto path = book_path();
    std::error_code error;
    if (std::filesystem::is_regular_file(path,error)) {
        auto db = open_book(path,SQLITE_OPEN_READONLY);
        if (initialized(db.get())) {
            const auto sql = std::string("SELECT ") + contactColumns + " FROM contacts WHERE email=?1";
            Query query(db.get(),sql.c_str());
            query.text(1,email);
            return query.next() ? std::optional(read_contact(query)) : std::nullopt;
        }
    }
    auto legacy = read_legacy();
    const auto entry = std::ranges::find_if(legacy,[&](const auto& contact) { return same_address(contact.email,email); });
    return entry != legacy.end() ? std::optional(std::move(*entry)) : std::nullopt;
}

void learn(std::span<const Contact> candidates) {
    if (std::ranges::none_of(candidates,[](const auto& c) { return automatic_address(c.email); })) return;
    auto db = write_book();
    const auto hasPendingNames = [&] {
        Query schema(db.get(),"SELECT 1 FROM sqlite_master WHERE type='table' AND name='pending_contact_names'");
        return schema.next();
    }();
    if (!hasPendingNames) {
        WriteTransaction migration(db.get());
        create_pending_names(db.get());
        migration.commit();
    }
    {
        // Most mail repeats addresses already learned or explicitly ignored.
        // Finish the read before taking the writer lock for new addresses or names.
        Query missing(db.get(),"SELECT 1 WHERE NOT EXISTS(SELECT 1 FROM ignored WHERE email=?1) "
                               "AND (NOT EXISTS(SELECT 1 FROM contacts WHERE email=?1) "
                               "OR (?2<>'' AND EXISTS(SELECT 1 FROM pending_contact_names WHERE email=?1)))");
        if (std::ranges::none_of(candidates,[&](const auto& c) {
            if (!automatic_address(c.email)) return false;
            missing.text(1,c.email);
            missing.text(2,automatic_name(c.name));
            const bool needed = missing.next();
            missing.reset();
            return needed;
        })) return;
    }
    WriteTransaction change(db.get());
    Query insert(db.get(),autoInsert);
    Query pending(db.get(),"INSERT OR IGNORE INTO pending_contact_names VALUES(?1)");
    learn_contacts(db.get(),insert,pending,candidates);
    change.commit();
}

std::size_t rebuild(const std::function<void(const ContactBatch&)>& collect,std::span<const std::wstring> excluded,
                    std::stop_token stop) {
    const auto checkCancelled = [&] {
        if (stop.stop_requested()) throw std::runtime_error("Address book rebuild cancelled");
    };
    checkCancelled();
    const auto path = book_path();
    if (path.empty()) throw std::runtime_error("Address book folder is unavailable");
    const auto directory = path.parent_path();
    std::filesystem::create_directories(directory);
    std::vector<std::filesystem::path> oldPhotos;
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        if (entry.path().extension() == L".bin" && valid_photo_key(entry.path().stem().native()))
            oldPhotos.push_back(entry.path());
    GUID guid{};
    wchar_t name[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,name,40))
        throw std::runtime_error("Could not prepare a new address book");
    const auto temporary = directory / (std::wstring(L"AddressBook.Rebuild-") + name + L".tmp");
    struct Scratch {
        const std::filesystem::path& path;
        ~Scratch() { DeleteFileW(path.c_str()); }
    } scratch{temporary};
    std::size_t count{};
    {
        auto staged = open_book(temporary,SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
        WriteTransaction prepare(staged.get());
        create_schema(staged.get());
        Query ignore(staged.get(),"INSERT OR IGNORE INTO ignored(email) VALUES(?1)");
        for (const auto& email : excluded) {
            if (!valid_email(email)) continue;
            ignore.text(1,email); ignore.next(); ignore.reset();
        }
        Query insert(staged.get(),autoInsert);
        Query pending(staged.get(),"INSERT OR IGNORE INTO pending_contact_names VALUES(?1)");
        collect([&](std::span<const Contact> batch) {
            checkCancelled();
            learn_contacts(staged.get(),insert,pending,batch);
        });
        checkCancelled();
        prepare.commit();
        Query total(staged.get(),"SELECT count(*) FROM contacts");
        if (total.next()) count = static_cast<std::size_t>(total.number(0));
    }
    checkCancelled();
    auto current = write_book(false);
    {
        Query attach(current.get(),"ATTACH DATABASE ?1 AS staged");
        attach.text(1,temporary.native());
        attach.next();
    }
    execute(current.get(),"PRAGMA secure_delete=ON");
    {
        WriteTransaction replace(current.get());
        create_pending_names(current.get());
        sqlite3_progress_handler(current.get(),1000,[](void* token) {
            return static_cast<int>(static_cast<std::stop_token*>(token)->stop_requested());
        },&stop);
        execute(current.get(),"DELETE FROM contacts; DELETE FROM ignored; DELETE FROM pending_contact_names;"
            "INSERT INTO contacts SELECT * FROM staged.contacts;"
            "INSERT INTO ignored SELECT * FROM staged.ignored;"
            "INSERT INTO pending_contact_names SELECT * FROM staged.pending_contact_names;");
        sqlite3_progress_handler(current.get(),0,nullptr,nullptr);
        checkCancelled();
        replace.commit();
    }
    execute(current.get(),"DETACH DATABASE staged; PRAGMA wal_checkpoint(TRUNCATE)");
    const auto remove = [](const std::filesystem::path& file) {
        if (!DeleteFileW(file.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            throw std::runtime_error("New address book is ready, but an old address book file could not be removed");
    };
    remove(directory / L"AddressBook.bin");
    for (const auto& file : oldPhotos) remove(file);
    return count;
}

bool valid_photo_key(std::wstring_view key) noexcept {
    return key.starts_with(L"ContactPhoto-{") && key.size() == 51 && key.ends_with(L'}') &&
        key.find_first_not_of(L"{0123456789abcdefABCDEF-}",13) == key.npos;
}

void remove_photo(std::wstring_view key) noexcept {
    if (!valid_photo_key(key)) return;
    try {
        const auto folder = data::directory(group);
        if (!folder.empty()) DeleteFileW((folder / (std::wstring(key) + L".bin")).c_str());
    } catch (...) {}
}

bool edit(std::wstring_view original,const Contact* replacement) {
    auto db = write_book();
    WriteTransaction change(db.get());
    if (replacement && !same_address(original,replacement->email)) {
        Query duplicate(db.get(),"SELECT 1 FROM contacts WHERE email=?1");
        duplicate.text(1,replacement->email);
        if (duplicate.next()) return false;
    }
    std::wstring priorPhoto;
    if (!original.empty()) {
        {
            Query prior(db.get(),"SELECT photo FROM contacts WHERE email=?1");
            prior.text(1,original);
            if (prior.next()) priorPhoto = prior.text(0);
        }
        Query erase(db.get(),"DELETE FROM contacts WHERE email=?1");
        erase.text(1,original);
        erase.next();
        if (!replacement || !same_address(original,replacement->email)) {
            Query ignore(db.get(),"INSERT OR IGNORE INTO ignored(email) VALUES(?1)");
            ignore.text(1,original);
            ignore.next();
        }
    }
    if (replacement) {
        const auto sql = std::string("INSERT INTO contacts(") + contactColumns + ") VALUES(?,?,?,?,?,?,?,?,?)";
        Query insert(db.get(),sql.c_str());
        insert_contact(insert,*replacement);
    }
    change.commit();
    if (!replacement || priorPhoto != replacement->photo) remove_photo(priorPhoto);
    return true;
}
}
