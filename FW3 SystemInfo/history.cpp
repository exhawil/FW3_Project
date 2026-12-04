#include "inventory.hpp"
#include "programs.hpp"
#include "start_menu.hpp"
#include "task_cleanup.hpp"
#include "Fw3Data.hpp"

#include <sddl.h>
#include <shlobj.h>
#include <aclapi.h>
#include <algorithm>
#include <memory>
#include <set>

namespace sysinfo {

bool elevated() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) win_fail(L"Read process token");
    const Handle token(raw);
    TOKEN_ELEVATION information{};
    DWORD size = 0;
    if (!GetTokenInformation(token.get(), TokenElevation, &information, sizeof information, &size))
        win_fail(L"Read elevation state");
    return information.TokenIsElevated != 0;
}

namespace {

bool machine(Source source) {
    return source != Source::run_user && source != Source::once_user && source != Source::startup_user;
}

bool machine_backup(Source source) {
    return source == Source::task ? elevated() : machine(source);
}

bool watched(Action action) {
    return action == Action::remove || action == Action::stop || action == Action::start_type ||
           action == Action::enabled || action == Action::task_cleanup;
}

struct BackupStorage {
    fs::path path;
    std::vector<Handle> directories;
};

void check_system_folder(HANDLE handle) {
    PSID owner{};
    PACL acl{};
    PSECURITY_DESCRIPTOR security{};
    const auto status = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                        &owner, nullptr, &acl, nullptr, &security);
    if (status != ERROR_SUCCESS) win_fail(L"Read system backup folder security", status);
    const std::unique_ptr<void, decltype(&LocalFree)> guard(security, LocalFree);
    if (!owner || !acl || (!IsWellKnownSid(owner, WinBuiltinAdministratorsSid) && !IsWellKnownSid(owner, WinLocalSystemSid)))
        fail(L"System backups require an Administrators-owned folder.", ERROR_ACCESS_DENIED);
    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void* raw{};
        if (!GetAce(acl, i, &raw)) win_fail(L"Read system backup permission");
        const auto* header = static_cast<const ACE_HEADER*>(raw);
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) fail(L"Unexpected system backup permission.", ERROR_ACCESS_DENIED);
        const auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(raw);
        auto sid = const_cast<DWORD*>(&ace->SidStart);
        if (!IsWellKnownSid(sid, WinBuiltinAdministratorsSid) && !IsWellKnownSid(sid, WinLocalSystemSid) &&
            !(IsWellKnownSid(sid, WinCreatorOwnerRightsSid) && ace->Mask == READ_CONTROL))
            fail(L"System backup permissions must be limited to Administrators and SYSTEM.", ERROR_ACCESS_DENIED);
    }
}

