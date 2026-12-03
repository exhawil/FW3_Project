#include "inventory.hpp"
#include "programs.hpp"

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
            const auto length = static_cast<DWORD>(std::min<size_t>(value.size(), 8192));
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

int programs_command(int argc, wchar_t** argv) {
    if (argc < 3) usage();
    const View command = argv[2];
    if (command == L"force-remove") return force_program_command(argc, argv);
    if (command == L"list" && (argc == 3 || (argc == 4 && View(argv[3]) == L"--json"))) {
        const bool json = argc == 4;
        const auto result = list_programs();
        out(json ? L"[\n" : L"id\tname\tpublisher\tversion\tinstall_date\tscope\tlocation\tregistry_path\t"
                           L"uninstall_command\testimated_bytes\tkind\tremovable\n");
        bool first = true;
        for (const auto& program : result.entries) {
            if (json && !first) out(L",\n");
            out(program_row(program, json));
            if (!json) out(L"\n");
            first = false;
        }
        if (json) out(L"\n]\n");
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

void help() {
    out(LR"(FW3 SystemInfo 0.5.5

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
Run all commands from an administrator terminal. Delete requires a recoverable registration.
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

int run(int argc, wchar_t** argv) {
    if (argc == 1 || (argc == 2 && View(argv[1]) == L"--help")) {
        help();
        return 0;
    }
    const View command = argv[1];
    if (command == L"migrate-backups" && argc == 2) {
        migrate_system_backups();
        return 0;
    }
    if (command == L"--version" && argc == 2) {
        out(L"0.5.5\n");
        return 0;
    }
    if (command == L"programs") return programs_command(argc, argv);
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
        bool first = true;
        for (const auto& item : items) {
            if (json && !first) out(L",\n");
            out(row({{L"id", item.id}, {L"name", item.name}, {L"hidden_at", format_timestamp(item.timestamp, false)}}, json));
            if (!json) out(L"\n");
            first = false;
        }
        if (json) out(L"\n]\n");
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
        if (!elevated()) fail(L"Run fw3sysinfo from an administrator terminal.", ERROR_ELEVATION_REQUIRED);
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

