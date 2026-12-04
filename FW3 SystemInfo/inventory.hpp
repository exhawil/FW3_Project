#pragma once

#include <windows.h>
#include <objbase.h>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sysinfo {

using Text = std::wstring;
using View = std::wstring_view;
namespace fs = std::filesystem;

enum class Source {
    run_user, once_user, run_machine, once_machine, run_machine32, once_machine32,
    startup_user, startup_common, service, task
};

enum class Health { present, missing, unknown };
enum class Edit { command, target, enabled, start_type };
enum class Action : DWORD { command, target, enabled, remove, stop, start_type, task_cleanup };
enum class ServiceGroup { os, microsoft, other };
enum class ServiceImpact { low, conditional, high, critical, unverified };
enum class Review { none, matches, differs, unavailable, superseded };
inline constexpr View service_start_options[] = {L"automatic", L"delayed", L"manual", L"disabled"};

struct Id {
    Source source;
    Text name;
};

struct Target {
    Text path;
    Health health = Health::unknown;
};

struct ServiceAdvice {
    ServiceImpact impact = ServiceImpact::unverified;
    View note, source;
    bool reviewed = false;
};

struct ServiceDetails {
    Text description;
    ServiceAdvice advice;
    bool accepts_stop = false;
    std::optional<DWORD> active_dependents;
    bool dependent_count_complete = false;
};

enum class ServiceLinkKind { required_service, required_group, dependent_service };

struct ServiceLink {
    ServiceLinkKind kind;
    Text name, display_name, state;
};

struct ServiceLinks {
    std::vector<ServiceLink> entries;
    std::vector<Text> warnings;
};

struct Entry {
    Id id;
    Text title;
    Text command;
    Text trigger;
    Text state;
    Target target;
    DWORD pid = 0;
    std::vector<DWORD> matching_processes;
    bool target_editable = true;
    ServiceGroup service_group = ServiceGroup::other;
    bool differs = false;
    std::optional<ServiceDetails> service_details;
};

struct Inventory {
    std::vector<Entry> entries;
    std::vector<Text> warnings;
};

struct Failure {
    Text message;
    DWORD code;
};

struct CleanupResult {
    size_t changed = 0;
    fs::path backup;
    std::vector<Text> errors;
};

struct Snapshot {
    // Index and representation are defined by the Windows provider.
    std::vector<Text> fields;
    bool operator==(const Snapshot&) const = default;
};

struct Change {
    Text token;
    Id id;
    Action action;
    Snapshot before;
    std::optional<Snapshot> after;
    bool restored = false;
    ULONGLONG timestamp = 0;
    Review review = Review::none;
    Text previous;
    Text expected;
    Text observed;
};

[[noreturn]] void fail(Text message, DWORD code = ERROR_INVALID_DATA);
[[noreturn]] void win_fail(Text message, DWORD code = GetLastError());
void check_hresult(HRESULT result, const wchar_t* message);
bool equal(View left, View right);
struct OrdinalLess {
    using is_transparent = void;
    bool operator()(View left, View right) const noexcept {
        if (left.empty() || right.empty()) return left.empty() && !right.empty();
        return CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(),
                                    static_cast<int>(right.size()), TRUE) == CSTR_LESS_THAN;
    }
};
constexpr ULONGLONG filetime_value(FILETIME time) noexcept {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}
Text source_name(Source source);
Source parse_source(View name);
Text id_text(const Id& id);
Text startup_registration_location(const Id& id);
Id parse_id(View text);
Text health_name(Health health);
Text action_name(Action action);
Text review_name(Review review);
Text format_timestamp(ULONGLONG timestamp, bool local);

struct HiddenItem {
    Text id, name;
    ULONGLONG timestamp = 0;
};

std::vector<HiddenItem> hidden_items();
std::vector<HiddenItem> set_items_hidden(std::span<const HiddenItem> items, bool hidden);
std::vector<HiddenItem> set_item_hidden(View id, View name, bool hidden);
Target check_path(View path);
bool missing_local_path(const fs::path& path);
Health local_file_health(const fs::path& path);
Target check_command(View command);
Text number(DWORD value);
DWORD to_number(View value);
Text expand(View value);
Text known_folder(const GUID& folder);
bool absent(DWORD error);
Text path_argument(View value);
Text absolute_target(View value);
Text read_bytes(const fs::path& file, DWORD limit = 16 * 1024 * 1024);
void write_new(const fs::path& file, View bytes);
Text pack_bytes(const void* data, size_t size);
std::vector<BYTE> unpack_bytes(View data);

Inventory scan(std::optional<Source> source = {}, bool processes = false);
Inventory scan_sources(std::span<const Source> sources, bool processes = false);
Inventory scan_service_inventory(bool include_all, bool processes = false);
Entry inspect_service_details(const Id& id);
ServiceLinks inspect_service_links(const Id& id);
View service_link_kind(ServiceLinkKind kind);
Entry inspect(const Id& id, bool processes = false);
Text edit(const Id& id, Edit edit, View value);
bool elevated();
Text stop(const Id& id);
Text remove(const Id& id);
Text remove_stopped(View token);
void restore(View token);
void migrate_system_backups();
std::vector<Change> history(std::vector<Text>& warnings, std::optional<Action> active = {}, bool assess = false,
                            std::span<const Source> sources = {}, std::optional<Action> only = {});

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) noexcept : value_(value) {}
    ~Handle() { if (*this) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value_(other.value_) { other.value_ = nullptr; }
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            if (*this) CloseHandle(value_);
            value_ = other.value_;
            other.value_ = nullptr;
        }
        return *this;
    }
    explicit operator bool() const noexcept { return value_ && value_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const noexcept { return value_; }
private:
    HANDLE value_;
};


class Com {
public:
    Com() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {
        if (result_ != RPC_E_CHANGED_MODE) check_hresult(result_, L"Initialize COM");
    }
    ~Com() { if (SUCCEEDED(result_)) CoUninitialize(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
private:
    HRESULT result_;
};

struct Provider {
    void (*list)(Source, Inventory&);
    Entry (*inspect)(const Id&);
    std::optional<Snapshot> (*read)(const Id&, Action);
    std::optional<Snapshot> (*prepare)(const Id&, Action, View, const Snapshot&, const fs::path&);
    void (*apply)(const Id&, Action, const std::optional<Snapshot>&, const fs::path&, bool restoring);
    bool (*running)(const Id&) = nullptr;
    bool (*exists)(const Id&) = nullptr;
};

extern const Provider registry_provider;
extern const Provider startup_provider;
extern const Provider service_provider;
extern const Provider task_provider;
void list_services_with_details(Inventory& inventory, bool include_all);
const Provider& provider(Source source);

} // namespace sysinfo

