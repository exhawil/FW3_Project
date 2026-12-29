#include "inventory.hpp"
#include "programs.hpp"
#include "residues.hpp"
#include "start_menu.hpp"
#include "storage_cleanup.hpp"
#include "shell_extensions.hpp"
#include "service_advice.hpp"
#include "task_cleanup.hpp"
#include "file_audit.hpp"
#include "startup_baseline.hpp"
#include "disk_benchmark.hpp"
#include "network_map.hpp"
#include "wifi.hpp"

#include <algorithm>
#include <exception>

namespace {

using namespace sysinfo;

void print(DWORD stream, View value) {
    const HANDLE output = GetStdHandle(stream);
    DWORD mode = 0;
    if (GetConsoleMode(output, &mode)) {
        while (!value.empty()) {
            DWORD written = 0;
            auto length = static_cast<DWORD>(std::min<size_t>(value.size(), 8192));
            if (length < value.size() && value[length-1] >= 0xd800 && value[length-1] <= 0xdbff) --length;
            if (!WriteConsoleW(output, value.data(), length, &written, nullptr) || !written)
                win_fail(L"Write console output");
            value.remove_prefix(written);
        }
        return;
    }
    if (value.empty()) return;
    const auto size = static_cast<int>(value.size());
    const auto length = WideCharToMultiByte(CP_UTF8, 0, value.data(), size, nullptr, 0, nullptr, nullptr);
    if (!length) win_fail(L"Encode UTF-8 output");
    std::string bytes(length, '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, value.data(), size, bytes.data(), length, nullptr, nullptr))
        win_fail(L"Encode UTF-8 output");
    DWORD offset = 0;
    while (offset < bytes.size()) {
        DWORD written = 0;
        if (!WriteFile(output, bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset), &written, nullptr) || !written)
            win_fail(L"Write output");
        offset += written;
    }
}

void out(View value) { print(STD_OUTPUT_HANDLE, value); }
void err(View value) { print(STD_ERROR_HANDLE, value); }

// Batch only completed inventories. Progress and diagnostics stay immediate.
template<class Entries, class Render>
void write_rows(const Entries& entries, bool json, Render render) {
    Text batch;
    bool first = true;
    for (const auto& entry : entries) {
        if (json && !first) batch += L",\n";
        batch += render(entry, json);
        if (!json) batch += L'\n';
        first = false;
        if (batch.size() >= 8192) {
            out(batch);
            batch.clear();
        }
    }
    if (json) batch += L"\n]\n";
    if (!batch.empty()) out(batch);
}

Text escaped(View value, bool json) {
    Text result;
    if (json) result += L'"';
    constexpr wchar_t hex[] = L"0123456789abcdef";
    for (const auto ch : value) {
        switch (ch) {
        case L'\\': result += L"\\\\"; break;
        case L'"': result += json ? L"\\\"" : L"\""; break;
        case L'\n': result += L"\\n"; break;
        case L'\r': result += L"\\r"; break;
        case L'\t': result += L"\\t"; break;
        default:
            if (ch < L' ') {
                result += L"\\u00";
                result += hex[ch >> 4];
                result += hex[ch & 15];
            } else {
                result += ch;
            }
        }
    }
    if (json) result += L'"';
    return result;
}

Text row(std::initializer_list<std::pair<const wchar_t*, View>> fields, bool json) {
    Text line(json ? L"{" : L"");
    bool first = true;
    for (const auto& [key, value] : fields) {
        if (!first) line += json ? L"," : L"\t";
        first = false;
        if (json) line += escaped(key, true) + L":";
        line += escaped(value, json);
    }
    if (json) line += L"}";
    return line;
}

Text entry_row(const Entry& entry, bool json) {
    Text pids;
    for (const DWORD pid : entry.matching_processes) {
        if (!pids.empty()) pids += L",";
        pids += number(pid);
    }
    auto line = row({{L"id", id_text(entry.id)}, {L"name", entry.title}, {L"source", source_name(entry.id.source)},
        {L"trigger", entry.trigger}, {L"state", entry.state}, {L"health", health_name(entry.target.health)},
        {L"target", entry.target.path}, {L"command", entry.command}}, json);
    if (json) {
        line.pop_back();
        return line + L",\"service_pid\":" + (entry.pid ? number(entry.pid) : L"null") +
            L",\"matching_pids\":[" + pids + L"]}";
    }
    return line + L"\t" + (entry.pid ? number(entry.pid) : L"") + L"\t" + pids;
}

void warnings(const std::vector<Text>& values) {
    for (const auto& value : values) err(L"warning: " + value + L"\n");
}

[[noreturn]] void usage();

Text program_row(const Program& program, bool json) {
    auto line = row({{L"id", program_id(program)}, {L"name", program.name}, {L"publisher", program.publisher},
        {L"version", program.version}, {L"install_date", program.install_date}, {L"scope", program_scope(program.scope)},
        {L"location", program.location}, {L"registry_path", program_registry_path(program)},
        {L"uninstall_command", program.uninstall}}, json);
    const auto bytes = program.estimated_bytes ? std::to_wstring(*program.estimated_bytes) : Text{};
    if (!json) return line + L"\t" + bytes + (program.msi ? L"\tmsi" : L"\tregistry") +
        (program.removable ? L"\tyes" : L"\tno");
    line.pop_back();
    return line + L",\"estimated_bytes\":" + (bytes.empty() ? L"null" : bytes) +
        (program.msi ? L",\"kind\":\"msi\"" : L",\"kind\":\"registry\"") +
        (program.removable ? L",\"removable\":true}" : L",\"removable\":false}");
}

int force_result(const ProgramForceResult& result, bool json) {
    if (json)
        out(L"{\"backup_id\":\"\",\"changed\":" + std::to_wstring(result.changed) +
            L",\"error_count\":" + std::to_wstring(result.errors.size()) + L"}\n");
    else
        out(L"\t" + std::to_wstring(result.changed) + L"\n");
    warnings(result.errors);
    return result.errors.empty() ? 0 : 3;
}

int force_program_command(int argc, wchar_t** argv) {
    if (argc < 4) usage();
    bool json = false, all = false, apply = false;
    std::vector<Text> files, registry;
    for (int i = 4; i < argc; ++i) {
        const View option = argv[i];
        if (option == L"--json" && !json) json = true;
        else if (option == L"--all" && !all) all = true;
        else if (option == L"--yes" && !apply) apply = true;
        else if (option == L"--file" && i + 1 < argc) files.emplace_back(argv[++i]);
        else if (option == L"--registry" && i + 1 < argc) registry.emplace_back(argv[++i]);
        else usage();
    }
    const bool targeted = !files.empty() || !registry.empty();
    if ((apply && !all && !targeted) || (!apply && (all || targeted)) || (all && targeted)) usage();
    const auto plan = plan_program_removal(inspect_program(argv[3]));
    if (apply) {
        if (all) return force_result(force_remove_program(plan, all_program_targets(plan)), json);
        ProgramForceSelection selection;
        auto select = [](const auto& paths, const auto& entries, const auto& eligible, auto& selection) {
            for (const auto& path : paths) {
                const auto match = std::ranges::find_if(entries, [&](const auto& entry) { return equal(entry.path, path); });
                const auto index = static_cast<size_t>(match - entries.begin());
                if (index >= eligible.size() || !eligible[index])
                    fail(L"This scan path is unavailable for removal: " + path, ERROR_INVALID_PARAMETER);
                selection.push_back(index);
            }
        };
        select(files, plan.scan.files, plan.can_remove_file, selection.files);
        select(registry, plan.scan.registry, plan.can_remove_registry, selection.registry);
        return force_result(force_remove_program(plan, selection), json);
    }

    if (json) out(L"{\"id\":" + escaped(plan.scan.id, true) + L",\"restriction\":" +
                  escaped(plan.restriction, true) + L",\"entries\":[\n");
    else out(L"kind\tpath\tsource\teligible\n");
    bool first = true;
    auto emit = [&](View kind, const auto& entries, const auto& eligible) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (json && !first) out(L",\n");
            const auto& item = entries[i];
            auto line = row({{L"kind", kind}, {L"path", item.path}, {L"source", item.source}}, json);
            if (json) {
                line.pop_back();
                line += eligible[i] ? L",\"eligible\":true}" : L",\"eligible\":false}";
            } else {
                line += eligible[i] ? L"\tyes\n" : L"\tno\n";
            }
            out(line);
            first = false;
        }
    };
    emit(L"file", plan.scan.files, plan.can_remove_file);
    emit(L"registry", plan.scan.registry, plan.can_remove_registry);
    if (json) out(L"\n]}\n");
    if (!plan.restriction.empty()) err(L"note: " + plan.restriction + L"\n");
    warnings(plan.scan.warnings);
    return plan.scan.warnings.empty() ? 0 : 3;
}

