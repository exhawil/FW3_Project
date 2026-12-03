#include "install_events.hpp"
#include "Fw3Data.hpp"

#include <evntrace.h>
#include <tdh.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <thread>
#include <unordered_map>

namespace sysinfo {
namespace {

constexpr GUID process_provider{0x22fb2cd6, 0x0e7b, 0x422b, {0xa0,0xc7,0x2f,0xad,0x1f,0xd0,0xe7,0x16}};
constexpr GUID file_provider{0xedd08927, 0x9cc4, 0x4e65, {0xb9,0x70,0xc2,0x56,0x0f,0xb5,0xc2,0x89}};
constexpr GUID registry_provider_id{0x70eb4f03, 0xc1de, 0x4f73, {0xa0,0x51,0x33,0xd1,0x3d,0x54,0x13,0xbd}};
constexpr GUID session_guid{0x81ea93d4,0xaaf3,0x4999,{0xa7,0x86,0x6b,0x82,0x3a,0x39,0xb0,0xfd}};
constexpr wchar_t session_name[] = L"FW3 SystemInfo Install Trace";
constexpr size_t event_limit = 80000, byte_limit = 32 * 1024 * 1024, pending_limit = 16384;
constexpr size_t write_batch = 64 * 1024 / sizeof(wchar_t);

struct Properties {
    EVENT_TRACE_PROPERTIES trace{};
    wchar_t name[256]{};

    Properties() {
        trace.Wnode.BufferSize = sizeof(*this);
        trace.LoggerNameOffset = offsetof(Properties, name);
    }
};

bool prefixed(View text, View prefix) {
    return text.size() >= prefix.size() && equal(text.substr(0, prefix.size()), prefix);
}

const wchar_t* operation_name(InstallOperation operation) {
    constexpr const wchar_t* names[]{L"create-file", L"write-file", L"change-file", L"delete-file",
        L"rename-from", L"rename-to", L"create-key", L"change-key", L"delete-key", L"set-value", L"delete-value"};
    return names[static_cast<size_t>(operation)];
}

void append_field(Text& row, View field) {
    for (const auto ch : field) {
        switch (ch) {
        case L'\\': row += L"\\\\"; break;
        case L'\t': row += L"\\t"; break;
        case L'\r': row += L"\\r"; break;
        case L'\n': row += L"\\n"; break;
        default: row += ch; break;
        }
    }
}

template<class T>
std::optional<T> property(EVENT_RECORD& record, const wchar_t* name) {
    PROPERTY_DATA_DESCRIPTOR field{reinterpret_cast<ULONGLONG>(name), ULONG_MAX, 0};
    T value{};
    if (TdhGetProperty(&record, 0, nullptr, 1, &field, sizeof(value), reinterpret_cast<BYTE*>(&value)) != ERROR_SUCCESS)
        return {};
    return value;
}

Text string_property(EVENT_RECORD& record, const wchar_t* name) {
    PROPERTY_DATA_DESCRIPTOR field{reinterpret_cast<ULONGLONG>(name), ULONG_MAX, 0};
    ULONG size = 0;
    if (TdhGetPropertySize(&record, 0, nullptr, 1, &field, &size) != ERROR_SUCCESS ||
        !size || size % sizeof(wchar_t) || size > 65536) return {};
    Text value(size / sizeof(wchar_t), L'\0');
    if (TdhGetProperty(&record, 0, nullptr, 1, &field, size, reinterpret_cast<BYTE*>(value.data())) != ERROR_SUCCESS)
        return {};
    if (const auto end = value.find(L'\0'); end != Text::npos) value.resize(end);
    return value;
}

ULONGLONG first_pointer(const EVENT_RECORD& record) {
    ULONGLONG value = 0;
    const auto bytes = record.EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER ? sizeof(DWORD) : sizeof(ULONGLONG);
    if (record.UserDataLength >= bytes) std::memcpy(&value, record.UserData, bytes);
    return value;
}

fs::path event_log_path() {
    const auto folder = fw3::data::directory(L"FW3 SystemInfo\\InstallTraces\\Events");
    if (folder.empty()) fail(L"Could not find the Documents folder.", ERROR_PATH_NOT_FOUND);
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) fail(L"Create the install event log directory.", error.value());
    GUID id{};
    check_hresult(CoCreateGuid(&id), L"Create installation log ID");
    wchar_t name[39]{};
    if (!StringFromGUID2(id, name, static_cast<int>(std::size(name))))
        fail(L"Format installation log ID.", ERROR_INVALID_DATA);
    return folder / (L"Install-" + Text(name + 1, 36) + L".tsv");
}

class Recording {
    struct Lifetime { ULONGLONG start = 0, end = 0; bool descendant = false; };
    struct Pending {
        std::vector<InstallEvent> changes;
        std::optional<InstallEvent> open;
        ULONGLONG rename_object = 0;
    };

public:
    explicit Recording(RecordedInstall& output) : output_(output) {}
    ~Recording() { stop(); flush_log(); }

