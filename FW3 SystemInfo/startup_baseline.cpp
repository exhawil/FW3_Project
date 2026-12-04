#include "startup_baseline.hpp"

#include "Fw3Data.hpp"
#include <algorithm>
#include <cstring>
#include <map>

namespace sysinfo {
namespace {

constexpr View header = L"FW3 SystemInfo Startup Baseline 1";
constexpr DWORD file_limit = 32 * 1024 * 1024;
constexpr wchar_t group[] = L"FW3 SystemInfo", baseline_name[] = L"StartupBaseline";
constexpr DWORD list_limit = 20000;

void put_number(Text& data, DWORD number) {
    data += static_cast<wchar_t>(number & 0xffff);
    data += static_cast<wchar_t>(number >> 16);
}

void put_text(Text& data, View value) {
    if (value.size() > file_limit / sizeof(wchar_t) ||
        data.size() + 2 + value.size() > file_limit / sizeof(wchar_t))
        fail(L"Startup baseline exceeds the size limit.", ERROR_FILE_TOO_LARGE);
    put_number(data, static_cast<DWORD>(value.size()));
    data += value;
}

Text encode(const StartupBaseline& baseline) {
    if (baseline.entries.size() > list_limit || baseline.warnings.size() > list_limit)
        fail(L"Too many items for a startup baseline.", ERROR_FILE_TOO_LARGE);
    Text data(header);
    put_number(data, static_cast<DWORD>(baseline.captured));
    put_number(data, static_cast<DWORD>(baseline.captured >> 32));
    for (const bool complete : baseline.complete) put_number(data, complete);
    put_number(data, static_cast<DWORD>(baseline.entries.size()));
    for (const auto& entry : baseline.entries) {
        put_text(data, id_text(entry.id));
        put_text(data, entry.title);
        put_text(data, entry.trigger);
        put_text(data, entry.state);
        put_text(data, entry.command);
        put_text(data, entry.target.path);
        put_number(data, static_cast<DWORD>(entry.target.health));
    }
    put_number(data, static_cast<DWORD>(baseline.warnings.size()));
    for (const auto& warning : baseline.warnings) put_text(data, warning);
    if (data.size() > file_limit / sizeof(wchar_t))
        fail(L"Startup baseline exceeds the size limit.", ERROR_FILE_TOO_LARGE);
    return data;
}

class Record {
public:
    explicit Record(View body) : body_(body) {}
    DWORD number() {
        const auto value = take(2);
        return static_cast<DWORD>(value[0]) | (static_cast<DWORD>(value[1]) << 16);
    }
    Text text() { return Text(take(number())); }
    DWORD count() {
        const auto value = number();
        if (value > list_limit) fail(L"Invalid startup baseline item count.");
        return value;
    }
    bool empty() const { return body_.empty(); }
private:
    View take(size_t size) {
        if (size > body_.size()) fail(L"Truncated startup baseline.");
        const auto value = body_.substr(0, size);
        body_.remove_prefix(size);
        return value;
    }
    View body_;
};

using EntryIndex = std::map<Text, const Entry*, OrdinalLess>;

EntryIndex index(const StartupBaseline& snapshot) {
    EntryIndex result;
    for (const auto& entry : snapshot.entries)
        if (!result.emplace(id_text(entry.id), &entry).second) fail(L"Duplicate ID in startup baseline.");
    return result;
}

bool same_settings(const Entry& before, const Entry& after) {
    return before.title == after.title && before.trigger == after.trigger && before.state == after.state &&
        before.command == after.command && before.target.path == after.target.path &&
        before.target.health == after.target.health;
}

} // namespace

StartupBaseline capture_startup(std::stop_token cancellation) {
    StartupBaseline result;
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    result.captured = filetime_value(time);
    for (size_t i = 0; i < result.complete.size(); ++i) {
        if (cancellation.stop_requested()) fail(L"Startup baseline capture cancelled.", ERROR_CANCELLED);
        const auto source = static_cast<Source>(i);
        auto source_data = scan(source);
        result.complete[i] = source_data.warnings.empty();
        for (auto& warning : source_data.warnings) result.warnings.push_back(std::move(warning));
        for (auto& entry : source_data.entries) {
            if (source == Source::service) entry.state.clear();
            entry.matching_processes.clear();
            entry.pid = 0;
            result.entries.push_back(std::move(entry));
        }
    }
    if (cancellation.stop_requested()) fail(L"Startup baseline capture cancelled.", ERROR_CANCELLED);
    (void)index(result);
    return result;
}

StartupBaseline load_startup_baseline(const fs::path& file) {
    const auto bytes = unpack_bytes(read_bytes(file, file_limit));
    if (bytes.size() % sizeof(wchar_t)) fail(L"Invalid startup baseline encoding.");
    Text data(bytes.size() / sizeof(wchar_t), L'\0');
    if (!bytes.empty()) memcpy(data.data(), bytes.data(), bytes.size());
    if (!data.starts_with(header)) fail(L"Unknown startup baseline format.");
    Record record(View(data).substr(header.size()));
    StartupBaseline baseline;
    const auto low = record.number();
    baseline.captured = low | (static_cast<ULONGLONG>(record.number()) << 32);
    if (!baseline.captured) fail(L"Missing startup baseline date.");
    for (auto& complete : baseline.complete) {
        const auto marker = record.number();
        if (marker > 1) fail(L"Invalid startup baseline coverage.");
        complete = marker != 0;
    }
    const auto entries = record.count();
    baseline.entries.reserve(entries);
    for (DWORD i = 0; i < entries; ++i) {
        Entry entry{};
        entry.id = parse_id(record.text());
        entry.title = record.text();
        entry.trigger = record.text();
        entry.state = record.text();
        entry.command = record.text();
        entry.target.path = record.text();
        const auto health = record.number();
        if (health > static_cast<DWORD>(Health::unknown)) fail(L"Invalid startup baseline target state.");
        entry.target.health = static_cast<Health>(health);
        baseline.entries.push_back(std::move(entry));
    }
    const auto warnings = record.count();
    baseline.warnings.reserve(warnings);
    for (DWORD i = 0; i < warnings; ++i) baseline.warnings.push_back(record.text());
    if (!record.empty()) fail(L"Unexpected data after startup baseline records.");
    (void)index(baseline);
    return baseline;
}

void save_startup_baseline(const StartupBaseline& snapshot, const fs::path& file) {
    const auto data = encode(snapshot);
    write_new(file, pack_bytes(data.data(), data.size() * sizeof(wchar_t)));
}

fs::path default_startup_baseline() {
    const auto path = fw3::data::directory(group);
    if (path.empty()) fail(L"Could not find the Documents folder.", ERROR_PATH_NOT_FOUND);
    return path / (Text(baseline_name) + L".bin");
}

void save_default_startup_baseline(const StartupBaseline& snapshot) {
    const auto data = encode(snapshot);
    if (!fw3::data::write(group, baseline_name, data.data(), static_cast<DWORD>(data.size() * sizeof(wchar_t))))
        fail(L"Could not save the startup baseline.", ERROR_WRITE_FAULT);
}

std::vector<StartupDifference> compare_startup(const StartupBaseline& baseline, const StartupBaseline& current) {
    auto previous = index(baseline);
    const auto latest = index(current);
    std::vector<StartupDifference> result;
    for (const auto& [id, after] : latest) {
        const auto found = previous.find(id);
        if (found == previous.end()) {
            if (baseline.complete[static_cast<size_t>(after->id.source)])
                result.push_back({StartupDifferenceKind::added, nullptr, after});
        } else {
            if (!same_settings(*found->second, *after))
                result.push_back({StartupDifferenceKind::changed, found->second, after});
            previous.erase(found);
        }
    }
    for (const auto& [id, before] : previous)
        if (current.complete[static_cast<size_t>(before->id.source)])
            result.push_back({StartupDifferenceKind::removed, before, nullptr});
    return result;
}

View startup_difference_kind(StartupDifferenceKind kind) {
    switch (kind) {
    case StartupDifferenceKind::added: return L"added";
    case StartupDifferenceKind::removed: return L"removed";
    case StartupDifferenceKind::changed: return L"changed";
    }
    return {};
}

} // namespace sysinfo