template<class Scan, class Clean, class Path, class Render>
int cleanup_command(int argc, wchar_t** argv, View path_option, View heading,
                    Scan scan_entries, Clean clean, Path path_of, Render render) {
    if (argc < 3) usage();
    const View command = argv[2];
    const bool json = argc > 3 && View(argv[argc - 1]) == L"--json";
    const int end = argc - (json ? 1 : 0);
    if (command == L"scan" && end == 3) {
        const auto scan = scan_entries({});
        if (json) out(L"[\n");
        else out(heading);
        write_rows(scan.entries, json, render);
        warnings(scan.warnings);
        return scan.warnings.empty() ? 0 : 3;
    }
    if (command == L"clean" && end >= 6 && View(argv[end - 1]) == L"--yes" && (end - 4) % 2 == 0) {
        for (int i = 3; i < end - 1; i += 2)
            if (View(argv[i]) != path_option) usage();
        const auto scan = scan_entries({});
        auto selected = decltype(scan.entries){};
        for (int i = 4; i < end - 1; i += 2) {
            const View path = argv[i];
            const auto match = std::ranges::find_if(scan.entries, [&](const auto& entry) {
                return equal(path_of(entry), path);
            });
            if (match == scan.entries.end()) fail(L"Path is not a current cleanup candidate: " + Text(path), ERROR_NOT_FOUND);
            if (std::ranges::none_of(selected, [&](const auto& entry) { return equal(path_of(entry), path); }))
                selected.push_back(*match);
        }
        const auto result = clean(selected);
        if (json)
            out(L"{\"backup\":" + escaped(result.backup.wstring(), true) + L",\"changed\":" + std::to_wstring(result.changed) +
                L",\"error_count\":" + std::to_wstring(result.errors.size()) + L"}\n");
        else out(escaped(result.backup.wstring(), false) + L"\t" + std::to_wstring(result.changed) + L"\n");
        warnings(scan.warnings);
        warnings(result.errors);
        return result.errors.empty() && scan.warnings.empty() ? 0 : 3;
    }
    usage();
}

int registry_cleanup_command(RegistryCleanupKind kind, int argc, wchar_t** argv) {
    const bool app_paths = kind == RegistryCleanupKind::app_paths;
    if (argc >= 3 && View(argv[2]) == L"history") {
        const bool json = argc == 4 && View(argv[3]) == L"--json";
        if (argc != 3 && !json) usage();
        const auto history = registry_cleanup_history(kind);
        out(json ? L"[\n" : app_paths ? L"id\tstatus\tscope\tdate_utc\tregistration\texecutable\tregistry_path\tregistered_value\n" :
                                       L"id\tstatus\tscope\tdate_utc\textensions\texecutable\tregistry_path\tcommand\n");
        bool first = true;
        for (const auto& change : history.entries) {
            if (json && !first) out(L",\n");
            const auto& entry = change.entry;
            out(row({{L"id", change.id}, {L"status", registry_cleanup_state_name(change.state)},
                {L"scope", program_scope(entry.scope)}, {L"date_utc", format_timestamp(change.timestamp, false)},
                {app_paths ? L"registration" : L"extensions", app_paths ? entry.registration : entry.extensions},
                {L"executable", entry.executable}, {L"registry_path", entry.registry_path},
                {app_paths ? L"registered_value" : L"command", entry.command}}, json));
            if (!json) out(L"\n");
            first = false;
        }
        if (json) out(L"\n]\n");
        warnings(history.warnings);
        return history.warnings.empty() ? 0 : 3;
    }
    if (argc >= 3 && View(argv[2]) == L"restore") {
        const bool json = argc == 5 && View(argv[4]) == L"--json";
        if (argc != 4 && !json) usage();
        restore_registry_entry(kind, argv[3]);
        out(row({{L"id", argv[3]}, {L"status", L"restored"}}, json) + L"\n");
        return 0;
    }
    return cleanup_command(argc, argv, L"--registry",
        app_paths ? L"registration\tscope\texecutable\tregistry_path\tregistered_value\tevidence\n" :
                    L"extensions\texecutable\tregistry_path\n",
        app_paths ? scan_broken_app_paths : scan_broken_associations,
        [kind](std::span<const RegistryCleanupEntry> entries) { return clean_registry_entries(kind, entries); },
        [](const RegistryCleanupEntry& entry) -> View {
            return entry.registry_path;
        }, [app_paths](const RegistryCleanupEntry& entry, bool json) {
            if (app_paths) {
                return row({{L"registration", entry.registration}, {L"scope", program_scope(entry.scope)},
                    {L"executable", entry.executable}, {L"registry_path", entry.registry_path},
                    {L"registered_value", entry.command}, {L"evidence", L"default-value-missing-local-executable"}}, json);
            }
            auto line = row({{L"extensions", entry.extensions}, {L"executable", entry.executable},
                             {L"registry_path", entry.registry_path}}, json);
            if (!json) return line;
            line.pop_back();
            line += L"," + row({{L"prog_id", entry.registration}, {L"scope", program_scope(entry.scope)},
                                {L"command", entry.command}}, true).substr(1);
            line.pop_back();
            line += L",\"evidence\":[";
            bool first = true;
            for (const auto& reference : entry.references) {
                if (!first) line += L",";
                line += row({{L"source", association_source_name(reference.source)},
                             {L"extension", reference.extension}, {L"scope", program_scope(reference.scope)}}, true);
                first = false;
            }
            return line + L"]}";
        });
}

int start_menu_command(int argc, wchar_t** argv) {
    return cleanup_command(argc, argv, L"--shortcut", L"scope\ttarget\tshortcut_path\n",
        scan_start_menu, clean_start_menu, [](const BrokenStartShortcut& entry) -> View {
            return entry.path.native();
        }, [](const BrokenStartShortcut& entry, bool json) {
            return row({{L"scope", entry.common ? L"all-users" : L"current-user"}, {L"target", entry.target},
                        {L"shortcut_path", entry.path.native()}}, json);
        });
}

