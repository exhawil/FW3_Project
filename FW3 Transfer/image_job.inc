// Included by transfer.cpp to reuse its authenticated stream and file primitives.
namespace image_job {
namespace pipe = fw3::image_pipe;
constexpr std::string_view signature = "FW3IMG01";
constexpr uint64_t maxArchive = 1024ull << 20, maxTotal = 2048ull << 20;
constexpr size_t maxImages = 1024;
constexpr std::wstring_view formats[]{L"png", L"jpg", L"bmp", L"tiff"};
constexpr std::string_view prefix = "FW3 images 1 ";
constexpr auto timeout = 10min;

fs::path permission(const fs::path& identity, std::string_view peer) {
    if (!remote::valid_device_id(peer)) fail(L"기기 인증 키를 확인하세요.");
    return identity / (L"images-" + wide(peer) + L".permit");
}
bool approved(const fs::path& identity, const DeviceKey& device, std::string_view peer) {
    Proof proof{};
    std::ifstream file(permission(identity, peer), std::ios::binary);
    return file.read(proof.data(), proof.size()) && file.peek() == EOF &&
        DeviceKey::verify(device.public_key(), digest_of({prefix, peer}), proof);
}

struct Stage {
    fs::path path;
    explicit Stage(const fs::path& parent) : path(parent / (L".fw3-images-" + wide(hex_id(new_session())))) {
        if (!CreateDirectoryW(path.c_str(), nullptr)) system_error(L"작업 폴더를 만들 수 없습니다.", GetLastError());
    }
    ~Stage() {
        std::error_code ec;
        if (!path.empty()) fs::remove_all(path, ec);
    }
};

File open_input(const fs::path& path) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) system_error(L"이미지 작업 파일을 열 수 없습니다.", GetLastError());
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        CloseHandle(handle);
        fail(L"일반 파일만 전송할 수 있습니다.");
    }
    return File(handle);
}
File create_output(const fs::path& path) {
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) system_error(L"작업 파일을 만들 수 없습니다.", GetLastError());
    return File(handle);
}
void send_data(Stream& stream, HANDLE file, uint64_t size, Bytes buffer) {
    while (size) {
        const auto n = read_file(file, buffer.first(static_cast<size_t>(std::min<uint64_t>(size, buffer.size()))));
        if (!n) fail(L"작업 파일이 변경되었습니다.");
        stream.write(buffer.first(n));
        size -= n;
    }
}
void receive_data(Stream& stream, const fs::path& path, uint64_t size, Clock::time_point deadline) {
    auto file = create_output(path);
    while (size) {
        auto chunk = stream.read_tls_view(static_cast<size_t>(std::min<uint64_t>(size, 65536)), time_left(deadline));
        write_file(file, chunk);
        size -= chunk.size();
    }
}

// Only static, locally installed tools and locally generated arguments are launchable.
void launch(HANDLE job, const std::atomic_bool& cancelled, const fs::path& exe, std::span<const std::wstring> args,
            HANDLE in, HANDLE out, HANDLE err, File& process) {
    PROCESS_INFORMATION info{};
    if (!app::launch_cli(exe, args, in, out, err, info, CREATE_NO_WINDOW | CREATE_SUSPENDED, exe.parent_path().c_str()))
        fail(L"작업 도구를 시작할 수 없습니다.");
    process.value = info.hProcess;
    File thread(info.hThread);
    if (!AssignProcessToJobObject(job, process) || cancelled || ResumeThread(thread) == DWORD(-1)) {
        TerminateProcess(process, 1);
        fail(L"작업 도구 격리에 실패했습니다.");
    }
}

