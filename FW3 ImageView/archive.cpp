#include "archive.hpp"
#include "extensions.hpp"
#include "image_protocol.h"
#include "command_line.h"
#include "volumes.h"
#include <ShlObj.h>
#include <Shlwapi.h>
#include <algorithm>
#include <string_view>

namespace imageview {
namespace pipe = fw3::image_pipe;

bool is_image(std::wstring_view name) {
    const auto dot = name.rfind(L'.');
    if (dot == name.npos || name.size() - dot > 5) return false;
    wchar_t suffix[5];
    size_t length = 0;
    for (auto c : name.substr(dot)) suffix[length++] = c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c;
    const std::wstring_view ext(suffix, length);
    return std::find(std::begin(imageExtensions), std::end(imageExtensions), ext) != std::end(imageExtensions);
}

bool is_archive(const fs::path& path) {
    return volumes::lower(path.extension().wstring()) == L".cbz" || volumes::supported(path);
}

fs::path long_path(const fs::path& path) {
    const auto value = path.native();
    if (value.size() < MAX_PATH - 12 || value.starts_with(L"\\\\?\\") || value.starts_with(L"\\\\.\\"))
        return path;
    if (value.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + value.substr(2);
    return L"\\\\?\\" + value;
}

void sort_items(std::vector<Item>& items) {
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        const int order = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
        if (order) return order < 0;
        const int tie = a.name.compare(b.name);
        return tie ? tie < 0 : a.index < b.index;
    });
}

size_t select_page(const std::vector<Item>& items, const Selection& selection) {
    if (selection.entry.empty()) {
        const size_t page = selection.page ? selection.page - 1 : 0;
        if (page < items.size()) return page;
        throw Error{L"압축 파일에 지정한 페이지가 없습니다."};
    }
    auto entry = selection.entry;
    std::replace(entry.begin(), entry.end(), L'\\', L'/');
    const auto found = std::find_if(items.begin(), items.end(),
                                   [&](const Item& item) { return item.name == entry; });
    if (found == items.end()) throw Error{L"압축 파일에 지정한 이미지가 없습니다."};
    return static_cast<size_t>(found - items.begin());
}

static fs::path find_cli() {
    const auto available = [](const fs::path& path) {
        if (!path.is_absolute()) return false;
        const auto attributes = GetFileAttributesW(long_path(path).c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
    };
    constexpr wchar_t variable[] = L"FW3_COMPRESS_CLI";
    if (const auto length = GetEnvironmentVariableW(variable, nullptr, 0)) {
        std::wstring path(length, L'\0');
        const auto copied = GetEnvironmentVariableW(variable, path.data(), length);
        if (copied && copied < length) {
            path.resize(copied);
            if (available(path)) return fs::path(std::move(path));
        }
        throw Error{L"FW3_COMPRESS_CLI에 지정한 Compress 실행 파일을 찾을 수 없습니다."};
    }
    PWSTR folder = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, KF_FLAG_DONT_VERIFY, nullptr, &folder))) {
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> programFiles(folder, CoTaskMemFree);
        const auto installed = fs::path(programFiles.get()) / L"FW3 Compress" / L"fw3.exe";
        if (available(installed)) return installed;
    }
    throw Error{L"압축 파일을 열려면 FW3 Compress를 설치하세요."};
}

struct ProcessAttributes {
    PPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    std::unique_ptr<unsigned char[]> storage;
    ProcessAttributes(HANDLE* handles, size_t bytes) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        if (!size) return;
        storage = std::make_unique<unsigned char[]>(size);
        const auto candidate = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.get());
        if (!InitializeProcThreadAttributeList(candidate, 1, 0, &size)) return;
        list = candidate;
        if (!UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       handles, bytes, nullptr, nullptr)) {
            DeleteProcThreadAttributeList(list);
            list = nullptr;
        }
    }
    ~ProcessAttributes() { if (list) DeleteProcThreadAttributeList(list); }
};

Archive::~Archive() {
    if (process && WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT) TerminateProcess(process.value, 1);
}

