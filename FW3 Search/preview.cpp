#include "preview.hpp"
#include "Fw3PreviewWire.hpp"
#include "../FW3 ImageView/extensions.hpp"
#include "../FW3 Compress/src/command_line.h"
#include "../FW3 Compress/src/image_protocol.h"
#include "../FW3 Compress/src/volumes.h"
#include <shlobj.h>
#include <algorithm>
#include <chrono>
#include <memory>

namespace preview {
namespace {
namespace fs = std::filesystem;
namespace pipe = fw3::image_pipe;
namespace wire = fw3::preview_wire;
using fw3::ui::PreviewEntry;

struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
    void close() { if (*this) CloseHandle(value); value = nullptr; }
};

struct Provider {
    const wchar_t* folder;
    const wchar_t* executable;
    const wchar_t* command;
    bool (*accepts)(const fs::path&, std::wstring_view);
    std::wstring (*arguments)(SIZE);
    Result (*decode)(HANDLE, SIZE);
    const wchar_t* missing;
};

Result error(const wchar_t* message) {
    Result result;
    result.error = message;
    return result;
}

Result image_result(HANDLE input, SIZE bounds) {
    wire::ImageHeader header{};
    if (!pipe::receive(input, header) || header.magic != wire::imageMagic || !header.width || !header.height ||
        header.width > static_cast<UINT>(bounds.cx) || header.height > static_cast<UINT>(bounds.cy) || header.alpha > 1)
        return error(L"이미지 미리 보기를 읽지 못했습니다. FW3 ImageView 버전과 파일을 확인하세요.");
    Result result;
    result.image = {header.width, header.height, header.alpha == 1, {}};
    result.image.pixels.resize(size_t(header.width) * header.height);
    if (!pipe::transfer(input, result.image.pixels.data(), result.image.pixels.size() * sizeof(uint32_t), false))
        return error(L"이미지 미리 보기가 중단되었습니다.");
    return result;
}

Result archive_result(HANDLE input, SIZE) {
    uint32_t version = 0, count = 0;
    pipe::Status status{};
    if (!pipe::receive(input, version) || version != pipe::version || !pipe::receive(input, status))
        return error(L"압축 미리 보기를 지원하는 FW3 Compress가 필요합니다.");
    if (status == pipe::Status::password) return error(L"암호가 필요한 압축 파일입니다.");
    if (status != pipe::Status::ok || !pipe::receive(input, count) || count > pipe::maxEntries)
        return error(L"압축 파일 내용을 읽을 수 없습니다.");

    Result result;
    result.archive = true;
    result.total = count;
    const auto limit = std::min(count, 4096u);
    result.entries.reserve(limit);
    pipe::CatalogReader reader(input);
    size_t nameBytes = 0;
    for (uint32_t i = 0; i < limit; ++i) {
        uint32_t length = 0, directory = 0;
        uint64_t bytes = 0;
        if (!reader.get(length) || length > 32767) return error(L"압축 목록을 읽을 수 없습니다.");
        nameBytes += size_t(length) * sizeof(wchar_t);
        if (nameBytes > 4 * 1024 * 1024) break;
        std::wstring name(length, L'\0');
        if (!reader.get(name.data(), length * sizeof(wchar_t)) || !reader.get(bytes) || !reader.get(directory))
            return error(L"압축 목록 미리 보기가 중단되었습니다.");
        if (directory && !name.ends_with(L'/') && !name.ends_with(L'\\')) name += L'/';
        result.entries.push_back({std::move(name), bytes, directory != 0});
    }
    return result;
}

constexpr Provider providers[]{
    {L"FW3 ImageView", L"fw3image.exe", L"preview",
     [](const fs::path&, std::wstring_view ext) {
         const auto& list = imageview::imageExtensions;
         return std::find(std::begin(list), std::end(list), ext) != std::end(list);
     },
     [](SIZE size) { return L" " + std::to_wstring(size.cx) + L" " + std::to_wstring(size.cy); },
     image_result, L"이미지 미리 보기를 사용하려면 FW3 ImageView를 설치하세요."},
    {L"FW3 Compress", L"fw3.exe", L"image-stream",
     [](const fs::path& path, std::wstring_view ext) { return ext == L".cbz" || volumes::supported(path); },
     [](SIZE) { return std::wstring{}; }, archive_result,
     L"압축 미리 보기를 사용하려면 FW3 Compress를 설치하세요."},
};

struct Attributes {
    PPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
    std::unique_ptr<BYTE[]> bytes;
    ~Attributes() { if (list) DeleteProcThreadAttributeList(list); }
    bool init(HANDLE (&inherited)[2]) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        if (!size) return false;
        bytes = std::make_unique<BYTE[]>(size);
        auto* memory = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(bytes.get());
        if (!InitializeProcThreadAttributeList(memory, 1, 0, &size)) return false;
        list = memory;
        return UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                         sizeof(inherited), nullptr, nullptr) != FALSE;
    }
};
} // namespace