BackupStorage system_storage(const fs::path& path, bool create) {
    if (!elevated()) fail(L"Open an administrator session to access system backups.", ERROR_ELEVATION_REQUIRED);
    const auto root = path.root_path();
    if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED)
        fail(L"System backups require a local Windows volume.", ERROR_NOT_SUPPORTED);
    BackupStorage result{path, {}};
    auto current = root;
    for (const auto& part : path.relative_path()) {
        current /= part;
        const bool final = current == path;
        const DWORD access = FILE_READ_ATTRIBUTES | (final ? READ_CONTROL : 0);
        auto open = [&] {
            return Handle(CreateFileW(current.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        };
        auto handle = open();
        if (!handle && absent(GetLastError())) {
            if (!create) return {};
            PSECURITY_DESCRIPTOR descriptor{};
            if (final && !ConvertStringSecurityDescriptorToSecurityDescriptorW(
                    L"O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;RC;;;OW)", SDDL_REVISION_1, &descriptor, nullptr))
                win_fail(L"Prepare system backup folder permissions");
            const std::unique_ptr<void, decltype(&LocalFree)> guard(descriptor, LocalFree);
            SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
            if (!CreateDirectoryW(current.c_str(), final ? &security : nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                win_fail(L"Create backup storage " + current.wstring());
            handle = open();
        }
        if (!handle) win_fail(L"Open backup storage " + current.wstring());
        FILE_ATTRIBUTE_TAG_INFO info{};
        if (!GetFileInformationByHandleEx(handle.get(), FileAttributeTagInfo, &info, sizeof(info)))
            win_fail(L"Inspect backup storage " + current.wstring());
        if (!(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            ((info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (final || IsReparseTagNameSurrogate(info.ReparseTag))))
            fail(L"System backup folder cannot use a filesystem link: " + current.wstring(), ERROR_INVALID_DATA);
        if (final) check_system_folder(handle.get());
        result.directories.push_back(std::move(handle));
    }
    return result;
}

BackupStorage storage(bool system, bool create) {
    const auto path = fw3::data::directory(system ? L"FW3 SystemInfo\\SystemBackups" : L"FW3 SystemInfo\\Backups");
    if (path.empty()) fail(L"Could not find the Documents folder.", ERROR_PATH_NOT_FOUND);
    if (system) return system_storage(path, create);
    if (create) {
        std::error_code error;
        fs::create_directories(path, error);
        if (error) fail(L"Create backup storage " + path.wstring(), error.value());
    }
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        if (absent(GetLastError()) && !create) return {};
        win_fail(L"Open backup storage " + path.wstring());
    }
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"Backup storage must be an ordinary directory.", ERROR_INVALID_DATA);
    return {path, {}};
}

Text new_token(bool system) {
    GUID guid{};
    check_hresult(CoCreateGuid(&guid), L"Generate backup ID");
    wchar_t value[39]{};
    if (!StringFromGUID2(guid, value, static_cast<int>(std::size(value)))) fail(L"Format backup ID.");
    return Text(system ? L"m-" : L"u-") + Text(value + 1, 36);
}

bool token_machine(View token) {
    if (token.size() != 38 || token[1] != L'-' || (token[0] != L'u' && token[0] != L'm'))
        fail(L"Invalid backup ID.", ERROR_INVALID_PARAMETER);
    for (size_t index = 2; index < token.size(); ++index) {
        const auto ch = token[index];
        if (index == 10 || index == 15 || index == 20 || index == 25) {
            if (ch == L'-') continue;
        } else if ((ch >= L'0' && ch <= L'9') || (ch >= L'A' && ch <= L'F') || (ch >= L'a' && ch <= L'f')) {
            continue;
        }
        fail(L"Invalid backup ID.", ERROR_INVALID_PARAMETER);
    }
    return token[0] == L'm';
}

fs::path suffix(fs::path file, const wchar_t* ext) { return file += ext; }

bool marker_exists(const fs::path& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    if (!absent(GetLastError())) win_fail(L"Read backup status");
    return false;
}

Handle lock_storage(const fs::path& root) {
    const HANDLE lock = CreateFileW((root / L"changes.lock").c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                    nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (lock == INVALID_HANDLE_VALUE) win_fail(L"Lock backup storage");
    return Handle(lock);
}

void encode_field(Text& blob, View value) {
    const auto size = value.size();
    if (size > 16 * 1024 * 1024) fail(L"Backup field exceeds the size limit.", ERROR_FILE_TOO_LARGE);
    blob.push_back(static_cast<wchar_t>(size & 0xffff));
    blob.push_back(static_cast<wchar_t>(size >> 16));
    blob.append(value);
}

void encode_snapshot(Text& blob, const std::optional<Snapshot>& snapshot) {
    if (!snapshot) {
        blob.push_back(L'\0');
        return;
    }
    blob.push_back(static_cast<wchar_t>(snapshot->fields.size()));
    for (const auto& field : snapshot->fields) encode_field(blob, field);
}

Text encode(const Change& change) {
    Text record = L"FW3 SystemInfo v1";
    encode_field(record, id_text(change.id));
    record.push_back(static_cast<wchar_t>(change.action));
    encode_snapshot(record, change.before);
    encode_snapshot(record, change.after);
    return pack_bytes(record.data(), record.size() * sizeof(wchar_t));
}

class Record {
public:
    explicit Record(View data) : remaining_(data) {}
    wchar_t word() {
        if (remaining_.empty()) fail(L"Truncated backup record.");
        const auto value = remaining_.front();
        remaining_.remove_prefix(1);
        return value;
    }
    Text field() {
        size_t size = word();
        size |= static_cast<size_t>(word()) << 16;
        if (remaining_.size() < size) fail(L"Truncated backup field.");
        Text data(remaining_.substr(0, size));
        remaining_.remove_prefix(size);
        return data;
    }
    std::optional<Snapshot> snapshot() {
        const auto count = word();
        if (!count) return {};
        if (count > 9) fail(L"Invalid backup snapshot.");
        Snapshot value;
        for (unsigned i = 0; i < count; ++i) value.fields.push_back(field());
        return value;
    }
    bool empty() const { return remaining_.empty(); }
private:
    View remaining_;
};

size_t fields_for(Source source, Action action) {
    switch (source) {
    case Source::service:
        if (action == Action::command) return 6;
        if (action == Action::stop || action == Action::start_type) return 7;
        if (action == Action::remove) return 9;
        break;
    case Source::task:
        if (action == Action::enabled || action == Action::stop) return 2;
        if (action == Action::task_cleanup) return 4;
        if (action == Action::remove || action == Action::target) return 4;
        break;
    case Source::startup_user:
    case Source::startup_common:
        if (action == Action::target || action == Action::remove || action == Action::stop) return 1;
        break;
    default:
        if (action == Action::command || action == Action::remove || action == Action::stop) return 2;
    }
    fail(L"Invalid action for backup source.");
}

Change decode(const fs::path& file, const Text& token) {
    const bool system = token_machine(token);
    auto bytes = unpack_bytes(read_bytes(file, 40 * 1024 * 1024));
    if (bytes.size() % sizeof(wchar_t)) fail(L"Invalid backup record encoding.");
    Text data(bytes.size() / sizeof(wchar_t), L'\0');
    memcpy(data.data(), bytes.data(), bytes.size());
    constexpr View header = L"FW3 SystemInfo v1";
    if (!data.starts_with(header)) fail(L"Unknown backup record format.");
    Record record(View(data).substr(header.size()));
    const auto id = parse_id(record.field());
    if (id.source != Source::task && machine(id.source) != system)
        fail(L"Backup does not belong to this scope.");
    const auto action = static_cast<Action>(record.word());
    const auto fields = fields_for(id.source, action);
    auto before = record.snapshot();
    auto after = record.snapshot();
    const bool unregistered = action == Action::remove ||
        (action == Action::stop && id.source != Source::service && id.source != Source::task);
    if (!record.empty() || !before || before->fields.size() != fields ||
        (unregistered ? after.has_value() : (!after || after->fields.size() != fields)))
        fail(L"Invalid backup record fields.");
    if (action == Action::task_cleanup) {
        const auto applied = file.parent_path() / (token + L".applied");
        if (marker_exists(applied)) {
            const auto checkpoint = unpack_bytes(read_bytes(applied, 20 * sizeof(wchar_t)));
            if (checkpoint.empty() || checkpoint.size() % sizeof(wchar_t)) fail(L"Invalid task change checkpoint.");
            auto& stamp = after->fields[3];
            stamp.resize(checkpoint.size() / sizeof(wchar_t));
            memcpy(stamp.data(), checkpoint.data(), checkpoint.size());
            if (stamp.find_first_not_of(L"0123456789") != Text::npos) fail(L"Invalid task change checkpoint.");
        }
    }
    return {token, id, action, std::move(*before), std::move(after),
            marker_exists(file.parent_path() / (token + L".done"))};
}

Text change_item_locked(const Id& id, Action action, View value, const fs::path& root, bool system,
                        const std::optional<Snapshot>* stopped = nullptr) {
    fields_for(id.source, action);
    const auto& source = provider(id.source);
    const auto before = source.read(id, action);
    if (!before) fail(L"Startup item does not exist.", ERROR_NOT_FOUND);
    const Text token = new_token(system);
    const auto base = root / token;
    const auto after = source.prepare(id, action, value, *before, base);
    if (before == after) fail(L"The requested value is already set.", ERROR_ALREADY_EXISTS);
    const auto file = suffix(base, L".txn");
    write_new(file, encode({token, id, action, *before, after}));
    try {
        if (source.read(id, action) != before || (stopped && source.read(id, Action::stop) != *stopped))
            fail(L"Startup item changed before the operation could be applied.", ERROR_REVISION_MISMATCH);
        source.apply(id, action, after, base, false);
        if (watched(action))
            write_new(suffix(base, L".applied"), pack_bytes(nullptr, 0));
    } catch (const Failure& error) {
        fail(error.message + L"\nBackup ID: " + token, error.code);
    }
    return token;
}

Text change_item(const Id& original, Action action, View value) {
    const Id id = parse_id(id_text(original));
    const bool system = machine_backup(id.source);
    const auto root = storage(system, true);
    const auto lock = lock_storage(root.path);
    return change_item_locked(id, action, value, root.path, system);
}

} // namespace


void with_registry_cleanup_backups(bool create, const std::function<void(const fs::path&)>& use) {
    const auto root = storage(true, create);
    if (root.path.empty()) {
        use({});
        return;
    }
    const auto lock = lock_storage(root.path);
    use(root.path);
}

const wchar_t* registry_cleanup_record_suffix(RegistryCleanupKind kind) {
    return kind == RegistryCleanupKind::app_paths ? L".apppath" : L".assoc";
}

namespace {

constexpr View registry_cleanup_header(RegistryCleanupKind kind) {
    return kind == RegistryCleanupKind::app_paths ? L"FW3 App Paths v1" : L"FW3 File Association v1";
}

fs::path registry_cleanup_record_path(RegistryCleanupKind kind, const fs::path& folder, View id) {
    return folder / (Text(id) + registry_cleanup_record_suffix(kind));
}

} // namespace

fs::path save_registry_cleanup_export(RegistryCleanupKind kind, const fs::path& folder, View registry_file) {
    const auto* prefix = kind == RegistryCleanupKind::app_paths ? L"app-paths-" : L"file-associations-";
    const auto file = folder / (prefix + new_token(true) + L".reg");
    write_new(file, pack_bytes(registry_file.data(), registry_file.size() * sizeof(wchar_t)));
    return file;
}

Text write_registry_cleanup_record(RegistryCleanupKind kind, const fs::path& folder,
                                   const RegistryCleanupEntry& entry, View account) {
    const auto id = new_token(true);
    Text record(registry_cleanup_header(kind));
    encode_field(record, program_scope(entry.scope));
    encode_field(record, account);
    encode_field(record, entry.subkey);
    encode_field(record, entry.extensions);
    encode_field(record, entry.executable);
    record.push_back(static_cast<wchar_t>(entry.type));
    encode_field(record, pack_bytes(entry.value.data(), entry.value.size()));
    write_new(registry_cleanup_record_path(kind, folder, id), pack_bytes(record.data(), record.size() * sizeof(wchar_t)));
    return id;
}

RegistryCleanupChange read_registry_cleanup_record(RegistryCleanupKind kind, const fs::path& folder, View id) {
    if (!token_machine(id)) fail(L"Invalid registry cleanup backup ID.", ERROR_INVALID_PARAMETER);
    const auto path = registry_cleanup_record_path(kind, folder, id);
    const auto data = unpack_bytes(read_bytes(path, 1024 * 1024));
    if (data.size() % sizeof(wchar_t)) fail(L"Invalid registry cleanup backup encoding.");
    Text text(data.size() / sizeof(wchar_t), L'\0');
    if (!data.empty()) memcpy(text.data(), data.data(), data.size());
    const auto header = registry_cleanup_header(kind);
    if (!text.starts_with(header)) fail(L"Unknown registry cleanup backup format.");
    Record record(View(text).substr(header.size()));
    RegistryCleanupChange change{};
    change.id = id;
    auto& entry = change.entry;
    const auto scope = record.field();
    if (scope == L"user") entry.scope = ProgramScope::user;
    else if (scope == L"machine64") entry.scope = ProgramScope::machine64;
    else fail(L"Invalid registry cleanup backup scope.");
    change.account = record.field();
    if ((entry.scope == ProgramScope::user && change.account.empty()) ||
        (entry.scope != ProgramScope::user && !change.account.empty()))
        fail(L"Invalid registry cleanup backup account.");
    entry.subkey = record.field();
    entry.extensions = record.field();
    entry.executable = record.field();
    entry.type = record.word();
    entry.value = unpack_bytes(record.field());
    if (!record.empty() || (entry.type != REG_SZ && entry.type != REG_EXPAND_SZ) ||
        entry.value.size() < sizeof(wchar_t) || entry.value.size() > 65536 ||
        entry.value.size() % sizeof(wchar_t))
        fail(L"Invalid saved registry value.");
    entry.command.resize(entry.value.size() / sizeof(wchar_t));
    memcpy(entry.command.data(), entry.value.data(), entry.value.size());
    if (entry.command.find(L'\0') != entry.command.size() - 1)
        fail(L"Invalid saved registry value.");
    entry.command.pop_back();
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) win_fail(L"Read registry backup date");
    change.timestamp = filetime_value(info.ftCreationTime);
    const auto applied = suffix(path, L"-applied");
    if (marker_exists(applied)) {
        const auto stamp = unpack_bytes(read_bytes(applied, sizeof(ULONGLONG)));
        if (stamp.size() != sizeof(ULONGLONG)) fail(L"Invalid registry cleanup apply record.");
        ULONGLONG value{};
        memcpy(&value, stamp.data(), sizeof(value));
        change.applied_stamp = value;
        change.state = marker_exists(suffix(path, L"-restored")) ?
            RegistryCleanupState::restored : RegistryCleanupState::removed;
    }
    return change;
}

void mark_registry_cleanup_applied(RegistryCleanupKind kind, const fs::path& folder, View id, ULONGLONG stamp) {
    write_new(suffix(registry_cleanup_record_path(kind, folder, id), L"-applied"), pack_bytes(&stamp, sizeof(stamp)));
}

void mark_registry_cleanup_restored(RegistryCleanupKind kind, const fs::path& folder, View id) {
    write_new(suffix(registry_cleanup_record_path(kind, folder, id), L"-restored"), pack_bytes(nullptr, 0));
}

fs::path save_start_menu_backup(std::span<const StartShortcutBackup> entries) {
    const auto root = storage(true, true);
    const auto folder = root.path / (L"start-menu-" + new_token(true));
    if (!CreateDirectoryW(folder.c_str(), nullptr)) win_fail(L"Create Start menu backup folder");
    for (const auto& entry : entries) {
        const auto path = folder / entry.relative_path;
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        if (error) fail(L"Create Start menu backup subfolder: " + path.parent_path().wstring(), error.value());
        write_new(path, entry.contents);
    }
    return folder;
}

Text edit(const Id& id, Edit kind, View value) {
    return change_item(id, kind == Edit::command ? Action::command :
                          kind == Edit::target ? Action::target :
                          kind == Edit::enabled ? Action::enabled : Action::start_type, value);
}

Text stop(const Id& id) { return change_item(id, Action::stop, {}); }

Text disable_broken_task(const TaskCleanupEntry& entry) {
    const auto id = parse_id(L"task:" + entry.path);
    if (!entry.enabled || entry.health != Health::missing || entry.snapshot.fields.size() != 4)
        fail(L"The task has no confirmed missing target or cannot be changed safely.", ERROR_NOT_SUPPORTED);
    if (!elevated()) fail(L"Open an elevated terminal to disable scheduled tasks.", ERROR_ELEVATION_REQUIRED);
    const auto root = storage(true, true);
    const auto lock = lock_storage(root.path);
    const auto token = new_token(true);
    const auto base = root.path / token;
    auto after = entry.snapshot;
    after.fields[0] = L"0";
    after.fields[3].clear();
    write_new(suffix(base, L".txn"), encode({token, id, Action::task_cleanup, entry.snapshot, after}));
    try {
        const auto observed = set_task_cleanup_state(id, entry.snapshot, false);
        const auto& stamp = observed.fields[3];
        try {
            write_new(suffix(base, L".applied"), pack_bytes(stamp.data(), stamp.size() * sizeof(wchar_t)));
        } catch (const Failure&) {
            (void)set_task_cleanup_state(id, observed, true);
            throw;
        }
    } catch (const Failure& error) {
        fail(error.message + L"\nBackup ID: " + token, error.code);
    }
    return token;
}

Text remove(const Id& id) {
    if (!elevated())
        fail(L"Open an elevated terminal or launch FW3 SystemInfo as administrator.", ERROR_ELEVATION_REQUIRED);
    return change_item(id, Action::remove, {});
}

Text remove_stopped(View token) {
    if (!elevated())
        fail(L"Open an elevated terminal or launch FW3 SystemInfo as administrator.", ERROR_ELEVATION_REQUIRED);
    const bool system = token_machine(token);
    const auto root = storage(system, false);
    if (root.path.empty()) fail(L"Backup does not exist.", ERROR_NOT_FOUND);
    const auto lock = lock_storage(root.path);
    const auto base = root.path / token;
    const auto backup = decode(suffix(base, L".txn"), Text(token));
    if (!system && backup.id.source == Source::task)
        fail(L"This task backup was created in a standard session. Manage the task in Task Scheduler.", ERROR_ACCESS_DENIED);
    if (backup.restored || backup.action != Action::stop || marker_exists(suffix(base, L".deleted")))
        fail(L"This backup is not an active stopped item.", ERROR_NOT_FOUND);
    if (provider(backup.id.source).read(backup.id, Action::stop) != backup.after)
        fail(L"The stopped item has changed.", ERROR_REVISION_MISMATCH);
    if (!backup.after) {
        // Run and Startup stops already moved the registration into this backup.
        write_new(suffix(base, L".deleted"), pack_bytes(nullptr, 0));
        return Text(token);
    }
    return change_item_locked(backup.id, Action::remove, {}, root.path, system, &backup.after);
}

static void restore_change(View token, bool task_cleanup_only) {
    const bool system = token_machine(token);
    if (system && !elevated()) fail(L"Open an elevated terminal or launch FW3 SystemInfo as administrator.", ERROR_ELEVATION_REQUIRED);
    const auto root = storage(system, false);
    if (root.path.empty()) fail(L"Backup does not exist.", ERROR_NOT_FOUND);
    const auto lock = lock_storage(root.path);
    const auto base = root.path / token;
    const auto backup = decode(suffix(base, L".txn"), Text(token));
    if (task_cleanup_only && backup.action != Action::task_cleanup)
        fail(L"This backup is not a scheduled task cleanup record.", ERROR_INVALID_PARAMETER);
    if (backup.restored) fail(L"Backup has already been restored.", ERROR_ALREADY_EXISTS);
    if (!system && backup.id.source == Source::task)
        fail(L"This task backup was created in a standard session. Manage the task in Task Scheduler.", ERROR_ACCESS_DENIED);
    const auto& source = provider(backup.id.source);
    if (backup.action == Action::task_cleanup) {
        if (backup.after->fields[3].empty())
            fail(L"The task was not confirmed disabled by this cleanup.", ERROR_REVISION_MISMATCH);
        (void)set_task_cleanup_state(backup.id, *backup.after, true);
        write_new(suffix(base, L".done"), pack_bytes(nullptr, 0));
        return;
    }
    const auto current = source.read(backup.id, backup.action);
    if (current != backup.before) {
        if (current != backup.after)
            fail(L"Startup item differs from the backed-up change. Restoration would overwrite a newer setting.",
                 ERROR_REVISION_MISMATCH);
        source.apply(backup.id, backup.action, backup.before, base, true);
    }
    write_new(suffix(base, L".done"), pack_bytes(nullptr, 0));
}

void restore(View token) { restore_change(token, false); }
void restore_broken_task(View token) { restore_change(token, true); }

void migrate_system_backups() {
    const auto legacy = fs::path(known_folder(FOLDERID_ProgramFiles)) / L"FW3 SystemInfo Backups";
    auto original = system_storage(legacy, false);
    const auto destination = storage(true, true);
    if (original.path.empty()) return;
    {
        const auto old_lock = lock_storage(original.path);
        const auto new_lock = lock_storage(destination.path);
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(original.path)) {
            const auto path = entry.path();
            const auto ext = path.extension().wstring();
            if (ext != L".txn" && ext != L".item" && ext != L".done" && ext != L".applied" && ext != L".deleted") continue;
            try { if (!token_machine(path.stem().wstring())) continue; }
            catch (const Failure&) { continue; }
            files.push_back(path);
        }
        std::ranges::sort(files, {}, [](const auto& path) { return path.extension() == L".txn"; });
        for (const auto& path : files) {
            const auto target = destination.path / path.filename();
            if (marker_exists(target) && read_bytes(target, 40 * 1024 * 1024) != read_bytes(path, 40 * 1024 * 1024))
                fail(L"A different system backup already exists: " + target.wstring(), ERROR_REVISION_MISMATCH);
        }
        for (const auto& path : files) {
            const auto target = destination.path / path.filename();
            if (marker_exists(target)) continue;
            WIN32_FILE_ATTRIBUTE_DATA times{};
            if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &times)) win_fail(L"Read system backup dates");
            write_new(target, read_bytes(path, 40 * 1024 * 1024));
            const Handle file(CreateFileW(target.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                            FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (!file || !SetFileTime(file.get(), &times.ftCreationTime, nullptr, &times.ftLastWriteTime))
                win_fail(L"Preserve system backup dates");
        }
        for (const auto& path : files) {
            const auto target = destination.path / path.filename();
            if (read_bytes(target, 40 * 1024 * 1024) != read_bytes(path, 40 * 1024 * 1024))
                fail(L"A system backup changed during migration: " + path.wstring(), ERROR_REVISION_MISMATCH);
        }
        for (const auto& path : files) if (!DeleteFileW(path.c_str())) win_fail(L"Remove migrated backup " + path.wstring());
    }
    const auto lock = legacy / L"changes.lock";
    if (!DeleteFileW(lock.c_str()) && !absent(GetLastError())) win_fail(L"Remove legacy backup lock");
    original.directories.clear();
    if (!RemoveDirectoryW(legacy.c_str()) && !absent(GetLastError())) win_fail(L"Remove legacy backup folder " + legacy.wstring());
}

namespace {

Text condition(const Change& change, const Snapshot& snapshot) {
    if (change.id.source == Source::task) return snapshot.fields.at(0) == L"1" ? L"enabled" : L"disabled";
    switch (to_number(snapshot.fields.at(1))) {
    case SERVICE_AUTO_START: return snapshot.fields.at(6) == L"1" ? L"automatic (delayed)" : L"automatic";
    case SERVICE_DEMAND_START: return L"manual";
    case SERVICE_DISABLED: return L"disabled";
    default: return L"unknown";
    }
}

void compare_current(Change& summary, const Change& backup) {
    const auto& source = provider(backup.id.source);
    if (backup.action == Action::task_cleanup) {
        const auto current = source.read(backup.id, backup.action);
        summary.expected = L"disabled";
        summary.observed = current ? condition(backup, *current) : L"unregistered";
        if (backup.after->fields[3].empty()) summary.review = Review::none;
        else summary.review = current == backup.after ? Review::matches : Review::differs;
        return;
    }
    if (!backup.after) {
        summary.expected = L"unregistered";
        const bool exists = source.exists ? source.exists(backup.id) : source.read(backup.id, Action::command).has_value();
        summary.observed = exists ? L"registered" : L"unregistered";
    } else {
        summary.expected = condition(backup, *backup.after);
        std::optional<Snapshot> current;
        try {
            current = source.read(backup.id, backup.action);
            summary.observed = current ? condition(backup, *current) : L"unregistered";
        } catch (const Failure& error) {
            if (backup.id.source != Source::task || error.code != ERROR_NOT_SUPPORTED) throw;
            summary.observed = L"startup condition changed";
        }
        if (current && backup.action == Action::stop && source.running && source.running(backup.id))
            summary.observed += L" / running";
    }
    summary.review = summary.expected == summary.observed ? Review::matches : Review::differs;
}

struct HistoryRecord {
    Change change;
    fs::path file;
    bool applied;
};

bool active_change(const Change& change, Action action) {
    return change.action == action && !change.restored && change.review != Review::superseded &&
           change.review != Review::none;
}

} // namespace

std::vector<Change> history(std::vector<Text>& warnings, std::optional<Action> active, bool assess,
                            std::span<const Source> sources, std::optional<Action> only) {
    std::vector<HistoryRecord> records;
    assess = assess || active.has_value();
    BackupStorage stores[2];
    for (const bool system : {false, true}) {
        try {
            if (system && !elevated()) continue;
            stores[system] = storage(system, false);
            const auto& path = stores[system].path;
            if (path.empty()) continue;
            WIN32_FIND_DATAW file{};
            const auto find = FindFirstFileW((path / L"*.txn").c_str(), &file);
            if (find == INVALID_HANDLE_VALUE) {
                if (absent(GetLastError())) continue;
                win_fail(L"Enumerate startup backups");
            }
            struct FindGuard { HANDLE handle; ~FindGuard() { FindClose(handle); } } guard{find};
            do {
                if (file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                const auto token = fs::path(file.cFileName).stem().wstring();
                try {
                    const auto record = path / file.cFileName;
                    auto change = decode(record, token);
                    if (only && change.action != *only) continue;
                    if (!sources.empty() && std::ranges::find(sources, change.id.source) == sources.end()) continue;
                    const auto base = path / token;
                    change.timestamp = filetime_value(file.ftCreationTime);
                    WIN32_FILE_ATTRIBUTE_DATA promotion{};
                    const bool promoted = change.action == Action::stop &&
                        GetFileAttributesExW(suffix(base, L".deleted").c_str(), GetFileExInfoStandard, &promotion);
                    if (promoted) {
                        change.action = Action::remove;
                        change.timestamp = filetime_value(promotion.ftCreationTime);
                    }
                    if (change.action == Action::start_type) {
                        change.previous = condition(change, change.before);
                        change.expected = condition(change, *change.after);
                    }
                    const bool applied = assess && !change.restored && watched(change.action) &&
                        (promoted || marker_exists(suffix(base, L".applied")));
                    change.before.fields.clear();
                    change.after.reset();
                    records.push_back({std::move(change), record, applied});
                } catch (const Failure& error) {
                    warnings.push_back(token + L": " + error.message);
                }
            } while (FindNextFileW(find, &file));
            if (GetLastError() != ERROR_NO_MORE_FILES) win_fail(L"Enumerate startup backups");
        } catch (const Failure& error) {
            warnings.push_back(error.message);
        }
    }
    std::ranges::sort(records, std::greater{}, [](const auto& entry) { return entry.change.timestamp; });
    std::vector<Change> result;
    result.reserve(records.size());
    std::set<Text, OrdinalLess> reviewed;
    for (auto& item : records) {
        auto& change = item.change;
        if (assess && !change.restored && watched(change.action)) {
            auto id = id_text(change.id);
            if (change.action == Action::task_cleanup) id += L"\ncleanup";
            if (reviewed.contains(id)) {
                change.review = Review::superseded;
            } else {
                try {
                    compare_current(change, decode(item.file, change.token));
                } catch (const Failure& error) {
                    change.review = Review::unavailable;
                    warnings.push_back(id + L": " + error.message);
                }
                if (item.applied || change.review == Review::matches) reviewed.insert(id);
                else change.review = Review::none;
            }
        }
        if (!active || active_change(change, *active)) result.push_back(std::move(change));
    }
    return result;
}

std::vector<Change> task_cleanup_history(std::vector<Text>& warnings) {
    return history(warnings, {}, true, {}, Action::task_cleanup);
}

} // namespace sysinfo