int startup_audit_command(int argc, wchar_t** argv) {
    if (argc >= 3 && View(argv[2]) == L"location") {
        const bool json = argc == 5 && View(argv[4]) == L"--json";
        if (argc != 4 && !json) usage();
        const auto id = parse_id(argv[3]);
        if (!json) out(L"id\tlocation\n");
        out(row({{L"id", id_text(id)}, {L"location", startup_registration_location(id)}}, json) + L"\n");
        return 0;
    }
    if (argc >= 3 && View(argv[2]) == L"signatures") {
        bool json = false, attention = false;
        std::optional<Source> source;
        for (int i = 3; i < argc; ++i) {
            const View option = argv[i];
            if (option == L"--json" && !json) json = true;
            else if (option == L"--attention" && !attention) attention = true;
            else if (option == L"--source" && !source && i + 1 < argc) source = parse_source(argv[++i]);
            else usage();
        }
        const auto inventory = scan(source);
        const auto scanned = audit_startup_files(inventory.entries);
        out(json ? L"[\n" : L"path\tsignature\tsignature_type\tsigner\tverification_code\terror\tregistrations\n");
        bool first = true, incomplete = !inventory.warnings.empty();
        for (const auto& item : scanned) {
            const auto& file = item.file;
            if (attention && file.status == SignatureStatus::trusted) continue;
            if (json && !first) out(L",\n");
            auto line = row({{L"path", file.path}, {L"signature", signature_status_name(file.status)},
                {L"signature_type", file.signature_type}, {L"signer", file.signer},
                {L"verification_code", file.verification_code ? number(static_cast<DWORD>(file.verification_code)) : Text{}},
                {L"error", item.error}}, json);
            if (json) {
                line.pop_back();
                line += L",\"registrations\":[";
            }
            else line += L"\t";
            bool first_registration = true;
            for (const auto& id : item.registrations) {
                if (!first_registration) line += json ? L"," : L" / ";
                line += escaped(id, json);
                first_registration = false;
            }
            out(line + (json ? L"]}" : L"\n"));
            incomplete |= file.status == SignatureStatus::unavailable;
            first = false;
        }
        if (json) out(L"\n]\n");
        warnings(inventory.warnings);
        return incomplete ? 3 : 0;
    }
    const bool json = argc == 5 && View(argv[4]) == L"--json";
    if (argc != 4 && !json) usage();
    const View command = argv[2];
    if (command != L"capture" && command != L"compare") usage();
    const fs::path path(argv[3]);
    if (command == L"capture") {
        const auto snapshot = capture_startup();
        save_startup_baseline(snapshot, path);
        if (!json) out(L"path\tcaptured_utc\tentry_count\twarning_count\n");
        out(row({{L"path", path.native()}, {L"captured_utc", format_timestamp(snapshot.captured, false)},
            {L"entry_count", std::to_wstring(snapshot.entries.size())},
            {L"warning_count", std::to_wstring(snapshot.warnings.size())}}, json) + L"\n");
        warnings(snapshot.warnings);
        return snapshot.warnings.empty() ? 0 : 3;
    }
    const auto baseline = load_startup_baseline(path);
    const auto current = capture_startup();
    const auto changes = compare_startup(baseline, current);
    if (json) out(L"{\"baseline_utc\":" + escaped(format_timestamp(baseline.captured, false), true) +
                  L",\"current_utc\":" + escaped(format_timestamp(current.captured, false), true) + L",\"changes\":[\n");
    else out(L"change\tid\tname\tprevious_name\tcurrent_name\tprevious_command\tcurrent_command\tprevious_trigger\tcurrent_trigger\tprevious_state\tcurrent_state\tprevious_target\tcurrent_target\tprevious_health\tcurrent_health\n");
    const Entry empty{};
    bool first = true;
    for (const auto& change : changes) {
        const auto& before = change.before ? *change.before : empty;
        const auto& after = change.after ? *change.after : empty;
        const auto& visible = change.after ? after : before;
        if (json && !first) out(L",\n");
        out(row({{L"change", startup_difference_kind(change.kind)}, {L"id", id_text(visible.id)}, {L"name", visible.title},
            {L"previous_name", before.title}, {L"current_name", after.title},
            {L"previous_command", before.command}, {L"current_command", after.command},
            {L"previous_trigger", before.trigger}, {L"current_trigger", after.trigger},
            {L"previous_state", before.state}, {L"current_state", after.state},
            {L"previous_target", before.target.path}, {L"current_target", after.target.path},
            {L"previous_health", change.before ? health_name(before.target.health) : Text{}},
            {L"current_health", change.after ? health_name(after.target.health) : Text{}}}, json));
        if (!json) out(L"\n");
        first = false;
    }
    if (json) out(L"\n]}\n");
    warnings(baseline.warnings);
    warnings(current.warnings);
    return baseline.warnings.empty() && current.warnings.empty() ? 0 : 3;
}

int file_audit_command(int argc, wchar_t** argv) {
    if (argc < 3) usage();
    bool json = false, hash = false;
    for (int i = 3; i < argc; ++i) {
        const View option = argv[i];
        if (option == L"--json" && !json) json = true;
        else if (option == L"--sha256" && !hash) hash = true;
        else usage();
    }
    const auto report = audit_file(argv[2], hash);
    if (!json) out(L"path\tsignature\tsignature_type\tsigner\tverification_code\tbytes\tmodified_utc\tsha256\tfile_version\tproduct\tregistered_company\n");
    out(row({{L"path", report.path}, {L"signature", signature_status_name(report.status)},
        {L"signature_type", report.signature_type}, {L"signer", report.signer},
        {L"verification_code", number(static_cast<DWORD>(report.verification_code))},
        {L"bytes", std::to_wstring(report.bytes)}, {L"modified_utc", format_timestamp(report.last_write, false)},
        {L"sha256", report.sha256}, {L"file_version", report.file_version}, {L"product", report.product},
        {L"registered_company", report.registered_company}}, json) + L"\n");
    return 0;
}

int task_cleanup_command(int argc, wchar_t** argv) {
    if (argc < 3) usage();
    const View command = argv[2];
    if (command == L"disable" || command == L"restore") {
        const bool json = argc == 6 && View(argv[5]) == L"--json";
        if ((argc != 5 && !json) || View(argv[4]) != L"--yes") usage();
        Text token;
        if (command == L"disable") {
            const auto id = parse_id(L"task:" + Text(argv[3]));
            token = disable_broken_task(inspect_task_cleanup(id));
        } else {
            token = argv[3];
            restore_broken_task(token);
        }
        out(row({{L"id", token}, {L"status", command == L"disable" ? L"disabled" : L"restored"}}, json) + L"\n");
        return 0;
    }
    if (command != L"scan" && command != L"history") usage();
    bool json = false, missing = false;
    for (int i = 3; i < argc; ++i) {
        const View option = argv[i];
        if (option == L"--json" && !json) json = true;
        else if (command == L"scan" && option == L"--missing" && !missing) missing = true;
        else usage();
    }
    std::vector<Text> notes;
    bool first = true;
    const auto emit = [&](const Text& line) {
        if (json && !first) out(L",\n");
        out(line);
        if (!json) out(L"\n");
        first = false;
    };
    if (command == L"scan") {
        const auto scan = scan_task_cleanup();
        out(json ? L"[\n" : L"name\ttask\ttrigger\tcommand\ttarget\thealth\tevidence\tcan_disable\n");
        for (const auto& entry : scan.entries) {
            if (missing && entry.health != Health::missing) continue;
            emit(row({{L"name", entry.name}, {L"task", entry.path}, {L"trigger", entry.trigger},
                {L"command", entry.command}, {L"target", entry.target}, {L"health", health_name(entry.health)},
                {L"evidence", entry.evidence}, {L"can_disable", entry.snapshot.fields.empty() ? L"no" : L"yes"}}, json));
        }
        notes = scan.warnings;
    } else {
        const auto entries = task_cleanup_history(notes);
        out(json ? L"[\n" : L"id\tstatus\ttask\tdate_utc\n");
        for (const auto& entry : entries) {
            emit(row({{L"id", entry.token}, {L"status", entry.restored ? View(L"restored") : review_name(entry.review)},
                {L"task", entry.id.name}, {L"date_utc", format_timestamp(entry.timestamp, false)}}, json));
        }
    }
    if (json) out(L"\n]\n");
    warnings(notes);
    return notes.empty() ? 0 : 3;
}