Loader::~Loader() {
    {
        const std::lock_guard guard(lock_);
        stopping_ = true;
        invalidate_locked();
    }
    changed_.notify_one();
    if (thread_.joinable()) thread_.join();
}

void Loader::invalidate_locked() {
    ++revision_;
    pending_.reset();
    result_.reset();
    if (running_) TerminateProcess(running_, 1);
}

void Loader::cancel() {
    const std::lock_guard guard(lock_);
    invalidate_locked();
    changed_.notify_one();
}

void Loader::select(fs::path path, SIZE size) {
    const std::lock_guard guard(lock_);
    invalidate_locked();
    if (path.empty()) return;
    size.cx = std::clamp(size.cx, 1L, static_cast<LONG>(wire::maxSide));
    size.cy = std::clamp(size.cy, 1L, static_cast<LONG>(wire::maxSide));
    pending_ = Request{std::move(path), size, revision_};
    if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    changed_.notify_one();
}

std::optional<Result> Loader::take() {
    const std::lock_guard guard(lock_);
    auto result = std::move(result_);
    result_.reset();
    return result;
}

void Loader::run() {
    while (true) {
        Request request;
        {
            std::unique_lock guard(lock_);
            changed_.wait(guard, [&] { return pending_ || stopping_; });
            if (stopping_) return;
            const uint64_t revision = revision_;
            if (changed_.wait_for(guard, std::chrono::milliseconds(65),
                                 [&] { return stopping_ || revision_ != revision; })) continue;
            request = std::move(*pending_);
            pending_.reset();
        }
        auto result = error(L"미리 보기를 불러올 수 없습니다.");
        try { result = read(request); } catch (...) {}
        const std::lock_guard guard(lock_);
        if (!stopping_ && revision_ == request.revision) {
            result_ = std::move(result);
            PostMessageW(owner_, readyMessage, 0, 0);
        }
    }
}

Result Loader::read(const Request& request) {
    const auto ext = volumes::lower(request.path.extension().native());
    const auto provider = std::find_if(std::begin(providers), std::end(providers),
        [&](const Provider& item) { return item.accepts(request.path, ext); });
    if (provider == std::end(providers)) return error(L"이 파일 형식의 미리 보기를 지원하지 않습니다.");

    auto root = root_;
    if (root.empty()) {
        PWSTR value = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, KF_FLAG_DONT_VERIFY, nullptr, &value)))
            return error(provider->missing);
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> folder(value, CoTaskMemFree);
        root = folder.get();
    }
    const auto exe = root / provider->folder / provider->executable;
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return error(provider->missing);
    auto args = quote_argument(exe.native()) + L" " + provider->command + L" " +
                quote_argument(request.path.native()) + provider->arguments(request.size);

    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    Handle reader, writer, null;
    null.value = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!null || !CreatePipe(&reader.value, &writer.value, &security, 65536) ||
        !SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0)) return error(L"미리 보기 연결을 만들 수 없습니다.");
    HANDLE inherited[]{null.value, writer.value};
    Attributes attributes;
    if (!attributes.init(inherited)) return error(L"미리 보기 연결을 만들 수 없습니다.");
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = startup.StartupInfo.hStdError = null.value;
    startup.StartupInfo.hStdOutput = writer.value;
    startup.lpAttributeList = attributes.list;
    PROCESS_INFORMATION child{};
    const auto directory = exe.parent_path();
    if (!CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, directory.c_str(),
            &startup.StartupInfo, &child)) return error(L"미리 보기 앱을 시작할 수 없습니다.");
    Handle process{child.hProcess}, thread{child.hThread};
    writer.close();
    {
        const std::lock_guard guard(lock_);
        if (stopping_ || revision_ != request.revision || ResumeThread(thread.value) == DWORD(-1)) {
            TerminateProcess(process.value, 1);
            return error(L"미리 보기를 시작할 수 없습니다.");
        }
        running_ = process.value;
    }
    auto result = error(L"미리 보기를 불러올 수 없습니다.");
    try { result = provider->decode(reader.value, request.size); } catch (...) {}
    reader.close();
    if (WaitForSingleObject(process.value, 50) != WAIT_OBJECT_0) TerminateProcess(process.value, 1);
    const std::lock_guard guard(lock_);
    running_ = nullptr;
    return result;
}
}