    void start() {
        mutex_ = Handle(CreateMutexW(nullptr, FALSE, L"Global\\FW3.SystemInfo.InstallTrace"));
        if (!mutex_) win_fail(L"Open install trace lock");
        const auto wait = WaitForSingleObject(mutex_.get(), 0);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
            fail(L"Another SystemInfo installation trace is active.", ERROR_BUSY);

        Properties props;
        props.trace.Wnode.Guid = session_guid;
        props.trace.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        props.trace.Wnode.ClientContext = 1;
        props.trace.LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        props.trace.BufferSize = 64;
        props.trace.MinimumBuffers = 16;
        props.trace.MaximumBuffers = 128;
        props.trace.FlushTimer = 1;
        auto status = StartTraceW(&session_, session_name, &props.trace);
        if (status == ERROR_ALREADY_EXISTS) {
            Properties previous;
            const auto queried = ControlTraceW(0, session_name, &previous.trace, EVENT_TRACE_CONTROL_QUERY);
            if (queried == ERROR_SUCCESS && previous.trace.Wnode.Guid == session_guid) {
                const auto stopped = ControlTraceW(0, session_name, &previous.trace, EVENT_TRACE_CONTROL_STOP);
                if (stopped == ERROR_SUCCESS) status = StartTraceW(&session_, session_name, &props.trace);
            }
        }
        if (status != ERROR_SUCCESS) {
            session_ = 0;
            win_fail(L"Start Windows installation event tracing", status);
        }

        // Manifest event IDs and keywords of the Kernel Process, File and Registry providers.
        enable(process_provider, 0x30, {1, 2, 3, 4});
        enable(file_provider, 0x1ee0, {12, 14, 16, 17, 18, 19, 24, 26, 27, 28, 29, 30, 31, 33});
        enable(registry_provider_id, 0x5344, {1, 3, 5, 6, 11, 15});
    }