int shell_extensions_command(int argc, wchar_t** argv) {
    if (argc < 3 || View(argv[2]) != L"scan") usage();
    bool json = false, missing = false;
    for (int i = 3; i < argc; ++i) {
        const View option = argv[i];
        if (option == L"--json" && !json) json = true;
        else if (option == L"--missing" && !missing) missing = true;
        else usage();
    }
    const auto scan = scan_shell_extensions();
    out(json ? L"[\n" : L"state\tscope\tfile_class\thandler\tclsid\tdll\thandler_key\tserver_key\tserver_value\n");
    bool first = true;
    for (const auto& item : scan.entries) {
        if (missing && item.state != ShellExtensionState::missing_dll &&
            item.state != ShellExtensionState::no_native_server) continue;
        if (json && !first) out(L",\n");
        out(row({{L"state", shell_extension_state(item.state)}, {L"scope", program_scope(item.scope)},
                 {L"file_class", item.file_class}, {L"handler", item.handler}, {L"clsid", item.clsid}, {L"dll", item.dll},
                 {L"handler_key", item.registry_path}, {L"server_key", item.server_registry_path},
                 {L"server_value", item.server_value}}, json));
        if (!json) out(L"\n");
        first = false;
    }
    if (json) out(L"\n]\n");
    warnings(scan.warnings);
    return scan.warnings.empty() ? 0 : 3;
}

Text service_details_row(const Entry& entry, bool json) {
    const auto& data = entry.service_details.value();
    auto line = row({{L"id", id_text(entry.id)}, {L"display_name", entry.title}, {L"start_type", entry.trigger},
        {L"state", entry.state}, {L"impact", service_impact_name(data.advice.impact)}, {L"note", data.advice.note},
        {L"basis", service_advice_basis(data.advice)}, {L"source_url", data.advice.source},
        {L"registered_description", data.description}}, json);
    const auto dependents = data.active_dependents ? number(*data.active_dependents) : Text{};
    if (!json) return line + L"\t" + (data.accepts_stop ? L"yes" : L"no") + L"\t" + dependents +
        L"\t" + (data.dependent_count_complete ? L"yes" : L"no");
    line.pop_back();
    line += data.accepts_stop ? L",\"accepts_stop\":true" : L",\"accepts_stop\":false";
    line += L",\"active_dependents\":" + (dependents.empty() ? L"null" : dependents);
    line += data.dependent_count_complete ? L",\"dependent_count_complete\":true}" : L",\"dependent_count_complete\":false}";
    return line;
}

int services_command(int argc, wchar_t** argv) {
    if (argc < 3) usage();
    const View command = argv[2];
    if (command == L"dependencies") {
        const bool json = argc == 5 && View(argv[4]) == L"--json";
        if (argc != 4 && !json) usage();
        const View name = argv[3];
        const auto id = parse_id(name.starts_with(L"service:") ? Text(name) : L"service:" + Text(name));
        const auto links = inspect_service_links(id);
        out(json ? L"[\n" : L"relationship\tname\tdisplay_name\tstate\n");
        write_rows(links.entries, json, [](const auto& link, bool asJson) {
            return row({{L"relationship", service_link_kind(link.kind)}, {L"name", link.name},
                {L"display_name", link.display_name}, {L"state", link.state}}, asJson);
        });
        warnings(links.warnings);
        return links.warnings.empty() ? 0 : 3;
    }
    if (command == L"inspect") {
        const bool json = argc == 5 && View(argv[4]) == L"--json";
        if (argc != 4 && !json) usage();
        const View name = argv[3];
        const auto id = parse_id(name.starts_with(L"service:") ? Text(name) : L"service:" + Text(name));
        const auto service = inspect_service_details(id);
        out(service_details_row(service, json) + L"\n");
        return 0;
    }
    if (command != L"list") usage();
    bool json = false, automatic = false;
    for (int i = 3; i < argc; ++i) {
        const View option = argv[i];
        if (option == L"--json" && !json) json = true;
        else if (option == L"--automatic" && !automatic) automatic = true;
        else usage();
    }
    const auto result = scan_service_inventory(!automatic);
    out(json ? L"[\n" : L"id\tdisplay_name\tstart_type\tstate\timpact\tnote\tbasis\tsource_url\tregistered_description"
                         L"\taccepts_stop\tactive_dependents\tdependent_count_complete\n");
    write_rows(result.entries, json, service_details_row);
    warnings(result.warnings);
    return result.warnings.empty() ? 0 : 3;
}

int storage_command(int argc, wchar_t** argv) {
    return cleanup_command(argc, argv, L"--item", L"id\tcategory\tname\tlocation\tbytes\tdate_utc\n",
        scan_storage, clean_storage, [](const StorageItem& entry) -> View { return entry.id; },
        [](const StorageItem& entry, bool json) {
            const auto bytes = entry.bytes ? std::to_wstring(*entry.bytes) : Text{};
            const auto date = entry.date ? format_timestamp(entry.date, false) : Text{};
            auto line = row({{L"id", entry.id}, {L"category", storage_kind_name(entry.kind)}, {L"name", entry.name},
                            {L"location", entry.location}}, json);
            if (!json) return line + L"\t" + bytes + L"\t" + date;
            line.pop_back();
            return line + L",\"bytes\":" + (bytes.empty() ? L"null" : bytes) +
                   L",\"date_utc\":" + (date.empty() ? L"null" : escaped(date, true)) + L"}";
        });
}

