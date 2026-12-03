#include "Fw3MailContacts.hpp"
#include "Fw3Data.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>

namespace fw3::contacts {
namespace {
constexpr auto group = L"FW3 MailClient";
constexpr auto bookKey = L"AddressBook";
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

struct Lock {
    HANDLE handle = CreateMutexW(nullptr,FALSE,L"Local\\FW3.MailClient.AddressBook");
    bool acquired{};
    Lock() {
        if (!handle) throw std::runtime_error("Could not lock address book");
        const auto status = WaitForSingleObject(handle,1000);
        acquired = status == WAIT_OBJECT_0 || status == WAIT_ABANDONED;
        if (!acquired) {
            CloseHandle(handle);
            throw std::runtime_error("Address book is busy");
        }
    }
    ~Lock() { ReleaseMutex(handle); CloseHandle(handle); }
};

void save(const std::vector<Contact>& contacts) {
    std::wstring text;
    for (const auto& c : contacts)
        text += c.name + L'\t' + c.email + L'\t' + c.englishName + L'\t' + c.organization + L'\t' +
            c.photo + L'\t' + c.company + L'\t' + c.address + L'\t' + c.phone1 + L'\t' + c.phone2 + L'\n';
    const auto size = text.size() * sizeof(wchar_t);
    if (size > byteLimit || !data::write(group,bookKey,text.data(),static_cast<DWORD>(size)))
        throw std::runtime_error("Could not save address book");
}

std::wstring_view mail_id(std::wstring_view address) { return address.substr(0,address.find(L'@')); }

Contact named(std::wstring_view display,std::wstring_view email) {
    Contact result;
    result.email = email;
    display = trim(display);
    if (display.size() >= 2 && display.front() == L'"' && display.back() == L'"')
        display = trim(display.substr(1,display.size() - 2));
    const auto split = display.find_first_of(L" \t\r\n\u00a0(");
    const auto first = display.substr(0,split);
    const bool korean = first.size() >= 2 && first.size() <= 6 &&
        std::ranges::all_of(first,[](wchar_t c){ return c >= L'\uac00' && c <= L'\ud7a3'; });
    if (!korean) {
        if (safe_field(display) && !same_address(display,email) && !same_address(display,mail_id(email)))
            result.name = display;
        return result;
    }
    result.name = first;
    auto details = split == display.npos ? std::wstring_view{} : trim(display.substr(split));
    const auto open = details.rfind(L'(');
    if (open != details.npos && details.ends_with(L')')) {
        const auto english = trim(details.substr(open + 1,details.size() - open - 2));
        if (std::ranges::any_of(english,[](wchar_t c){ return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'); }) &&
            std::ranges::all_of(english,[](wchar_t c){ return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                                                           c == L' ' || c == L'-' || c == L'\'' || c == L'.'; })) {
            if (safe_field(english)) result.englishName = english;
            details = trim(details.substr(0,open));
        }
    }
    if (safe_field(details)) result.organization = details;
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

std::vector<Contact> suggest(std::span<const Contact> entries,std::wstring_view query,size_t limit,
                            std::span<const Contact> excluded) {
    query = trim(query);
    if (query.empty() || !limit) return {};
    const auto rank = [&](const Contact& c) {
        const auto id = mail_id(c.email);
        const std::wstring_view values[]{c.name,id,c.englishName,c.email};
        for (const auto value : values) if (same_address(value,query)) return 0;
        for (const auto value : values) if (value.size() >= query.size() && same_address(value.substr(0,query.size()),query)) return 1;
        return 2;
    };
    std::vector<std::pair<int,const Contact*>> matches;
    for (const auto& entry : entries) {
        const auto score = rank(entry);
        if (score < 2 && std::ranges::none_of(excluded,[&](const auto& item) {
                return same_address(item.email,entry.email);
            })) matches.emplace_back(score,&entry);
    }
    const auto count = std::min(limit,matches.size());
    std::partial_sort(matches.begin(),matches.begin() + count,matches.end(),[](const auto& a,const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return LessAddress{}(a.second->email,b.second->email);
    });
    std::vector<Contact> result;
    for (size_t i = 0; i < count; ++i) result.push_back(*matches[i].second);
    return result;
}

std::vector<Contact> read() {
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

void learn(std::span<const Contact> candidates) {
    if (candidates.empty()) return;
    const Lock lock;
    auto current = read();
    std::map<std::wstring,size_t,LessAddress> known;
    for (size_t i = 0; i < current.size(); ++i) known.try_emplace(current[i].email,i);
    bool changed = false;
    for (const auto& c : candidates) {
        if (!valid_email(c.email) || !safe_field(c.name) || !safe_field(c.englishName) || !safe_field(c.organization)) continue;
        const auto [pos,inserted] = known.try_emplace(c.email,current.size());
        if (inserted) {
            current.push_back(c);
            changed = true;
            continue;
        }
        auto& existing = current[pos->second];
        for (auto field : {&Contact::name,&Contact::englishName,&Contact::organization}) {
            if ((existing.*field).empty() && !(c.*field).empty()) {
                existing.*field = c.*field;
                changed = true;
            }
        }
    }
    if (changed) save(current);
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
    const Lock lock;
    auto entries = read();
    if (replacement && std::ranges::any_of(entries,[&](const auto& entry) {
        return !same_address(entry.email,original) && same_address(entry.email,replacement->email);
    })) return false;
    const auto position = std::ranges::find_if(entries,[&](const auto& entry) { return same_address(entry.email,original); });
    const auto priorPhoto = position == entries.end() ? std::wstring{} : position->photo;
    const bool removePriorPhoto = !replacement || priorPhoto != replacement->photo;
    if (position != entries.end()) entries.erase(position);
    if (replacement) entries.push_back(*replacement);
    save(entries);
    if (removePriorPhoto) remove_photo(priorPhoto);
    return true;
}
}
