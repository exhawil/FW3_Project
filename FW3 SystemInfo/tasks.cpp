#include "inventory.hpp"

#include <taskschd.h>
#include <wrl/client.h>

namespace sysinfo {
namespace {

using Microsoft::WRL::ComPtr;

class String {
public:
    String() = default;
    explicit String(View value) : value_(SysAllocStringLen(value.data(), static_cast<UINT>(value.size()))) {
        if (!value_) fail(L"Allocate Task Scheduler string.", ERROR_OUTOFMEMORY);
    }
    ~String() { SysFreeString(value_); }
    String(const String&) = delete;
    String& operator=(const String&) = delete;
    BSTR* out() { return &value_; }
    BSTR get() const { return value_; }
    Text text() const { return value_ ? Text(value_, SysStringLen(value_)) : Text{}; }
    VARIANT variant() const {
        VARIANT result{};
        if (value_) {
            result.vt = VT_BSTR;
            result.bstrVal = value_;
        }
        return result;
    }
private:
    BSTR value_ = nullptr;
};

ComPtr<ITaskService> connect() {
    ComPtr<ITaskService> service;
    check_hresult(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service)),
                  L"Open Task Scheduler");
    check_hresult(service->Connect({}, {}, {}, {}), L"Connect to Task Scheduler");
    return service;
}

struct TaskLocation {
    ComPtr<ITaskFolder> folder;
    Text name;
};

TaskLocation locate(const Id& id, bool allow_missing) {
    const auto service = connect();
    const auto split = id.name.find_last_of(L'\\');
    const String path(split ? View(id.name).substr(0, split) : View(L"\\"));
    TaskLocation result{{}, id.name.substr(split + 1)};
    const auto status = service->GetFolder(path.get(), &result.folder);
    if (!(allow_missing && (status == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) ||
                            status == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))))
        check_hresult(status, L"Open Task Scheduler folder");
    return result;
}

ComPtr<IRegisteredTask> get_task(const TaskLocation& location) {
    ComPtr<IRegisteredTask> task;
    if (location.folder) {
        const String name(location.name);
        const auto status = location.folder->GetTask(name.get(), &task);
        if (status != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && status != HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))
            check_hresult(status, L"Open registered task");
    }
    return task;
}

ComPtr<ITaskDefinition> definition(IRegisteredTask* task) {
    ComPtr<ITaskDefinition> def;
    check_hresult(task->get_Definition(&def), L"Read task definition");
    return def;
}

struct Triggers {
    bool boot = false;
    bool logon = false;
    bool active = false;
    bool other = false;
};

Triggers triggers(ITaskDefinition* def) {
    ComPtr<ITriggerCollection> collection;
    check_hresult(def->get_Triggers(&collection), L"Read task triggers");
    LONG count = 0;
    check_hresult(collection->get_Count(&count), L"Count task triggers");
    Triggers result;
    for (LONG index = 1; index <= count; ++index) {
        ComPtr<ITrigger> trigger;
        check_hresult(collection->get_Item(index, &trigger), L"Read task trigger");
        TASK_TRIGGER_TYPE2 type{};
        VARIANT_BOOL enabled = VARIANT_FALSE;
        check_hresult(trigger->get_Type(&type), L"Read task trigger type");
        check_hresult(trigger->get_Enabled(&enabled), L"Read task trigger state");
        if (type == TASK_TRIGGER_BOOT) result.boot = true;
        else if (type == TASK_TRIGGER_LOGON) result.logon = true;
        else result.other = true;
        if ((type == TASK_TRIGGER_BOOT || type == TASK_TRIGGER_LOGON) && enabled != VARIANT_FALSE)
            result.active = true;
    }
    return result;
}

bool enabled(IRegisteredTask* task) {
    VARIANT_BOOL value = VARIANT_FALSE;
    check_hresult(task->get_Enabled(&value), L"Read task enabled state");
    return value != VARIANT_FALSE;
}