int programs_command(int argc, wchar_t** argv) {
    if (argc < 3) usage();
    const View command = argv[2];
    if (command == L"force-remove") return force_program_command(argc, argv);
    if (command == L"list" && (argc == 3 || (argc == 4 && View(argv[3]) == L"--json"))) {
        const bool json = argc == 4;
        const auto result = list_programs();
        out(json ? L"[\n" : L"id\tname\tpublisher\tversion\tinstall_date\tscope\tlocation\tregistry_path\t"
                           L"uninstall_command\testimated_bytes\tkind\tremovable\n");
        write_rows(result.entries, json, program_row);
        warnings(result.warnings);
        return result.warnings.empty() ? 0 : 3;
    }
    if (command == L"scan-all" && (argc == 3 || (argc == 4 && View(argv[3]) == L"--json"))) {
        const bool json = argc == 4;
        const auto result = list_programs();
        out(json ? L"[\n" : L"id\tname\tbytes\tfile_count\tregistry_count\twarning_count\tstatus\n");
        bool first = true, incomplete = !result.warnings.empty();
        scan_programs(result.entries, [&](ProgramScanSummary scan) {
            const bool failed = !scan.error.empty();
            const auto status = failed ? L"error" : scan.warnings.empty() ? L"ok" : L"partial";
            if (json && !first) out(L",\n");
            const auto bytes = failed ? Text{} : std::to_wstring(scan.bytes);
            const auto files = failed ? Text{} : std::to_wstring(scan.files);
            const auto registry = failed ? Text{} : std::to_wstring(scan.registry);
            if (json) {
                out(L"{\"id\":" + escaped(scan.id, true) + L",\"name\":" + escaped(scan.name, true) +
                    L",\"bytes\":" + (failed ? L"null" : bytes) + L",\"file_count\":" + (failed ? L"null" : files) +
                    L",\"registry_count\":" + (failed ? L"null" : registry) +
                    L",\"warning_count\":" + std::to_wstring(scan.warnings.size()) + L",\"status\":" + escaped(status, true) + L"}");
            } else {
                out(row({{L"id", scan.id}, {L"name", scan.name}, {L"bytes", bytes}, {L"file_count", files},
                    {L"registry_count", registry}, {L"warning_count", std::to_wstring(scan.warnings.size())},
                    {L"status", status}}, false) + L"\n");
            }
            if (failed) scan.warnings.push_back(std::move(scan.error));
            for (auto& warning : scan.warnings) warning = scan.id + L": " + warning;
            warnings(scan.warnings);
            incomplete |= !scan.warnings.empty();
            first = false;
        });
        if (json) out(L"\n]\n");
        warnings(result.warnings);
        return incomplete ? 3 : 0;
    }
    if ((command == L"inspect" || command == L"scan") && argc >= 4) {
        bool json = false, detailed = false;
        for (int i = 4; i < argc; ++i) {
            const View flag = argv[i];
            if (flag == L"--json" && !json) json = true;
            else if (flag == L"--detailed" && command == L"scan" && !detailed) detailed = true;
            else usage();
        }
        const auto program = inspect_program(argv[3]);
        if (command == L"inspect") {
            out(program_row(program, json) + L"\n");
            return 0;
        }
        const auto scan = detailed ? scan_program_detailed(program) : scan_program(program);
        if (json) {
            out(L"{\"id\":" + escaped(scan.id, true) + L",\"name\":" + escaped(scan.name, true) +
                L",\"bytes\":" + std::to_wstring(scan.bytes) + L",\"file_count\":" + std::to_wstring(scan.file_count) +
                L",\"registry_count\":" + std::to_wstring(scan.registry.size()) + L",\"registry\":[\n");
        } else {
            out(L"kind\tpath\tbytes\tsource\n");
            out(row({{L"kind", L"summary"}, {L"path", scan.id}, {L"bytes", std::to_wstring(scan.bytes)},
                     {L"source", L""}}, false) + L"\n");
        }
        bool first = true;
        for (const auto& key : scan.registry) {
            if (json && !first) out(L",\n");
            if (json) out(row({{L"path", key.path}, {L"source", key.source}}, true));
            else out(row({{L"kind", L"registry"}, {L"path", key.path}, {L"bytes", L""}, {L"source", key.source}}, false) + L"\n");
            first = false;
        }
        if (json) out(L"\n],\"files\":[\n");
        first = true;
        for (const auto& file : scan.files) {
            if (json) {
                if (!first) out(L",\n");
                auto line = row({{L"path", file.path}, {L"source", file.source}}, true);
                line.pop_back();
                out(line + L",\"bytes\":" + std::to_wstring(file.bytes) + L"}");
            } else {
                out(row({{L"kind", L"file"}, {L"path", file.path}, {L"bytes", std::to_wstring(file.bytes)},
                         {L"source", file.source}}, false) + L"\n");
            }
            first = false;
        }
        if (json) out(L"\n]}\n");
        warnings(scan.warnings);
        return scan.warnings.empty() ? 0 : 3;
    }
    if (command == L"install" && (argc == 6 || argc == 7) && View(argv[4]) == L"--interactive" &&
        View(argv[5]) == L"--trace" && (argc == 6 || View(argv[6]) == L"--json")) {
        const fs::path file(argv[3]);
        const auto trace = trace_installation(file);
        const auto programs = std::to_wstring(trace.programs), files = std::to_wstring(trace.files), keys = std::to_wstring(trace.registry);
        if (argc == 7) out(L"{\"programs\":" + programs + L",\"files\":" + files + L",\"registry_keys\":" + keys +
            L",\"event_log\":" + escaped(trace.event_log.wstring(), true) +
            (trace.finished_early ? L",\"finished_early\":true}\n" : L",\"finished_early\":false}\n"));
        else out(L"programs\tfiles\tregistry_keys\n" + programs + L"\t" + files + L"\t" + keys + L"\n");
        if (argc != 7 && !trace.event_log.empty()) err(L"Event log: " + trace.event_log.wstring() + L"\n");
        warnings(trace.warnings);
        if (!trace.programs) err(L"note: no program registration could be linked to the trace.\n");
        return trace.programs && !trace.finished_early && trace.warnings.empty() ? 0 : 3;
    }
    if ((command == L"install" || command == L"uninstall") && argc == 5 && View(argv[4]) == L"--interactive") {
        if (command == L"install") install_program(nullptr, fs::path(argv[3]));
        else uninstall_program(nullptr, inspect_program(argv[3]));
        out(L"launched\n");
        return 0;
    }
    usage();
}

int leftovers_command(int argc,wchar_t** argv) {
    if (argc<3) usage();
    const View op=argv[2];
    if ((op==L"restore" || op==L"purge") && argc==5 && View(argv[4])==L"--yes") {
        if (op==L"purge") { purge_residue(argv[3]); out(L"purged\n"); return 0; }
        restore_residue(argv[3]);
        out(L"restored\n");
        return 0;
    }
    int i=3;
    Text name;
    if (op!=L"history" && i<argc && !View(argv[i]).starts_with(L"--")) name=argv[i++];
    if (op==L"isolate") {
        std::vector<Text> ids;
        while (i+1<argc && View(argv[i])==L"--id") {ids.emplace_back(argv[i+1]);i+=2;}
        if (ids.empty() || i!=argc-1 || View(argv[i])!=L"--yes") usage();
        for (auto& id:isolate_residues(name,ids)) out(id+L"\n");
        return 0;
    }
    const bool json=i==argc-1 && View(argv[i])==L"--json";
    if ((!json && i!=argc) || (op!=L"scan" && op!=L"history")) usage();
    const auto data=op==L"history"?residue_history():find_residues(name);
    out(json?L"[\n":L"id\tkind\tpath\tstatus\tfiles\tbytes\tevidence\n");
    bool first=true;
    for (auto& r:data.items) {
        if (json && !first) out(L",\n");
        first=false;
        out(row({{L"id",r.id},{L"kind",r.kind},{L"path",r.path},
            {L"status",op==L"history"?L"isolated":r.eligible?L"eligible":L"review"},
            {L"files",std::to_wstring(r.files)},{L"bytes",std::to_wstring(r.bytes)},{L"evidence",r.evidence}},json));
        if (!json) out(L"\n");
    }
    if (json) out(L"\n]\n");
    warnings(data.warnings);
    return data.warnings.empty()?0:3;
}