static void check_status(pipe::Status status) {
    if (status == pipe::Status::ok) return;
    if (status == pipe::Status::password) throw Error{L"비밀번호가 걸린 압축 파일은 미리 볼 수 없습니다."};
    if (status == pipe::Status::tooLarge) throw Error{L"압축 항목이 너무 크거나 많습니다."};
    throw Error{L"압축 데이터가 손상되었거나 지원되지 않습니다."};
}

static void connected(bool success) {
    if (!success) throw Error{L"압축 파일을 읽는 중 연결이 끊어졌습니다."};
}

ArchiveJob::ArchiveJob() {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job && !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        job.reset();
}

bool ArchiveJob::start(const PROCESS_INFORMATION& info) {
    const std::lock_guard guard(lock);
    return !stopped && job && AssignProcessToJobObject(job.value, info.hProcess)
           && ResumeThread(info.hThread) != DWORD(-1);
}

void ArchiveJob::cancel() {
    const std::lock_guard guard(lock);
    stopped = true;
    if (job) TerminateJobObject(job.value, 1);
}

std::vector<Item> Archive::open(ArchiveJob& job, const fs::path& path) {
    const auto cli = long_path(find_cli());
    auto command = quote_argument(cli.native()) + L" image-stream " + quote_argument(long_path(path).native());
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    FileHandle childIn, childOut;
    FileHandle childError(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!childError || !CreatePipe(&childIn.value, &input.value, &security, 0) ||
        !CreatePipe(&output.value, &childOut.value, &security, 65536) ||
        !SetHandleInformation(input.value, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(output.value, HANDLE_FLAG_INHERIT, 0))
        throw Error{L"압축 읽기를 시작할 수 없습니다."};

    HANDLE inherited[] = {childIn.value, childOut.value, childError.value};
    ProcessAttributes attributes(inherited, sizeof(inherited));
    if (!attributes.list) throw Error{L"압축 읽기를 시작할 수 없습니다."};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childIn.value;
    startup.StartupInfo.hStdOutput = childOut.value;
    startup.StartupInfo.hStdError = childError.value;
    startup.lpAttributeList = attributes.list;
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(cli.c_str(), command.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr, nullptr, &startup.StartupInfo, &info))
        throw Error{L"FW3 Compress CLI를 시작할 수 없습니다."};
    process.reset(info.hProcess);
    const FileHandle thread(info.hThread);
    if (!job.start(info))
        throw Error{L"압축 읽기를 시작할 수 없습니다."};
    childIn.reset();
    childOut.reset();
    childError.reset();

    uint32_t version = 0, count = 0;
    if (!pipe::receive(output.value, version) || version != pipe::version)
        throw Error{L"압축 미리보기를 지원하는 최신 FW3 Compress CLI가 필요합니다."};
    pipe::Status status{};
    connected(pipe::receive(output.value, status));
    check_status(status);
    connected(pipe::receive(output.value, count) && count <= pipe::maxEntries);
    pipe::CatalogReader catalog(output.value);
    std::vector<Item> items;
    std::wstring name;
    size_t nameBytes = 0;
    for (uint32_t index = 0; index < count; ++index) {
        uint32_t length = 0, directory = 0;
        uint64_t bytes = 0;
        connected(catalog.get(length) && length <= 32767);
        name.resize(length);
        connected(catalog.get(name.data(), length * sizeof(wchar_t)) &&
                  catalog.get(bytes) && catalog.get(directory));
        if (directory || !bytes || !is_image(name)) continue;
        nameBytes += length * sizeof(wchar_t) + sizeof(Item);
        if (nameBytes > 64ull * 1024 * 1024) throw Error{L"압축 파일의 이미지 항목이 너무 많습니다."};
        std::replace(name.begin(), name.end(), L'\\', L'/');
        items.push_back({name, index});
    }
    sort_items(items);
    return items;
}

Content Archive::read(uint32_t index) {
    connected(pipe::send(input.value, index));
    pipe::Status status{};
    connected(pipe::receive(output.value, status));
    check_status(status);
    uint64_t size = 0;
    connected(pipe::receive(output.value, size) && size && size <= pipe::maxEntryBytes);
    Content content{std::unique_ptr<unsigned char[]>(new unsigned char[static_cast<size_t>(size)]),
                    static_cast<DWORD>(size)};
    connected(pipe::transfer(output.value, content.bytes.get(), content.size, false));
    return content;
}
}