std::optional<Entry> task_entry(const Id& id, IRegisteredTask* task, ITaskDefinition* def, const Triggers& startup) {
    if (!startup.boot && !startup.logon) return {};
    Entry entry{id, id.name.substr(id.name.find_last_of(L'\\') + 1), {},
                startup.boot ? (startup.logon ? L"boot + logon" : L"boot") : L"logon",
                enabled(task) ? (startup.active ? L"enabled" : L"startup trigger disabled") : L"disabled", {}};
    bool all_missing = true;
    ComPtr<IActionCollection> actions;
    check_hresult(def->get_Actions(&actions), L"Read task actions");
    LONG count = 0;
    check_hresult(actions->get_Count(&count), L"Count task actions");
    entry.target_editable = count == 1 && !startup.other;
    for (LONG index = 1; index <= count; ++index) {
        ComPtr<IAction> action;
        check_hresult(actions->get_Item(index, &action), L"Read task action");
        TASK_ACTION_TYPE type{};
        check_hresult(action->get_Type(&type), L"Read task action type");
        if (index != 1) entry.command += L"\r\n";
        if (type != TASK_ACTION_EXEC) {
            entry.target_editable = false;
            all_missing = false;
            entry.command += type == TASK_ACTION_COM_HANDLER ? L"(COM handler)" : L"(non-executable action)";
            continue;
        }
        ComPtr<IExecAction> executable;
        check_hresult(action.As(&executable), L"Read executable task action");
        String path, args;
        check_hresult(executable->get_Path(path.out()), L"Read task executable");
        check_hresult(executable->get_Arguments(args.out()), L"Read task arguments");
        const auto command = path.text();
        auto target = check_path(command);
        // The task principal may expand variables to different paths.
        if (command.find(L'%') != Text::npos && target.health == Health::missing) target.health = Health::unknown;
        all_missing &= target.health == Health::missing;
        entry.command += L"\"" + path_argument(command) + L"\"";
        const auto arguments = args.text();
        if (!arguments.empty()) entry.command += L" " + arguments;
        if (count == 1) entry.target = std::move(target);
    }
    if (count > 1 && all_missing) entry.target.health = Health::missing;
    return entry;
}

Entry inspect_task(const Id& id) {
    Com com;
    const auto task = get_task(locate(id, true));
    if (!task) fail(L"Task does not exist.", ERROR_NOT_FOUND);
    const auto def = definition(task.Get());
    const auto result = task_entry(id, task.Get(), def.Get(), triggers(def.Get()));
    if (!result) fail(L"Task has no boot or logon trigger.", ERROR_NOT_FOUND);
    return *result;
}

void read_folder(ITaskFolder* folder, Inventory& inventory) {
    String folder_path;
    check_hresult(folder->get_Path(folder_path.out()), L"Read Task Scheduler folder path");
    const Text path = folder_path.text();
    try {
        ComPtr<IRegisteredTaskCollection> tasks;
        check_hresult(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks), L"Enumerate registered tasks");
        LONG count = 0;
        check_hresult(tasks->get_Count(&count), L"Count registered tasks");
        for (LONG index = 1; index <= count; ++index) {
            try {
                VARIANT item{};
                item.vt = VT_I4;
                item.lVal = index;
                ComPtr<IRegisteredTask> task;
                check_hresult(tasks->get_Item(item, &task), L"Read registered task");
                const auto def = definition(task.Get());
                const auto startup = triggers(def.Get());
                if (!startup.boot && !startup.logon) continue;
                String name;
                check_hresult(task->get_Path(name.out()), L"Read task path");
                if (auto entry = task_entry({Source::task, name.text()}, task.Get(), def.Get(), startup))
                    inventory.entries.push_back(std::move(*entry));
            } catch (const Failure& error) {
                inventory.warnings.push_back(L"task:" + path + L": " + error.message);
            }
        }
    } catch (const Failure& error) {
        inventory.warnings.push_back(L"task:" + path + L": " + error.message);
    }
    ComPtr<ITaskFolderCollection> folders;
    check_hresult(folder->GetFolders(0, &folders), L"Enumerate task folders");
    LONG count = 0;
    check_hresult(folders->get_Count(&count), L"Count task folders");
    for (LONG index = 1; index <= count; ++index) {
        try {
            VARIANT item{};
            item.vt = VT_I4;
            item.lVal = index;
            ComPtr<ITaskFolder> child;
            check_hresult(folders->get_Item(item, &child), L"Open task subfolder");
            read_folder(child.Get(), inventory);
        } catch (const Failure& error) {
            inventory.warnings.push_back(L"task:" + path + L": " + error.message);
        }
    }
}