    void consume(DWORD root, ULONGLONG created) {
        root_ = root;
        processes_.emplace(root, Lifetime{created});
        for (DWORD i = 0, drives = GetLogicalDrives(); i < 26; ++i) {
            if (!(drives & (1u << i))) continue;
            const wchar_t letter[]{static_cast<wchar_t>(L'A' + i), L':', L'\0'};
            wchar_t path[4096]{};
            if (QueryDosDeviceW(letter, path, static_cast<DWORD>(std::size(path))))
                volumes_.emplace_back(path, letter);
        }
        output_.log = event_log_path();
        log_ = Handle(CreateFileW(output_.log.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                  nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!log_) win_fail(L"Create installation event log");
        write(L"\ufeffutc_filetime\tpid\toperation\tstatus\tpath\tvalue\r\n");
        flush_buffer();
        if (disk_error_) win_fail(L"Write installation event log header", ERROR_WRITE_FAULT);

        EVENT_TRACE_LOGFILEW logfile{};
        logfile.LoggerName = const_cast<LPWSTR>(session_name);
        logfile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
        logfile.Context = this;
        logfile.EventRecordCallback = event_callback;
        logfile.BufferCallback = buffer_callback;
        consumer_ = OpenTraceW(&logfile);
        if (consumer_ == INVALID_PROCESSTRACE_HANDLE) win_fail(L"Open the installation event stream");
        reader_ = std::thread([this] {
            consumer_status_ = ProcessTrace(&consumer_, 1, nullptr, nullptr);
            reader_finished_.store(true);
        });
    }

    void stop() noexcept {
        size_t controller_loss = 0;
        if (session_) {
            Properties props;
            const auto status = ControlTraceW(session_, nullptr, &props.trace, EVENT_TRACE_CONTROL_STOP);
            if (status == ERROR_SUCCESS) {
                controller_loss = static_cast<size_t>(props.trace.EventsLost) + props.trace.RealTimeBuffersLost;
            } else if (consumer_ != INVALID_PROCESSTRACE_HANDLE) {
                CloseTrace(consumer_);
                consumer_closed_ = true;
                stop_status_ = status;
            }
            session_ = 0;
        }
        if (reader_.joinable()) reader_.join();
        lost_ = std::max(lost_, controller_loss);
        if (consumer_ != INVALID_PROCESSTRACE_HANDLE) {
            if (!consumer_closed_) CloseTrace(consumer_);
            consumer_ = INVALID_PROCESSTRACE_HANDLE;
        }
        if (mutex_) {
            ReleaseMutex(mutex_.get());
            mutex_ = Handle{};
        }
    }

    void complete() {
        stop();
        for (auto& [irp, pending] : pending_) {
            for (auto& entry : pending.changes) {
                entry.confirmed = false;
                save(std::move(entry));
            }
        }
        flush_log();
        if (stop_status_ || (consumer_status_ != ERROR_SUCCESS && consumer_status_ != ERROR_CANCELLED))
            output_.warnings.emplace_back(L"Windows event streaming ended with an error.");
        if (lost_) output_.warnings.push_back(L"Windows reported lost trace events or buffers: " + std::to_wstring(lost_));
        if (limited_) output_.warnings.emplace_back(L"The install event log reached its size or event limit.");
        if (callback_error_) output_.warnings.emplace_back(L"Some install events could not be decoded or stored.");
        if (missing_path_) output_.warnings.push_back(L"File operations with no resolved path: " + std::to_wstring(missing_path_));
        if (disk_error_) output_.warnings.emplace_back(L"The installation event file could not be written completely.");
    }

    size_t files() const noexcept { return files_.load(); }
    size_t registry() const noexcept { return registry_.load(); }
    unsigned active() const noexcept { return active_.load(); }
    bool reader_finished() const noexcept { return reader_finished_.load(); }

private:
    void enable(const GUID& provider, ULONGLONG keywords, std::initializer_list<USHORT> events) {
        struct Filter {
            BOOLEAN include = TRUE;
            UCHAR reserved = 0;
            USHORT count = 0;
            USHORT ids[32]{};
        } filter;
        filter.count = static_cast<USHORT>(events.size());
        std::ranges::copy(events, filter.ids);
        EVENT_FILTER_DESCRIPTOR descriptor{reinterpret_cast<ULONGLONG>(&filter),
            static_cast<ULONG>(offsetof(Filter, ids) + events.size() * sizeof(USHORT)), EVENT_FILTER_TYPE_EVENT_ID};
        ENABLE_TRACE_PARAMETERS parameters{};
        parameters.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        parameters.EnableProperty = EVENT_ENABLE_PROPERTY_IGNORE_KEYWORD_0;
        parameters.EnableFilterDesc = &descriptor;
        parameters.FilterDescCount = 1;
        auto status = EnableTraceEx2(session_, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                                     TRACE_LEVEL_VERBOSE, keywords, 0, 0, &parameters);
        if (status == ERROR_INVALID_PARAMETER || status == ERROR_NOT_SUPPORTED) {
            parameters.EnableFilterDesc = nullptr;
            parameters.FilterDescCount = 0;
            status = EnableTraceEx2(session_, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                                    TRACE_LEVEL_VERBOSE, keywords, 0, 0, &parameters);
        }
        if (status != ERROR_SUCCESS) win_fail(L"Enable Windows installation events", status);
    }

    static void WINAPI event_callback(EVENT_RECORD* record) noexcept {
        auto& self = *static_cast<Recording*>(record->UserContext);
        try { self.event(*record); }
        catch (...) { self.callback_error_ = true; }
    }

    static ULONG WINAPI buffer_callback(EVENT_TRACE_LOGFILEW* logfile) noexcept {
        auto& self = *static_cast<Recording*>(logfile->Context);
        self.lost_ = std::max<size_t>(self.lost_, logfile->EventsLost);
        const auto now = GetTickCount64();
        if (self.dirty_ && now - self.flushed_ >= 1000) {
            self.flush_log();
            self.flushed_ = now;
        }
        return TRUE;
    }

    void write(View line) {
        if (disk_error_) return;
        buffered_.append(line);
        bytes_ += line.size() * sizeof(wchar_t);
        dirty_ = true;
        if (buffered_.size() >= write_batch) flush_buffer();
    }

    void flush_buffer() noexcept {
        if (buffered_.empty() || disk_error_) return;
        const auto bytes = static_cast<DWORD>(buffered_.size() * sizeof(wchar_t));
        DWORD actual = 0;
        if (!WriteFile(log_.get(), buffered_.data(), bytes, &actual, nullptr) || actual != bytes) disk_error_ = true;
        buffered_.clear();
    }

    void flush_log() noexcept {
        flush_buffer();
        if (log_ && dirty_ && !FlushFileBuffers(log_.get())) disk_error_ = true;
        dirty_ = false;
    }

    void save(InstallEvent entry) {
        if (entry.path.empty()) return;
        if (output_.events.size() >= event_limit || bytes_ >= byte_limit) {
            limited_ = true;
            return;
        }
        auto row = std::to_wstring(entry.timestamp) + L'\t' + std::to_wstring(entry.pid) + L'\t' +
            operation_name(entry.operation) + (entry.confirmed ? L"\tsuccess\t" : L"\tobserved\t");
        append_field(row, entry.path);
        row += L'\t';
        if (entry.value) append_field(row, *entry.value);
        row += L"\r\n";
        write(row);
        if (entry.operation < InstallOperation::create_key) ++files_;
        else ++registry_;
        output_.events.push_back(std::move(entry));
    }

    bool tracked(DWORD pid, ULONGLONG time) const {
        const auto found = processes_.find(pid);
        return found != processes_.end() && time >= found->second.start &&
            (!found->second.end || time <= found->second.end);
    }

    void process_event(EVENT_RECORD& record, USHORT id, ULONGLONG time) {
        const auto pid = property<DWORD>(record, L"ProcessID");
        if (!pid) return;
        if (id == 1) {
            const auto parent = property<DWORD>(record, L"ParentProcessID");
            const auto created = property<ULONGLONG>(record, L"CreateTime").value_or(time);
            const auto previous = processes_.find(*pid);
            if (*pid == root_ && previous != processes_.end() && previous->second.start == created) return;
            if (previous != processes_.end()) {
                if (previous->second.start >= created) return;
                if (!previous->second.end && previous->second.descendant) --active_;
                processes_.erase(previous);
            }
            if (parent && tracked(*parent, created)) {
                if (processes_.size() >= pending_limit) { limited_ = true; return; }
                processes_.emplace(*pid, Lifetime{created, 0, true});
                ++active_;
            }
        } else if (id == 2) {
            const auto item = processes_.find(*pid);
            const auto created = property<ULONGLONG>(record, L"CreateTime");
            if (item != processes_.end() && !item->second.end && time >= item->second.start &&
                (!created || item->second.start == *created)) {
                item->second.end = time;
                if (item->second.descendant) --active_;
            }
        } else if (id == 3 || id == 4) {
            const auto thread = property<DWORD>(record, L"ThreadID");
            if (!thread) return;
            if (id == 3 && tracked(*pid, time)) {
                if (threads_.size() >= pending_limit && !threads_.contains(*thread)) limited_ = true;
                else threads_[*thread] = {*pid, time};
            } else if (auto item = threads_.find(*thread); item != threads_.end() && time >= item->second.second) {
                if (id == 3 || item->second.first == *pid) threads_.erase(item);
            }
        }
    }

    Text file_path(Text path) const {
        View value(path);
        if (prefixed(value, L"\\??\\") || prefixed(value, L"\\\\?\\")) value.remove_prefix(4);
        for (const auto& [device, drive] : volumes_) {
            if (value.size() > device.size() && value[device.size()] == L'\\' && prefixed(value, device))
                return drive + Text(value.substr(device.size()));
        }
        return Text(value);
    }

    void finish_io(EVENT_RECORD& record) {
        const auto irp = first_pointer(record);
        auto item = pending_.find(irp);
        if (item == pending_.end()) return;
        auto data = std::move(item->second);
        pending_.erase(item);
        const auto status = property<LONG>(record, L"Status");
        if (!status || *status < 0) return;
        if (data.open) {
            const auto result = property<ULONGLONG>(record, L"ExtraInformation");
            if (result && (*result == 0 || *result == 2 || *result == 3)) {
                data.open->operation = *result == 2 ? InstallOperation::create_file : InstallOperation::change_file;
                const bool reported = std::ranges::any_of(data.changes, [&](const InstallEvent& entry) {
                    return entry.operation == data.open->operation && equal(entry.path, data.open->path);
                });
                if (!reported) save(std::move(*data.open));
            }
        }
        for (auto& entry : data.changes) {
            if (entry.operation == InstallOperation::rename_to && data.rename_object)
                names_.insert_or_assign(data.rename_object, entry.path);
            save(std::move(entry));
        }
    }

    void file_event(EVENT_RECORD& record, USHORT id, DWORD pid, ULONGLONG time) {
        if (id == 24) { finish_io(record); return; }
        if (id != 12 && id != 14 && id != 16 && id != 17 && id != 18 && id != 19 && id != 26 &&
            id != 27 && id != 28 && id != 29 && id != 30 && id != 31 && id != 33) return;
        if (!tracked(pid, time)) {
            if (threads_.empty()) return;
            auto thread = threads_.find(record.EventHeader.ThreadId);
            if (thread == threads_.end() && (pid <= 4 || pid == MAXDWORD)) {
                const auto original = record.EventHeader.EventDescriptor.Version == 0 ?
                    property<ULONGLONG>(record, L"ThreadId").value_or(0) :
                    property<DWORD>(record, L"IssuingThreadId").value_or(0);
                if (original <= MAXDWORD) thread = threads_.find(static_cast<DWORD>(original));
            }
            if (thread == threads_.end() || thread->second.second > time || !tracked(thread->second.first, time)) return;
            pid = thread->second.first;
        }
        const auto object = property<ULONGLONG>(record, L"FileObject").value_or(0);
        if (id == 14) { if (object) names_.erase(object); return; }
        auto direct = id == 12 || id == 30 ? file_path(string_property(record, L"FileName")) :
            (id == 26 || id == 27 || id == 28 ? file_path(string_property(record, L"FilePath")) : Text{});
        if ((id == 12 || id == 30) && object && !direct.empty()) {
            if (names_.size() >= pending_limit && !names_.contains(object)) limited_ = true;
            else names_.insert_or_assign(object, direct);
        }
        if (direct.empty()) {
            const auto item = names_.find(object);
            if (item != names_.end()) direct = item->second;
        }
        if (direct.empty()) { if (id != 12) ++missing_path_; return; }
        const auto irp = property<ULONGLONG>(record, L"Irp").value_or(0);
        if (id == 12) {
            if (irp && (pending_.size() < pending_limit || pending_.contains(irp)))
                pending_[irp].open = InstallEvent{InstallOperation::create_file, std::move(direct), {}, pid, time};
            return;
        }
        auto operation = InstallOperation::change_file;
        switch (id) {
        case 16: operation = InstallOperation::write_file; break;
        case 18: case 26: operation = InstallOperation::delete_file; break;
        case 19: case 29: operation = InstallOperation::rename_from; break;
        case 27: operation = InstallOperation::rename_to; break;
        case 30: operation = InstallOperation::create_file; break;
        }
        InstallEvent entry{operation, std::move(direct), {}, pid, time};
        if (!irp || (pending_.size() >= pending_limit && !pending_.contains(irp))) {
            entry.confirmed = false;
            save(std::move(entry));
            return;
        }
        auto& pending = pending_[irp];
        if (id == 27) pending.rename_object = object;
        if (pending.changes.size() >= 8) { limited_ = true; return; }
        if (std::ranges::none_of(pending.changes, [&](const InstallEvent& change) {
                return change.operation == entry.operation && equal(change.path, entry.path);
            })) pending.changes.push_back(std::move(entry));
    }

    void registry_event(EVENT_RECORD& record, USHORT id, DWORD pid, ULONGLONG time) {
        if (!tracked(pid, time) || (id != 1 && id != 3 && id != 5 && id != 6 && id != 11 && id != 15)) return;
        const auto status = property<LONG>(record, L"Status");
        if (!status || *status < 0) return;
        auto operation = InstallOperation::change_key;
        Text path;
        std::optional<Text> value;
        if (id == 1) {
            if (property<DWORD>(record, L"Disposition") != static_cast<DWORD>(REG_CREATED_NEW_KEY)) return;
            operation = InstallOperation::create_key;
            auto relative = string_property(record, L"RelativeName");
            if (prefixed(relative, L"\\REGISTRY\\")) path = std::move(relative);
            else {
                path = string_property(record, L"BaseName");
                if (!relative.empty()) {
                    if (path.empty() || path.back() != L'\\') path += L'\\';
                    path += relative.front() == L'\\' ? relative.substr(1) : relative;
                }
            }
        } else {
            path = string_property(record, L"KeyName");
            if (id == 3) operation = InstallOperation::delete_key;
            if (id == 5 || id == 6) {
                operation = id == 5 ? InstallOperation::set_value : InstallOperation::delete_value;
                value = string_property(record, L"ValueName");
            }
        }
        save({operation, std::move(path), std::move(value), pid, time});
    }

    void event(EVENT_RECORD& record) {
        const auto& header = record.EventHeader;
        const auto id = header.EventDescriptor.Id;
        const auto time = static_cast<ULONGLONG>(header.TimeStamp.QuadPart);
        if (header.ProviderId == process_provider) process_event(record, id, time);
        else if (header.ProviderId == file_provider) file_event(record, id, header.ProcessId, time);
        else if (header.ProviderId == registry_provider_id) registry_event(record, id, header.ProcessId, time);
    }

    RecordedInstall& output_;
    Handle mutex_, log_;
    TRACEHANDLE session_ = 0, consumer_ = INVALID_PROCESSTRACE_HANDLE;
    std::thread reader_;
    DWORD root_ = 0;
    std::unordered_map<DWORD, Lifetime> processes_;
    std::unordered_map<DWORD, std::pair<DWORD, ULONGLONG>> threads_;
    std::unordered_map<ULONGLONG, Text> names_;
    std::unordered_map<ULONGLONG, Pending> pending_;
    std::vector<std::pair<Text, Text>> volumes_;
    std::atomic<unsigned> active_{0};
    std::atomic<bool> reader_finished_{false};
    std::atomic<size_t> files_{0}, registry_{0};
    Text buffered_;
    size_t lost_ = 0, bytes_ = 0, missing_path_ = 0;
    ULONGLONG flushed_ = 0;
    ULONG consumer_status_ = ERROR_SUCCESS, stop_status_ = ERROR_SUCCESS;
    bool consumer_closed_ = false, dirty_ = false, disk_error_ = false, limited_ = false, callback_error_ = false;
};

} // namespace

RecordedInstall record_install_events(const fs::path& executable, View arguments, const fs::path& directory, std::stop_token finish,
                                      const std::function<void(size_t, size_t)>& progress) {
    RecordedInstall output;
    Recording recording(output);
    if (finish.stop_requested()) return output;
    recording.start();
    if (finish.stop_requested()) return output;
    Text command = L"\"" + executable.wstring() + L"\"";
    if (!arguments.empty()) command += L' ' + Text(arguments);
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION launched{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED, nullptr, directory.c_str(), &startup, &launched))
        win_fail(L"Start the traced installer");
    const Handle process(launched.hProcess), thread(launched.hThread);
    const Handle job(CreateJobObjectW(nullptr, nullptr));
    bool in_job = false;
    try {
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;
            in_job = SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
                AssignProcessToJobObject(job.get(), process.get());
        }
        if (!in_job) output.warnings.emplace_back(L"Installer process completion uses ETW because a Windows job could not be assigned.");
        FILETIME created{}, exited{}, kernel{}, user{};
        if (!GetProcessTimes(process.get(), &created, &exited, &kernel, &user)) win_fail(L"Identify the traced installer");
        recording.consume(launched.dwProcessId, filetime_value(created));
        if (ResumeThread(thread.get()) == static_cast<DWORD>(-1)) win_fail(L"Run the traced installer");
    } catch (...) {
        // The selected program has not run yet.
        TerminateProcess(process.get(), ERROR_CANCELLED);
        throw;
    }

    using namespace std::chrono;
    std::optional<steady_clock::time_point> root_ended, quiet;
    for (;;) {
        if (progress) progress(recording.files(), recording.registry());
        if (finish.stop_requested()) { output.finished_early = true; break; }
        if (recording.reader_finished()) {
            output.finished_early = true;
            output.warnings.emplace_back(L"The Windows event stream ended before the installation trace finished.");
            break;
        }
        const auto now = steady_clock::now();
        const auto signaled = WaitForSingleObject(process.get(), 0);
        if (signaled == WAIT_FAILED) win_fail(L"Wait for the traced installer");
        if (signaled == WAIT_OBJECT_0) {
            if (!root_ended) root_ended = now;
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION jobs{};
            if (in_job && !QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &jobs, sizeof(jobs), nullptr))
                in_job = false;
            if ((!in_job || !jobs.ActiveProcesses) && !recording.active()) {
                if (!quiet) quiet = now;
                if (now - *quiet >= milliseconds(1250)) break;
            } else quiet.reset();
            if (now - *root_ended >= minutes(5)) {
                output.finished_early = true;
                output.warnings.emplace_back(L"Tracing stopped five minutes after the installer exited while a child or trace event remained active.");
                break;
            }
        }
        Sleep(200);
    }
    if (!GetExitCodeProcess(process.get(), &output.exit_code)) win_fail(L"Read the installer exit status");
    recording.complete();
    return output;
}

} // namespace sysinfo