struct Entry { uint32_t index; uint64_t bytes; std::wstring ext; std::string name; };
std::vector<Entry> catalog(HANDLE output) {
    uint32_t version{}, count{};
    pipe::Status status{};
    if (!pipe::receive(output, version) || version != pipe::version ||
        !pipe::receive(output, status) || status != pipe::Status::ok ||
        !pipe::receive(output, count) || count > 100000) fail(L"압축 목록 오류");
    pipe::CatalogReader reader(output);
    std::vector<Entry> entries;
    uint64_t total{}, chars{};
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t length{}, directory{};
        uint64_t size{};
        if (!reader.get(length) || length > 32767 || (chars += length) > 8*1024*1024) fail(L"압축 목록 한도 초과");
        std::wstring name(length, 0);
        if (!reader.get(name.data(), length * sizeof(wchar_t)) || !reader.get(size) || !reader.get(directory))
            fail(L"압축 목록 읽기 실패");
        if (directory) continue;
        name.erase(0, name.find_last_of(L"/\\") + 1);
        const auto dot = name.rfind(L'.');
        if (dot == name.npos || name.size() - dot > 5) continue;
        auto ext = name.substr(dot);
        for (auto& ch : ext) if (ch >= L'A' && ch <= L'Z') ch += L'a' - L'A';
        constexpr std::wstring_view images[]{L".jpg", L".jpeg", L".png", L".bmp", L".tif", L".tiff", L".gif"};
        if (std::ranges::find(images, ext) == std::end(images)) continue;
        if (!size || size > pipe::maxEntryBytes || (total += size) > maxTotal || entries.size() >= maxImages)
            fail(L"압축 이미지 한도 초과");
        name.resize(std::min<size_t>(dot, 60));
        if (!name.empty() && IS_HIGH_SURROGATE(name.back())) name.pop_back();
        for (auto& ch : name) if (ch < 32 || wcschr(L"<>:\"/\\|?*", ch)) ch = L'_';
        entries.push_back({i, size, ext, utf8(name.empty() ? L"image" : name)});
    }
    if (entries.empty()) fail(L"변환할 이미지 없음");
    return entries;
}