void help() {
    out(L"FW3 SystemInfo " FW3_SYSTEMINFO_VERSION L"\n");
    out(LR"(

Usage:
  fw3sysinfo list [--source SOURCE] [--service-group os|ms|other] [--missing] [--processes] [--json]
  fw3sysinfo inspect ID [--processes] [--json]
  fw3sysinfo edit ID --command COMMAND
  fw3sysinfo edit ID --target ABSOLUTE_PATH
  fw3sysinfo edit ID --enabled on|off
  fw3sysinfo edit SERVICE_ID --start automatic|delayed|manual|disabled
  fw3sysinfo stop ID
  fw3sysinfo delete ID --yes
  fw3sysinfo delete --backup BACKUP_ID --yes
  fw3sysinfo history [--stopped | --deleted] [--details] [--json]
  fw3sysinfo restore BACKUP_ID
  fw3sysinfo migrate-backups
  fw3sysinfo --help
  fw3sysinfo --version
  fw3sysinfo network scan [<IPv4|CIDR|first-last>] [--details]
  fw3sysinfo network results [<IPv4>] [--json]
  fw3sysinfo wifi scan|results|overlaps
  fw3sysinfo network range [<IPv4|CIDR|first-last>]
  fw3sysinfo network name <IPv4|MAC> <name>   (empty name clears it)
  fw3sysinfo network ports <IPv4> [common|<ports and ranges>]
  fw3sysinfo network detail <common|tcp:80,443;udp:53> <IPv4> [<IPv4> ...]

Windows service impact and details:
  fw3sysinfo services list [--automatic] [--json]
  fw3sysinfo services inspect NAME [--json]
  fw3sysinfo services dependencies NAME [--json]

Disk benchmark:
  fw3sysinfo benchmark disk [--folder PATH] [--size-mib 64|256|1024] [--json]

Installed desktop programs:
  fw3sysinfo programs list [--json]
  fw3sysinfo programs inspect PROGRAM_ID [--json]
  fw3sysinfo programs scan PROGRAM_ID [--detailed] [--json]
  fw3sysinfo programs scan-all [--json]
  fw3sysinfo hide ITEM_ID
  fw3sysinfo unhide ITEM_ID
  fw3sysinfo hidden [--json]
  fw3sysinfo programs install FILE --interactive [--trace [--json]]
  fw3sysinfo programs uninstall PROGRAM_ID --interactive
  fw3sysinfo programs force-remove PROGRAM_ID [--json]
  fw3sysinfo programs force-remove PROGRAM_ID --all --yes [--json]
  fw3sysinfo programs force-remove PROGRAM_ID [--file PATH] [--registry PATH] --yes [--json]

File association cleanup:
  fw3sysinfo associations scan [--json]
  fw3sysinfo associations clean --registry PATH [--registry PATH ...] --yes [--json]
  fw3sysinfo associations history [--json]
  fw3sysinfo associations restore BACKUP_ID [--json]

App Paths cleanup:
  fw3sysinfo app-paths scan [--json]
  fw3sysinfo app-paths clean --registry PATH [--registry PATH ...] --yes [--json]
  fw3sysinfo app-paths history [--json]
  fw3sysinfo app-paths restore BACKUP_ID [--json]
  fw3sysinfo shell-extensions scan [--missing] [--json]
  fw3sysinfo file-audit PATH [--sha256] [--json]
  fw3sysinfo startup-audit capture NEW_FILE [--json]
  fw3sysinfo startup-audit compare BASELINE_FILE [--json]
  fw3sysinfo startup-audit signatures [--source SOURCE] [--attention] [--json]
  fw3sysinfo startup-audit location ID [--json]
  fw3sysinfo task-cleanup scan [--missing] [--json]
  fw3sysinfo task-cleanup disable TASK_PATH --yes [--json]
  fw3sysinfo task-cleanup history [--json]
  fw3sysinfo task-cleanup restore BACKUP_ID --yes [--json]

Start menu shortcut cleanup:
  fw3sysinfo start-menu scan [--json]
  fw3sysinfo start-menu clean --shortcut PATH [--shortcut PATH ...] --yes [--json]

Storage cleanup:
  fw3sysinfo leftovers scan [NAME] [--json]
  fw3sysinfo leftovers isolate [NAME] --id ID [--id ID ...] --yes
  fw3sysinfo leftovers history [--json]
  fw3sysinfo leftovers restore BACKUP_ID --yes
  fw3sysinfo leftovers purge BACKUP_ID --yes
  fw3sysinfo storage scan [--json]
  fw3sysinfo storage clean --item ID [--item ID ...] --yes [--json]

Sources:
  run-user, run-once-user, run-machine, run-once-machine,
  run-machine32, run-once-machine32, startup-user, startup-common,
  service, task

Use the ID from list, for example "run-user:My App" or "task:\My Task".
--command changes Run/RunOnce or dedicated automatic service commands.
--target retargets a Startup shortcut or single-action task, keeping arguments.
--enabled toggles a boot/logon scheduled task.
--start changes a Windows service's startup type without changing its running state.
stop disables automatic startup and requests a stop for services and tasks.
Except for --help and leftovers scan, run commands from an administrator terminal. Delete requires a recoverable registration.
--backup deletes an item from the stopped list.
edit, stop and delete print the backup ID. restore prints it after restoration.
history --details includes UTC timestamps and checks the latest applied settings.
--processes matches live image paths. A match does not establish launch origin.
Without --json, queries return tab-separated records with escaped text.
Exit codes: 0 success, 1 operation failed, 2 usage, 3 partial results,
            4 restore conflict, 5 access/elevation required.
)");
}

[[noreturn]] void usage() { fail(L"Invalid arguments. Run fw3sysinfo --help.", ERROR_BAD_ARGUMENTS); }

bool toggle(bool& enabled) {
    if (enabled) usage();
    enabled = true;
    return true;
}

int benchmark_command(int argc, wchar_t** argv) {
    if (argc < 3 || View(argv[2]) != L"disk") usage();
    std::optional<fs::path> folder;
    std::optional<unsigned> size;
    bool json = false;
    for (int i = 3; i < argc; ++i) {
        const View option = argv[i];
        if (option == L"--json" && !json) json = true;
        else if (option == L"--folder" && !folder && i + 1 < argc) folder = fs::path(argv[++i]);
        else if (option == L"--size-mib" && !size && i + 1 < argc) {
            const View value = argv[++i];
            if (value != L"64" && value != L"256" && value != L"1024") usage();
            size = to_number(value);
        } else usage();
    }
    const auto result = benchmark_disk(folder ? *folder : default_benchmark_folder(), size.value_or(default_disk_benchmark_mib));
    if (json) out(L"{\"volume\":" + escaped(result.volume.native(), true) + L",\"profiles\":[\n");
    else out(L"volume\tprofile\tblock_bytes\tbytes_per_direction\tread_mb_s\twrite_mb_s\tread_iops\twrite_iops\n");
    constexpr const wchar_t* names[]{L"seq-1m", L"seq-4k", L"random-4k"};
    for (unsigned i = 0; i < result.transfers.size(); ++i) {
        const auto& t = result.transfers[i];
        wchar_t metrics[256]{};
        if (json) {
            swprintf_s(metrics, L"{\"profile\":\"%s\",\"block_bytes\":%u,\"bytes_per_direction\":%llu,"
                L"\"read_mb_s\":%.3f,\"write_mb_s\":%.3f,\"read_iops\":%.2f,\"write_iops\":%.2f}",
                names[i], static_cast<unsigned>(t.block_bytes), t.bytes,
                t.read_mb_s(), t.write_mb_s(), t.read_iops(), t.write_iops());
            if (i) out(L",\n");
        } else {
            out(escaped(result.volume.native(), false) + L"\t");
            swprintf_s(metrics, L"%s\t%u\t%llu\t%.3f\t%.3f\t%.2f\t%.2f\n", names[i],
                static_cast<unsigned>(t.block_bytes), t.bytes, t.read_mb_s(), t.write_mb_s(), t.read_iops(), t.write_iops());
        }
        out(metrics);
    }
    if (json) out(L"\n]}\n");
    return 0;
}

Text saved_ports_json(const std::optional<std::vector<unsigned short>>& ports) {
    if (!ports) return L"null";
    Text output = L"[";
    for (const auto port : *ports) {
        if (output.size() > 1) output += L',';
        output += number(port);
    }
    output += L']';
    return output;
}

int saved_network_results(int argc, wchar_t** argv) {
    bool json = false;
    std::optional<DWORD> selected;
    for (int i = 3; i < argc; ++i) {
        const View argument = argv[i];
        if (argument == L"--json" && !json) json = true;
        else if (!selected) selected = network::address(argument);
        else usage();
    }
    const auto profile = network::load_profile();
    const auto results = network::load_results();
    const auto timestamp = [](ULONGLONG time) { return time ? escaped(format_timestamp(time, false), true) : L"null"; };
    const auto discovered_at = format_timestamp(results.discovered_at, false);
    if (json) {
        out(L"{\"configured_range\":" + escaped(profile.range, true) +
            L",\"discovery_range\":" + escaped(results.range, true) +
            L",\"discovered_at\":" + timestamp(results.discovered_at) + L",\"devices\":[\n");
    } else {
        out(L"ip\tmac\tlocal\tname\tvendor\tdevice_type\tlink\thostname\ttcp_ports\tudp_ports\t"
            L"tcp_checked_at\tudp_checked_at\ttcp_scope\tudp_scope\tdiscovery_range\tdiscovered_at\n");
    }
    bool first = true;
    for (const auto& device : results.devices) {
        if (selected && device.address != *selected) continue;
        const auto ip = network::address_text(device.address);
        const auto name = profile.name(device);
        const auto type = network::kind_label(network::device_kind(device), false);
        const auto link = network::link_label(device.link, false);
        auto line = row({{L"ip", ip}, {L"mac", device.mac}, {L"local", device.local ? L"1" : L"0"}, {L"name", name},
                         {L"vendor", device.vendor}, {L"device_type", type}, {L"link", link}, {L"hostname", device.hostname}}, json);
        if (json) {
            line.pop_back();
            line += L",\"tcp_ports\":" + saved_ports_json(device.ports) + L",\"udp_ports\":" + saved_ports_json(device.udp_ports) +
                L",\"tcp_checked_at\":" + timestamp(device.tcp_checked_at) +
                L",\"udp_checked_at\":" + timestamp(device.udp_checked_at) +
                L",\"tcp_scope\":" + escaped(device.tcp_scope, true) + L",\"udp_scope\":" + escaped(device.udp_scope, true) + L"}";
            if (!first) out(L",\n");
        } else {
            line += L"\t" + (device.ports ? network::port_text(*device.ports) : L"") +
                L"\t" + (device.udp_ports ? network::port_text(*device.udp_ports) : L"") +
                L"\t" + format_timestamp(device.tcp_checked_at, false) + L"\t" + format_timestamp(device.udp_checked_at, false) +
                L"\t" + escaped(device.tcp_scope, false) + L"\t" + escaped(device.udp_scope, false) +
                L"\t" + escaped(results.range, false) + L"\t" + discovered_at + L"\n";
        }
        out(line);
        first = false;
    }
    if (json) out(first ? L"]}\n" : L"\n]}\n");
    return 0;
}

