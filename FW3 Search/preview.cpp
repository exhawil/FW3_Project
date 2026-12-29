#include "preview.hpp"
#include "Fw3PreviewWire.hpp"
#include "../FW3 ImageView/extensions.hpp"
#include "Fw3Cli.hpp"
#include "../FW3 Compress/src/image_protocol.h"
#include "../FW3 Compress/src/volumes.h"
#include <vector>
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
    const fw3::cli::Program& program;
    const wchar_t* command;
    bool (*accepts)(const fs::path&, std::wstring_view);
    bool needsSize;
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
    if (!pipe::receive(input, header) ||
        !wire::valid_header(header,static_cast<UINT>(bounds.cx),static_cast<UINT>(bounds.cy)))
        return error(L"이미지 미리 보기를 읽지 못했습니다. 미리 보기 앱 버전과 파일을 확인하세요.");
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
    {fw3::cli::imageEdit, L"preview",
     [](const fs::path&, std::wstring_view ext) { return ext == L".fw3edit" || ext == L".fw3show"; },
     true, image_result, L"편집 프로젝트 미리 보기를 사용하려면 FW3 ImageEdit을 설치하세요."},
    {fw3::cli::imageView, L"preview",
     [](const fs::path&, std::wstring_view ext) {
         const auto& list = imageview::imageExtensions;
         return std::find(std::begin(list), std::end(list), ext) != std::end(list);
     },
     true,
     image_result, L"이미지 미리 보기를 사용하려면 FW3 ImageView를 설치하세요."},
    {fw3::cli::compress, L"image-stream",
     [](const fs::path& path, std::wstring_view ext) { return ext == L".cbz" || volumes::supported(path); },
     false, archive_result,
     L"압축 미리 보기를 사용하려면 FW3 Compress를 설치하세요."},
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
    timing_.select();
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
            const auto due = timing_.due();
            if (due > std::chrono::steady_clock::now() &&
                changed_.wait_until(guard, due, [&] { return stopping_ || revision_ != revision; })) continue;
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

    const auto exe = root_.empty() ? fw3::cli::installed_path(provider->program) :
        root_ / provider->program.folder / provider->program.file;
    if (exe.empty() || GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return error(provider->missing);
    std::vector<std::wstring> args{provider->command,request.path.native()};
    if (provider->needsSize) {
        args.emplace_back(std::to_wstring(request.size.cx));
        args.emplace_back(std::to_wstring(request.size.cy));
    }

    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    Handle reader, writer, null;
    null.value = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!null || !CreatePipe(&reader.value, &writer.value, &security, 65536) ||
        !SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0)) return error(L"미리 보기 연결을 만들 수 없습니다.");
    PROCESS_INFORMATION child{};
    const auto directory = exe.parent_path();
    {
        const std::lock_guard guard(lock_);
        if (stopping_ || revision_ != request.revision) return {};
    }
    if (!fw3::app::launch_cli(exe,args,null.value,writer.value,null.value,child,
                              CREATE_NO_WINDOW | CREATE_SUSPENDED,directory.c_str()))
        return error(L"미리 보기 앱을 시작할 수 없습니다.");
    Handle process{child.hProcess}, thread{child.hThread};
    writer.close();
    fw3::preview::Deadline deadline(process.value,15000);
    if (!deadline.timer) return error(L"미리 보기 제한 시간을 설정할 수 없습니다.");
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
    if (!result.error && !result.archive) {
        DWORD code{};
        if (!fw3::preview::image_eof(reader.value) || !deadline.exit_code(code) || code)
            result = error(L"이미지 미리 보기가 정상적으로 완료되지 않았습니다.");
    }
    reader.close();
    if (result.archive && WaitForSingleObject(process.value, 50) != WAIT_OBJECT_0)
        TerminateProcess(process.value, 1);
    const std::lock_guard guard(lock_);
    running_ = nullptr;
    return result;
}
}