void list_tasks(Source, Inventory& inventory) {
    Com com;
    const auto service = connect();
    ComPtr<ITaskFolder> root;
    const String path(L"\\");
    check_hresult(service->GetFolder(path.get(), &root), L"Open Task Scheduler root");
    read_folder(root.Get(), inventory);
}

constexpr LONG security_parts = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;

Text xml_of(ITaskDefinition* def) {
    String xml;
    check_hresult(def->get_XmlText(xml.out()), L"Read task definition XML");
    return xml.text();
}

std::optional<Snapshot> read_task(const Id& id, Action action) {
    Com com;
    const auto task = get_task(locate(id, true));
    if (!task) return {};
    const auto def = definition(task.Get());
    const auto startup = triggers(def.Get());
    if (!startup.boot && !startup.logon) fail(L"Task has no boot or logon trigger.", ERROR_NOT_SUPPORTED);
    if (action == Action::enabled || action == Action::stop) {
        const bool state = enabled(task.Get());
        ComPtr<ITaskSettings> settings;
        check_hresult(def->get_Settings(&settings), L"Read task settings");
        check_hresult(settings->put_Enabled(VARIANT_TRUE), L"Normalize enabled state in snapshot");
        return Snapshot{{number(state), xml_of(def.Get())}};
    }

    if (startup.other)
        fail(L"Task has triggers unrelated to boot or logon.", ERROR_NOT_SUPPORTED);
    ComPtr<IPrincipal> principal;
    check_hresult(def->get_Principal(&principal), L"Read task principal");
    TASK_LOGON_TYPE logon{};
    check_hresult(principal->get_LogonType(&logon), L"Read task logon type");
    if (logon == TASK_LOGON_PASSWORD || logon == TASK_LOGON_INTERACTIVE_TOKEN_OR_PASSWORD)
        fail(L"This task requires its account password to be registered again. Its stored password cannot be backed up.",
             ERROR_NOT_SUPPORTED);
    if (logon != TASK_LOGON_INTERACTIVE_TOKEN && logon != TASK_LOGON_SERVICE_ACCOUNT &&
        logon != TASK_LOGON_GROUP && logon != TASK_LOGON_S4U)
        fail(L"This task uses a logon type that SystemInfo cannot recreate.", ERROR_NOT_SUPPORTED);
    String account, security;
    if (logon == TASK_LOGON_GROUP)
        check_hresult(principal->get_GroupId(account.out()), L"Read task group ID");
    else
        check_hresult(principal->get_UserId(account.out()), L"Read task user ID");
    check_hresult(task->GetSecurityDescriptor(security_parts, security.out()), L"Read task permissions");
    auto account_id = account.text();
    auto permissions = security.text();
    if (account_id.empty() || permissions.empty())
        fail(L"Task principal or permissions are unavailable.", ERROR_NOT_SUPPORTED);
    return Snapshot{{xml_of(def.Get()), number(logon), std::move(account_id), std::move(permissions)}};
}

ComPtr<IExecAction> sole_executable(ITaskDefinition* definition) {
    ComPtr<IActionCollection> actions;
    check_hresult(definition->get_Actions(&actions), L"Read task actions");
    LONG count = 0;
    check_hresult(actions->get_Count(&count), L"Count task actions");
    if (count != 1) fail(L"Changing the target requires exactly one executable action.", ERROR_NOT_SUPPORTED);
    ComPtr<IAction> action;
    check_hresult(actions->get_Item(1, &action), L"Read task action");
    ComPtr<IExecAction> executable;
    if (FAILED(action.As(&executable)))
        fail(L"Changing the target requires an executable action.", ERROR_NOT_SUPPORTED);
    return executable;
}