void convert(Stream& stream, SOCKET socket, const fs::path& work, const fs::path& archive,
             const fs::path& compress, const fs::path& editor, std::wstring_view format,
             std::stop_token stop, char& failure) {
    File job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_JOB_MEMORY |
                                             JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.JobMemoryLimit = 1024ull << 20;
    limits.BasicLimitInformation.ActiveProcessLimit = 2;
    if (!job.value || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        fail(L"작업 제한 설정 실패");
    SocketEvent finished;
    Incoming disconnected(socket, FD_CLOSE);
    std::atomic_bool cancelled{};
    auto abort = [&] {
        cancelled = true;
        TerminateJobObject(job, 1);
    };
    std::stop_callback cancel(stop, abort);
    std::jthread watchdog([&](std::stop_token token) {
        std::stop_callback done(token, [&] { WSASetEvent(finished.value); });
        HANDLE events[]{finished.value, disconnected.event()};
        if (WaitForMultipleObjects(2, events, FALSE, static_cast<DWORD>(std::chrono::duration_cast<std::chrono::milliseconds>(timeout).count())) != WAIT_OBJECT_0)
            abort();
    });
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    File null(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          &sa, OPEN_EXISTING, 0, nullptr));
    File childIn(INVALID_HANDLE_VALUE), childOut(INVALID_HANDLE_VALUE), input(INVALID_HANDLE_VALUE), output(INVALID_HANDLE_VALUE);
    if (null.value == INVALID_HANDLE_VALUE || !CreatePipe(&childIn.value, &input.value, &sa, 0) ||
        !CreatePipe(&output.value, &childOut.value, &sa, 65536) ||
        !SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0) || !SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0))
        fail(L"작업 파이프 오류");
    if (cancelled) fail(L"작업 취소");
    File reader(INVALID_HANDLE_VALUE);
    const std::wstring args[]{L"image-stream", archive.native()};
    launch(job, cancelled, compress, args, childIn, childOut, null, reader);
    childIn.close();
    childOut.close();
    const auto entries = catalog(output);
    std::vector<char> buffer(256 * 1024);
    uint64_t total{};
    for (const auto& entry : entries) {
        if (cancelled) fail(L"작업 취소");
        failure = 'X';
        const auto source = work / (L"source" + entry.ext);
        const auto result = work / (L"result." + std::wstring(format));
        pipe::Status status{};
        uint64_t size{};
        if (!pipe::send(input, entry.index) || !pipe::receive(output, status) || status != pipe::Status::ok ||
            !pipe::receive(output, size) || size != entry.bytes) fail(L"압축 항목 오류");
        {
            auto file = create_output(source);
            while (size) {
                const auto n = static_cast<size_t>(std::min<uint64_t>(size, buffer.size()));
                if (!pipe::transfer(output, buffer.data(), n, false)) fail(L"압축 항목 읽기 실패");
                write_file(file, {buffer.data(), n});
                size -= n;
            }
        }
        failure = 'I';
        const std::wstring command[]{L"edit", source.native(), result.native()};
        File worker(INVALID_HANDLE_VALUE);
        launch(job, cancelled, editor, command, null, null, null, worker);
        DWORD code{};
        if (WaitForSingleObject(worker, INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(worker, &code) || code)
            fail(L"이미지 변환 실패");
        fs::remove(source);
        {
            auto file = open_input(result);
            const auto length = file_size(file);
            if (!length || length > maxTotal - total) fail(L"결과 한도 초과");
            total += length;
            stream.write_fields({std::string_view("F"), encode_number(entry.name.size()), entry.name, encode_number(length)});
            send_data(stream, file, length, buffer);
        }
        fs::remove(result);
    }
    input.close();
    DWORD code{};
    if (WaitForSingleObject(reader, INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(reader, &code) || code)
        fail(L"압축 종료 오류");
    if (cancelled) fail(L"작업 취소");
}

struct Server {
    std::atomic_bool busy{};
    std::jthread worker;

    bool dispatch(WaitingConnection& connection, const fs::path& identity, const DeviceKey& device) {
        auto& stream = *connection.secured;
        if (connection.protocol(stream) != signature) return false;
        const auto request = read_auth(stream, device, prefix.size() + 1 + Number{}.size());
        const std::string_view payload(request.payload);
        if (payload.size() != prefix.size() + 1 + Number{}.size() || !payload.starts_with(prefix) ||
            !approved(identity, device, fingerprint(request.auth.client))) {
            reply_auth(stream, device, request.auth, "N");
            return true;
        }
        const auto format = static_cast<unsigned char>(payload[prefix.size()]);
        const auto length = decode_number(payload.substr(prefix.size() + 1));
        if (format >= std::size(formats) || !length || length > maxArchive) fail(L"지원하지 않는 이미지 작업입니다.");
        TOKEN_ELEVATION elevation{};
        DWORD returned{};
        if (!GetTokenInformation(GetCurrentProcessToken(), TokenElevation, &elevation, sizeof(elevation), &returned) ||
            elevation.TokenIsElevated) {
            reply_auth(stream, device, request.auth, "E");
            return true;
        }
        if (busy.load()) {
            reply_auth(stream, device, request.auth, "B");
            return true;
        }
        const auto compress = cli::installed_path(cli::compress);
        const auto editor = cli::installed_path(cli::imageEdit);
        if (compress.empty() || editor.empty()) {
            reply_auth(stream, device, request.auth, "M");
            return true;
        }
        reply_auth(stream, device, request.auth, "Y");
        busy = true;
        try {
            worker = std::jthread([this, conn = std::move(connection), identity, length, format, compress, editor]
                                  (std::stop_token stop) mutable {
                auto& channel = *conn.secured;
                channel.use_stop(stop);
                char failure = 'U';
                try {
                    Stage work(identity);
                    const auto archive = work.path / L"input.zip";
                    receive_data(channel, archive, length, Clock::now() + timeout);
                    failure = 'X';
                    convert(channel, *conn.socket, work.path, archive, compress, editor, formats[format], stop, failure);
                    failure = 'D';
                } catch (...) {
                    // Only the fixed stage code crosses the wire, never local paths or tool output.
                }
                try { channel.put(failure, Clock::now() + 2s); } catch (...) {}
                conn.secured.reset();
                conn.socket.reset();
                busy = false;
            });
        } catch (const std::exception&) {
            busy = false;
            fail(L"이미지 작업을 시작할 수 없습니다.");
        }
        return true;
    }
};

size_t run(const sockaddr_in& target, std::string_view peer, const fs::path& identity,
           const fs::path& archive, const fs::path& destination, std::wstring_view format, std::stop_token stop) {
    if (!remote::valid_device_id(peer)) fail(L"원격 PC 인증 키를 확인하세요.");
    if (format == L"jpeg") format = L"jpg";
    const auto it = std::ranges::find(formats, format);
    if (it == std::end(formats)) fail(L"png, jpg, bmp, tiff 중 하나를 선택하세요.");
    if (_wcsicmp(archive.extension().c_str(), L".zip")) fail(L"ZIP 파일이 필요합니다.");
    const auto result = fs::absolute(destination).lexically_normal();
    if (destination.empty() || result.filename().empty() || fs::exists(result))
        fail(L"새 결과 폴더 이름을 지정하세요. 기존 경로는 덮어쓰지 않습니다.");
    auto file = open_input(archive);
    const auto length = file_size(file);
    if (!length || length > maxArchive) fail(L"최대 1 GiB의 ZIP 파일만 지원합니다.");
    const DeviceKey key(identity);
    const auto socket = connect_peer(target, stop, nullptr);
    Stream stream(*socket, stop);
    stream.use_socket_events();
    stream.protect(false, {}, false);
    stream.write(signature);
    std::string payload(prefix);
    payload.push_back(static_cast<char>(it - std::begin(formats)));
    const auto encoded = encode_number(length);
    payload.append(encoded.data(), encoded.size());
    const auto auth = request_auth(stream, key, peer, payload);
    const auto reply = read_reply(stream, auth, 1);
    if (reply == "E") fail(L"원격 PC에서 Transfer를 일반 사용자로 실행하세요.");
    if (reply == "M") fail(L"원격 PC에 FW3 Compress와 FW3 ImageEdit 설치가 필요합니다.");
    if (reply == "B") fail(L"원격 PC에서 다른 이미지 작업을 처리 중입니다.");
    if (reply != "Y") fail(L"원격 PC에서 이 기기의 이미지 작업을 허용하세요.");
    fs::create_directories(result.parent_path());
    Stage stage(result.parent_path());
    std::vector<char> buffer(256 * 1024);
    send_data(stream, file, length, buffer);
    const auto deadline = Clock::now() + timeout + 5s;
    size_t count{};
    uint64_t total{};
    for (;;) {
        const auto status = stream.get(time_left(deadline));
        if (status == 'D' && count) break;
        if (status == 'X') fail(L"압축 해제 실패. 이미지 유무, 암호, 손상 또는 작업 한도를 확인하세요.");
        if (status == 'I') fail(L"원격 ImageEdit 변환에 실패했습니다.");
        if (status != 'F' || ++count > maxImages) fail(L"원격 이미지 작업에 실패했습니다.");
        const auto n = stream.read_number();
        if (!n || n > 240) fail(L"결과 이름 오류");
        std::string label(static_cast<size_t>(n), 0);
        stream.read(label);
        const auto stem = wide(label);
        if (stem.empty()) fail(L"결과 이름 오류");
        const auto name = std::to_wstring(count) + L"_" + stem + L"." + std::wstring(format);
        if (!valid_name(name)) fail(L"잘못된 결과 이름입니다.");
        const auto size = stream.read_number();
        if (!size || size > maxTotal - total) fail(L"결과 용량 한도 초과");
        total += size;
        receive_data(stream, stage.path / name, size, deadline);
    }
    if (!MoveFileW(stage.path.c_str(), result.c_str())) system_error(L"결과 폴더를 저장할 수 없습니다.", GetLastError());
    stage.path.clear();
    return count;
}
} // namespace image_job