int network_command(int argc, wchar_t** argv) {
    if (argc < 3) usage();
    const View action = argv[2];
    if (action == L"results") return saved_network_results(argc, argv);
    if (action == L"range" && argc == 3) {
        const auto profile = network::load_profile();
        if (!profile.range.empty()) out(profile.range + L"\n");
    } else if (action == L"range" && argc == 4) {
        out(network::save_range(network::parse_range(argv[3])).range + L"\n");
    } else if (action == L"name" && argc == 5) {
        const View key = argv[3];
        if (key.find_first_of(L":-") == View::npos) {
            const auto ip = network::address(key);
            const auto results = network::load_results();
            const auto found = std::ranges::lower_bound(results.devices, ip, {}, &network::Device::address);
            if (found != results.devices.end() && found->address == ip && !found->mac.empty()) {
                (void)network::save_name(found->mac, argv[4], ip);
                return 0;
            }
        }
        (void)network::save_name(argv[3], argv[4]);
    } else if (action == L"scan") {
        bool details = false;
        std::optional<View> specified;
        for (int i = 3; i < argc; ++i) {
            const View argument = argv[i];
            if (argument == L"--details" && !details) details = true;
            else if (!argument.starts_with(L"--") && !specified) specified = argument;
            else usage();
        }
        const auto profile = network::load_profile();
        if (!specified && profile.range.empty()) usage();
        const auto range = network::parse_range(specified.value_or(profile.range));
        const auto results = network::save_discovery(range, network::discover(range));
        out(details ? L"ip\tmac\tlocal\tname\tvendor\tdevice_type\tlink\n" : L"ip\tmac\tlocal\tname\n");
        for (const auto& device : results.devices) {
            auto row = network::address_text(device.address) + L"\t" + device.mac + L"\t" +
                (device.local ? L"1" : L"0") + L"\t" + escaped(profile.name(device), false);
            if (details) {
                row += L"\t" + escaped(device.vendor, false) + L"\t";
                row += network::kind_label(network::device_kind(device), false);
                row += L'\t';
                row += network::link_label(device.link, false);
            }
            out(row + L"\n");
        }
    } else if (action == L"ports" && (argc == 4 || argc == 5)) {
        const auto ip = network::address(argv[3]);
        const auto discovery = network::load_results().discovered_at;
        const auto result = network::scan_detail(ip, {network::parse_ports(argc == 5 ? argv[4] : L"common"), {}});
        (void)network::save_details(discovery, std::span(&result, 1));
        out(L"ip\ttcp_port\n");
        const auto host = network::address_text(ip);
        for (const auto port : *result.tcp) out(host + L"\t" + number(port) + L"\n");
    } else if (action == L"detail" && argc >= 5) {
        const auto plan = network::detail_ports(argv[3]);
        std::vector<DWORD> targets;
        for (int i = 4; i < argc; ++i) targets.push_back(network::address(argv[i]));
        std::ranges::sort(targets);
        const auto duplicates = std::ranges::unique(targets);
        targets.erase(duplicates.begin(), duplicates.end());
        const auto discovery = network::load_results().discovered_at;
        std::vector<network::PortResult> scanned;
        scanned.reserve(targets.size());
        bool incomplete = false;
        for (const auto ip : targets) {
            try { scanned.push_back(network::scan_detail(ip, plan)); }
            catch (const Failure& error) {
                err(network::address_text(ip) + L"\t" + error.message + L"\n");
                incomplete = true;
            }
        }
        if (!scanned.empty()) (void)network::save_details(discovery, scanned);
        out(L"ip\tprotocol\tport\n");
        for (const auto& result : scanned) {
            const auto host = network::address_text(result.address);
            if (result.tcp) for (const auto port : *result.tcp) out(host + L"\ttcp\t" + number(port) + L"\n");
            if (result.udp) for (const auto port : *result.udp) out(host + L"\tudp\t" + number(port) + L"\n");
        }
        return incomplete ? 3 : 0;
    } else usage();
    return 0;
}