std::optional<Snapshot> prepare_task(const Id&, Action action, View value, const Snapshot& before,
                                     const fs::path&) {
    if (action == Action::remove) return {};
    Snapshot after = before;
    if (action == Action::enabled || action == Action::stop) {
        if (action == Action::enabled && value != L"on" && value != L"off")
            fail(L"Use --enabled on|off for a boot/logon task.", ERROR_INVALID_PARAMETER);
        after.fields[0] = value == L"on" ? L"1" : L"0";
    } else {
        const auto path = absolute_target(value);
        Com com;
        const auto scheduler = connect();
        ComPtr<ITaskDefinition> task;
        check_hresult(scheduler->NewTask(0, &task), L"Open an editable task definition");
        const String previous(before.fields.at(0)), replacement(path);
        check_hresult(task->put_XmlText(previous.get()), L"Load saved task definition");
        check_hresult(sole_executable(task.Get())->put_Path(replacement.get()), L"Update task executable");
        after.fields[0] = xml_of(task.Get());
    }
    return after;
}

void apply_task(const Id& id, Action action, const std::optional<Snapshot>& value, const fs::path&, bool restoring) {
    Com com;
    const auto location = locate(id, false);
    const String name(location.name);
    if (action == Action::enabled || action == Action::stop) {
        const auto task = get_task(location);
        if (!task) fail(L"Task no longer exists.", ERROR_NOT_FOUND);
        check_hresult(task->put_Enabled(to_number(value->fields.at(0)) ? VARIANT_TRUE : VARIANT_FALSE),
                      L"Change task enabled state");
        if (action == Action::stop && !restoring) {
            const auto result = task->Stop(0);
            if (FAILED(result) && result != SCHED_E_TASK_NOT_RUNNING) {
                check_hresult(task->put_Enabled(VARIANT_TRUE), L"Roll back task enabled state");
                check_hresult(result, L"Stop running task instances");
            }
        }
        return;
    }
    if (action == Action::remove && !restoring) {
        const auto task = get_task(location);
        if (!task) fail(L"Task no longer exists.", ERROR_NOT_FOUND);
        ComPtr<IRunningTaskCollection> instances;
        check_hresult(task->GetInstances(0, &instances), L"Check running task instances");
        LONG count = 0;
        check_hresult(instances->get_Count(&count), L"Count running task instances");
        if (count) fail(L"Only tasks with no running instances can be removed.", ERROR_BUSY);
        check_hresult(location.folder->DeleteTask(name.get(), 0), L"Delete task registration");
        return;
    }
    const auto& fields = value->fields;
    const String xml(fields.at(0)), account(fields.at(2));
    ComPtr<IRegisteredTask> task;
    const LONG flags = TASK_IGNORE_REGISTRATION_TRIGGERS |
        (action == Action::remove ? TASK_CREATE : TASK_UPDATE | TASK_DONT_ADD_PRINCIPAL_ACE);
    check_hresult(location.folder->RegisterTask(name.get(), xml.get(),
        flags,
        account.variant(), {}, static_cast<TASK_LOGON_TYPE>(to_number(fields.at(1))), {}, &task),
        action == Action::remove ? L"Recreate task registration" : L"Update task executable");
    if (action != Action::remove) return;

    try {
        // Passing SDDL at registration also changes RegistrationInfo in the XML.
        // Restore access separately so the saved definition stays intact.
        String current;
        check_hresult(task->GetSecurityDescriptor(security_parts, current.out()), L"Read recreated task permissions");
        if (current.text() != fields.at(3)) {
            const String saved(fields.at(3));
            check_hresult(task->SetSecurityDescriptor(saved.get(), TASK_DONT_ADD_PRINCIPAL_ACE),
                          L"Restore task permissions");
        }
    } catch (const Failure& error) {
        if (FAILED(location.folder->DeleteTask(name.get(), 0)))
            fail(error.message + L". The partially recreated task could not be removed.", error.code);
        throw;
    }
}

} // namespace

bool task_running(const Id& id) {
    Com com;
    const auto task = get_task(locate(id, true));
    if (!task) return false;
    ComPtr<IRunningTaskCollection> instances;
    check_hresult(task->GetInstances(0, &instances), L"Check running task instances");
    LONG count = 0;
    check_hresult(instances->get_Count(&count), L"Count running task instances");
    return count != 0;
}

bool task_exists(const Id& id) {
    Com com;
    return get_task(locate(id, true)).Get() != nullptr;
}

const Provider task_provider{list_tasks, inspect_task, read_task, prepare_task, apply_task, task_running, task_exists};

} // namespace sysinfo