int run(int argc, wchar_t** argv) {
    if (argc == 1 || (argc == 2 && View(argv[1]) == L"--help")) {
        help();
        return 0;
    }
    const View command = argv[1];
    if (command == L"wifi") {
        if (argc==3 && View(argv[2])==L"overlaps") {
            const auto data=wifi::load();
            out(L"ssid_a\tbssid_a\tchannel_a\tssid_b\tbssid_b\tchannel_b\tlow_mhz\thigh_mhz\tshared_mhz\testimated\n");
            for (size_t i=0;i<data.items.size();++i) {
                const auto& a=data.items[i].radio;
                for (size_t j=i+1;j<data.items.size();++j) {
                    const auto& b=data.items[j].radio;
                    if (const auto band=wifi::shared(a,b))
                        out(Text(a.ssid)+L"\t"+a.mac+L"\t"+std::to_wstring(a.channel())+L"\t"+b.ssid+
                            L"\t"+b.mac+L"\t"+std::to_wstring(b.channel())+L"\t"+std::to_wstring(band.low)+
                            L"\t"+std::to_wstring(band.high)+L"\t"+std::to_wstring(band.width())+
                            (a.width && b.width ? L"\t0\n" : L"\t1\n"));
                }
            }
            return 0;
        }
        if (argc!=3 || (View(argv[2])!=L"scan" && View(argv[2])!=L"results")) fail(L"wifi scan | results | overlaps");
        auto data=View(argv[2])==L"scan" ? wifi::scan() : wifi::load();
        out(L"utc\tssid\tbssid\tconnected\tprimary_mhz\tcenter_mhz\tchannel\twidth_mhz\trssi_dbm\tquality_pct\toverlaps\tvendor\tphy_id\tbeacon_tu\tdetails\n");
        for (auto& item:data.items) {
            auto& r=item.radio;
            Text line=format_timestamp(data.time,false)+L"\t"+r.ssid+L"\t"+r.mac;
            for (int n:{r.connected,r.mhz,r.center,r.channel(),r.width,r.rssi,r.quality,item.overlaps})
                line+=L"\t"+std::to_wstring(n);
            out(line+L"\t"+item.vendor+L"\t"+std::to_wstring(r.phy)+L"\t"+std::to_wstring(r.beacon)+L"\t"+item.details()+L"\n");
        }
        return 0;
    }
    if (command == L"network") return network_command(argc, argv);
    if (command == L"benchmark") return benchmark_command(argc, argv);
    if (command == L"migrate-backups" && argc == 2) {
        migrate_system_backups();
        return 0;
    }
    if (command == L"--version" && argc == 2) {
        out(FW3_SYSTEMINFO_VERSION L"\n");
        return 0;
    }
    if (command == L"programs") return programs_command(argc, argv);
    if (command == L"services") return services_command(argc, argv);
    if (command == L"associations") return registry_cleanup_command(RegistryCleanupKind::file_association, argc, argv);
    if (command == L"app-paths") return registry_cleanup_command(RegistryCleanupKind::app_paths, argc, argv);
    if (command == L"shell-extensions") return shell_extensions_command(argc, argv);
    if (command == L"leftovers") return leftovers_command(argc,argv);
    if (command == L"task-cleanup") return task_cleanup_command(argc, argv);
    if (command == L"file-audit") return file_audit_command(argc, argv);
    if (command == L"startup-audit") return startup_audit_command(argc, argv);
    if (command == L"start-menu") return start_menu_command(argc, argv);
    if (command == L"storage") return storage_command(argc, argv);
    if (command == L"hide" && argc == 3) {
        const View id = argv[2];
        if (is_program_id(id)) {
            const auto program = inspect_program(id);
            (void)set_item_hidden(program_id(program), program.name, true);
        } else {
            const auto entry = inspect(parse_id(id));
            (void)set_item_hidden(id_text(entry.id), entry.title, true);
        }
        return 0;
    }
    if (command == L"unhide" && argc == 3) {
        (void)set_item_hidden(argv[2], {}, false);
        return 0;
    }
    if (command == L"hidden" && (argc == 2 || (argc == 3 && View(argv[2]) == L"--json"))) {
        const bool json = argc == 3;
        const auto items = hidden_items();
        out(json ? L"[\n" : L"id\tname\thidden_at\n");
        write_rows(items, json, [](const auto& item, bool asJson) {
            return row({{L"id", item.id}, {L"name", item.name}, {L"hidden_at", format_timestamp(item.timestamp, false)}}, asJson);
        });
        return 0;
    }
    if (command == L"list") {
        bool json = false, missing = false, processes = false;
        std::optional<Source> source;
        std::optional<ServiceGroup> group;
        for (int index = 2; index < argc; ++index) {
            const View arg = argv[index];
            if (arg == L"--json") toggle(json);
            else if (arg == L"--missing") toggle(missing);
            else if (arg == L"--processes") toggle(processes);
            else if (arg == L"--source" && !source && index + 1 < argc)
                source = parse_source(argv[++index]);
            else if (arg == L"--service-group" && !group && index + 1 < argc) {
                const View value = argv[++index];
                if (value == L"os") group = ServiceGroup::os;
                else if (value == L"ms") group = ServiceGroup::microsoft;
                else if (value == L"other") group = ServiceGroup::other;
                else usage();
            }
            else usage();
        }
        if (group) {
            if (source && *source != Source::service) usage();
            source = Source::service;
        }
        const auto result = scan(source, processes);
        if (json) out(L"[\n");
        else out(L"id\tname\tsource\ttrigger\tstate\thealth\ttarget\tcommand\tservice_pid\tmatching_pids\n");
        bool first = true;
        for (const auto& entry : result.entries) {
            if (missing && entry.target.health != Health::missing) continue;
            if (group && entry.service_group != *group) continue;
            if (json && !first) out(L",\n");
            out(entry_row(entry, json));
            if (!json) out(L"\n");
            first = false;
        }
        if (json) out(first ? L"]\n" : L"\n]\n");
        warnings(result.warnings);
        return result.warnings.empty() ? 0 : 3;
    }
    if (command == L"inspect" && argc >= 3) {
        bool json = false, processes = false;
        for (int i = 3; i < argc; ++i) {
            const View arg = argv[i];
            if (arg == L"--json") toggle(json);
            else if (arg == L"--processes") toggle(processes);
            else usage();
        }
        const auto entry = inspect(parse_id(argv[2]), processes);
        out(entry_row(entry, json) + L"\n");
        return 0;
    }
    if (command == L"edit" && argc == 5) {
        const auto id = parse_id(argv[2]);
        const View option = argv[3];
        if (option == L"--command") out(edit(id, Edit::command, argv[4]) + L"\n");
        else if (option == L"--target") out(edit(id, Edit::target, argv[4]) + L"\n");
        else if (option == L"--enabled") out(edit(id, Edit::enabled, argv[4]) + L"\n");
        else if (option == L"--start" && id.source == Source::service &&
                 std::ranges::find(service_start_options, View(argv[4])) != std::end(service_start_options))
            out(edit(id, Edit::start_type, argv[4]) + L"\n");
        else usage();
        return 0;
    }
    if (command == L"stop" && argc == 3) {
        out(stop(parse_id(argv[2])) + L"\n");
        return 0;
    }
    if (command == L"delete" && argc == 4 && View(argv[3]) == L"--yes") {
        out(remove(parse_id(argv[2])) + L"\n");
        return 0;
    }
    if (command == L"delete" && argc == 5 && View(argv[2]) == L"--backup" && View(argv[4]) == L"--yes") {
        out(remove_stopped(argv[3]) + L"\n");
        return 0;
    }
    if (command == L"restore" && argc == 3) {
        restore(argv[2]);
        out(Text(argv[2]) + L"\n");
        return 0;
    }
    if (command == L"history") {
        bool json = false, details = false;
        std::optional<Action> filter;
        for (int i = 2; i < argc; ++i) {
            const View arg = argv[i];
            if (arg == L"--json") toggle(json);
            else if (arg == L"--details") toggle(details);
            else if (arg == L"--stopped" && !filter) filter = Action::stop;
            else if (arg == L"--deleted" && !filter) filter = Action::remove;
            else usage();
        }
        std::vector<Text> problems;
        const auto changes = history(problems, filter, details);
        if (json) out(L"[\n");
        else out(details ? L"backup_id\tid\taction\tstatus\tcreated_at\treview\tprevious\texpected\tobserved\n" :
                 L"backup_id\tid\taction\tstatus\n");
        bool first = true;
        for (const auto& change : changes) {
            if (json && !first) out(L",\n");
            auto line = row({{L"backup_id", change.token}, {L"id", id_text(change.id)}, {L"action", action_name(change.action)},
                             {L"status", change.restored ? L"restored" : L"available"}}, json);
            if (details) {
                auto additional = row({{L"created_at", format_timestamp(change.timestamp, false)},
                    {L"review", review_name(change.review)}, {L"previous", change.previous},
                    {L"expected", change.expected}, {L"observed", change.observed}}, json);
                if (json) line.pop_back();
                line += json ? L"," : L"\t";
                line.append(additional, json ? 1 : 0, Text::npos);
            }
            out(line);
            if (!json) out(L"\n");
            first = false;
        }
        if (json) out(first ? L"]\n" : L"\n]\n");
        warnings(problems);
        return problems.empty() ? 0 : 3;
    }
    usage();
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        const bool readOnly = argc==1 || (argc==2 && View(argv[1])==L"--help") ||
            (argc>=3 && View(argv[1])==L"leftovers" && View(argv[2])==L"scan");
        if (!readOnly && !elevated()) fail(L"Run fw3sysinfo from an administrator terminal.", ERROR_ELEVATION_REQUIRED);
        return run(argc, argv);
    } catch (const Failure& error) {
        try { err(L"error: " + error.message + L" (" + number(error.code) + L")\n"); } catch (...) {}
        switch (error.code) {
        case ERROR_BAD_ARGUMENTS:
        case ERROR_INVALID_PARAMETER: return 2;
        case ERROR_REVISION_MISMATCH: return 4;
        case ERROR_ACCESS_DENIED:
        case ERROR_ELEVATION_REQUIRED:
        case static_cast<DWORD>(E_ACCESSDENIED): return 5;
        default: return 1;
        }
    } catch (const std::exception&) {
        try { err(L"error: Unexpected application failure.\n"); } catch (...) {}
        return 1;
    }
}

