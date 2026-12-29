#include "immich.hpp"
#include <winhttp.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <roapi.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <limits>

namespace imageview::immich {
namespace {
using namespace winrt::Windows::Data::Json;
using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
constexpr DWORD jsonLimit = 32 * 1024 * 1024;
constexpr DWORD previewLimit = 24 * 1024 * 1024;
constexpr uint64_t cacheLimit = 512ull * 1024 * 1024;
constexpr uint64_t originalCacheLimit = 128ull * 1024 * 1024;
constexpr size_t cacheFiles = 2048;
constexpr uint64_t cacheLifetime = 7ull * 24 * 60 * 60 * 10000000;

struct Apartment {
    HRESULT result = RoInitialize(RO_INIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) RoUninitialize(); }
};

struct Endpoint {
    std::wstring host, base;
    INTERNET_PORT port;
    bool secure;
};

Endpoint endpoint(const Profile& profile, bool login = false) {
    URL_COMPONENTS url{sizeof(url)};
    url.dwHostNameLength = url.dwUrlPathLength = url.dwExtraInfoLength =
        url.dwUserNameLength = url.dwPasswordLength = DWORD(-1);
    if (profile.url.size() > 2048 || profile.url.find_first_of(L"\r\n\\?#") != std::wstring::npos ||
        !WinHttpCrackUrl(profile.url.c_str(), 0, 0, &url) || !url.dwHostNameLength ||
        url.dwUserNameLength || url.dwPasswordLength || url.dwExtraInfoLength ||
        (url.nScheme != INTERNET_SCHEME_HTTP && url.nScheme != INTERNET_SCHEME_HTTPS))
        throw Error{L"Immich 서버의 HTTP 또는 HTTPS 주소를 확인하세요."};
    if (!login && (profile.key.empty() || profile.key.size() > 1024 ||
                   std::any_of(profile.key.begin(), profile.key.end(), [](wchar_t c) { return c <= 32 || c > 126; })))
        throw Error{L"Immich API 키를 확인하세요."};
    if ((login || profile.session) && url.nScheme != INTERNET_SCHEME_HTTPS)
        throw Error{L"Immich 계정 로그인에는 HTTPS 주소가 필요합니다."};
    std::wstring base(url.lpszUrlPath ? url.lpszUrlPath : L"", url.dwUrlPathLength);
    while (!base.empty() && base.back() == L'/') base.pop_back();
    if (!base.ends_with(L"/api")) base += L"/api";
    return {{url.lpszHostName, url.dwHostNameLength}, std::move(base), url.nPort,
            url.nScheme == INTERNET_SCHEME_HTTPS};
}

fs::path data_directory() {
    PWSTR folder = nullptr;
    const auto status = SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &folder);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(folder, CoTaskMemFree);
    if (FAILED(status) || !folder) throw Error{L"내 문서의 FW3 데이터 폴더를 찾을 수 없습니다."};
    return fs::path(folder) / L"FW3 Data" / L"FW3 ImageView" / L"Immich";
}

class ProfileLock {
    FileHandle mutex;
public:
    explicit ProfileLock(const wchar_t* name = L"Local\\FW3.ImageView.Immich.Profile", DWORD timeout = 3000)
        : mutex(CreateMutexW(nullptr, FALSE, name)) {
        const auto wait = mutex ? WaitForSingleObject(mutex.value, timeout) : WAIT_FAILED;
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) throw Error{L"Immich 설정을 잠글 수 없습니다."};
    }
    ~ProfileLock() { ReleaseMutex(mutex.value); }
};

uint64_t file_ticks(FILETIME value) {
    return (uint64_t(value.dwHighDateTime) << 32) | value.dwLowDateTime;
}

std::wstring cache_namespace(const Profile& profile) {
    auto identity = profile.url + L'\n' + (profile.session ? L"S" : L"K") + profile.key;
    BYTE hash[32]{};
    DWORD size = sizeof(hash);
    const bool hashed = CryptHashCertificate2(L"SHA256", 0, nullptr, reinterpret_cast<const BYTE*>(identity.data()),
        static_cast<DWORD>(identity.size() * sizeof(wchar_t)), hash, &size) != FALSE;
    SecureZeroMemory(identity.data(), identity.size() * sizeof(wchar_t));
    if (!hashed || size != sizeof(hash)) return {};
    constexpr wchar_t digits[] = L"0123456789abcdef";
    std::wstring result;
    for (const auto byte : hash) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

fs::path cache_file(std::wstring_view scope, std::wstring_view id, std::wstring_view suffix) {
    if (scope.empty() || !valid_id(id)) return {};
    try {
        static const auto directory = data_directory() / L"Cache";
        return directory / (std::wstring(scope) + L"-" + std::wstring(id) + std::wstring(suffix));
    }
    catch (...) { return {}; }
}

HANDLE open_cached(const fs::path& path, uint64_t limit, DWORD* length = nullptr) {
    if (path.empty()) return nullptr;
    const auto file = CreateFileW(long_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    LARGE_INTEGER size{};
    FILETIME written{}, now{};
    GetSystemTimeAsFileTime(&now);
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || uint64_t(size.QuadPart) > limit ||
        !GetFileTime(file, nullptr, nullptr, &written) || file_ticks(now) > file_ticks(written) + cacheLifetime) {
        CloseHandle(file);
        return nullptr;
    }
    if (length) *length = static_cast<DWORD>(size.QuadPart);
    return file;
}

bool make_cache_room(const fs::path& path, uint64_t bytes) {
    struct Entry { std::wstring name; uint64_t bytes, time; };
    const auto directory = path.parent_path();
    WIN32_FIND_DATAW row{};
    const auto find = FindFirstFileExW(long_path(directory / L"*").c_str(), FindExInfoBasic, &row,
                                      FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    struct Find { HANDLE handle; ~Find() { FindClose(handle); } } close{find};
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    std::vector<Entry> files;
    uint64_t total = 0;
    do {
        const std::wstring_view name(row.cFileName);
        if ((row.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            name.size() < 103 || name[64] != L'-' ||
            name.substr(0, 64).find_first_not_of(L"0123456789abcdef") != std::wstring_view::npos ||
            !valid_id(name.substr(65, 36))) continue;
        const auto suffix = name.substr(101);
        if (suffix != L".tile" && suffix != L".preview" && suffix != L".original" &&
            !suffix.starts_with(L".original.")) continue;
        const auto time = file_ticks(row.ftLastWriteTime);
        if (file_ticks(now) > time + cacheLifetime && DeleteFileW(long_path(directory / name).c_str())) continue;
        const uint64_t size = (uint64_t(row.nFileSizeHigh) << 32) | row.nFileSizeLow;
        total += size;
        files.push_back({std::wstring(name), size, time});
    } while (FindNextFileW(find, &row));
    if (GetLastError() != ERROR_NO_MORE_FILES) return false;
    size_t count = files.size();
    if (total + bytes <= cacheLimit && count < cacheFiles) return true;
    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) { return a.time < b.time; });
    for (const auto& entry : files) {
        if (DeleteFileW(long_path(directory / entry.name).c_str())) {
            total -= entry.bytes;
            --count;
            if (total + bytes <= cacheLimit && count < cacheFiles) return true;
        }
    }
    return false;
}

std::wstring unique_name() {
    GUID guid{};
    wchar_t value[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, value, static_cast<int>(std::size(value))))
        throw Error{L"임시 파일 이름을 만들 수 없습니다."};
    return {value + 1, 36};
}

void write_bytes(HANDLE file, std::span<const unsigned char> bytes) {
    DWORD count = 0;
    if (!WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) || count != bytes.size())
        throw Error{L"파일에 쓸 수 없습니다. 경로, 권한 및 여유 공간을 확인하세요."};
}

struct StagingFile {
    fs::path path;
    FileHandle file;
    explicit StagingFile(const fs::path& directory) : path(directory / (L".fw3-immich-" + unique_name())) {
        file.reset(CreateFileW(long_path(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!file) throw Error{L"저장 위치에 임시 파일을 만들 수 없습니다."};
    }
    ~StagingFile() {
        file.reset();
        DeleteFileW(long_path(path).c_str());
    }
    void commit(const fs::path& destination, bool replace) {
        if (!FlushFileBuffers(file.value)) throw Error{L"파일 저장을 완료할 수 없습니다."};
        file.reset();
        if (!MoveFileExW(long_path(path).c_str(), long_path(destination).c_str(),
                         replace ? MOVEFILE_REPLACE_EXISTING : 0))
            throw Error{L"파일을 저장할 수 없습니다. 파일 이름과 덮어쓰기 권한을 확인하세요."};
    }
};

void ensure_running(const Cancel& canceled) {
    if (canceled && canceled()) throw Error{L"Immich 요청이 취소되었습니다."};
}

[[noreturn]] void transport_error(DWORD error = GetLastError()) {
    switch (error) {
    case ERROR_WINHTTP_TIMEOUT: throw Error{L"Immich 서버의 응답 시간이 초과되었습니다."};
    case ERROR_WINHTTP_SECURE_FAILURE: throw Error{L"Immich HTTPS 인증서를 확인하세요."};
    default: throw Error{L"Immich 서버와 통신할 수 없습니다. 서버 주소와 네트워크를 확인하세요."};
    }
}

class HttpRequest {
    struct State {
        std::atomic<unsigned> references{1};
        FileHandle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
        std::atomic<DWORD> error{0}, count{0};
        std::wstring headers;
        std::array<unsigned char, 64 * 1024> bytes;

        void release() { if (references.fetch_sub(1) == 1) delete this; }
        static void CALLBACK status(HINTERNET, DWORD_PTR context, DWORD event, void* info, DWORD length) noexcept {
            auto* state = reinterpret_cast<State*>(context);
            if (!state) return;
            switch (event) {
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: state->release(); return;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                state->error = static_cast<DWORD>(static_cast<WINHTTP_ASYNC_RESULT*>(info)->dwError);
                break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: state->count = length; break;
            case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE: state->count = *static_cast<DWORD*>(info); break;
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: break;
            default: return;
            }
            SetEvent(state->event.value);
        }
    };
    std::unique_ptr<State, decltype([](State* state) { state->release(); })> state{new State};
    Internet handle;
    const Cancel& canceled;

    void wait(BOOL started) const {
        if (!started && GetLastError() != ERROR_IO_PENDING) transport_error();
        for (;;) {
            ensure_running(canceled);
            const auto result = WaitForSingleObject(state->event.value, canceled ? 25 : INFINITE);
            if (result == WAIT_OBJECT_0) break;
            if (result != WAIT_TIMEOUT) transport_error();
        }
        if (const auto error = state->error.load()) transport_error(error);
    }
public:
    HttpRequest(HINTERNET server, const wchar_t* method, const std::wstring& route, bool secure, const Cancel& cancel)
        : handle(WinHttpOpenRequest(server, method, route.c_str(), nullptr, WINHTTP_NO_REFERER,
                                    WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0),
                 WinHttpCloseHandle), canceled(cancel) {
        DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(state.get());
        if (!state->event || !handle ||
            !WinHttpSetOption(handle.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
            !WinHttpSetOption(handle.get(), WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) ||
            WinHttpSetStatusCallback(handle.get(), State::status, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                                    WINHTTP_CALLBACK_FLAG_HANDLES, 0) == WINHTTP_INVALID_STATUS_CALLBACK)
            transport_error();
        // WinHTTP retains the buffers until its final handle-closing callback, including on cancellation.
        ++state->references;
    }

    void send(std::wstring headers, DWORD length) {
        state->headers = std::move(headers);
        wait(WinHttpSendRequest(handle.get(), state->headers.c_str(), DWORD(-1), nullptr, 0, length,
                                reinterpret_cast<DWORD_PTR>(state.get())));
    }
    void write(std::span<const unsigned char> bytes) {
        ensure_running(canceled);
        if (bytes.size() > state->bytes.size()) throw Error{L"Immich 요청 데이터가 너무 큽니다."};
        std::copy(bytes.begin(), bytes.end(), state->bytes.begin());
        wait(WinHttpWriteData(handle.get(), state->bytes.data(), static_cast<DWORD>(bytes.size()), nullptr));
        if (state->count != bytes.size()) transport_error(ERROR_WRITE_FAULT);
    }
    DWORD receive() {
        ensure_running(canceled);
        wait(WinHttpReceiveResponse(handle.get(), nullptr));
        DWORD code{}, size = sizeof(code);
        if (!WinHttpQueryHeaders(handle.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 nullptr, &code, &size, nullptr)) transport_error();
        return code;
    }
    std::optional<uint64_t> content_length() const {
        wchar_t header[32]{};
        DWORD size = sizeof(header);
        if (!WinHttpQueryHeaders(handle.get(), WINHTTP_QUERY_CONTENT_LENGTH, nullptr, header, &size, nullptr)) {
            if (GetLastError() == ERROR_WINHTTP_HEADER_NOT_FOUND) return {};
            transport_error();
        }
        wchar_t* end = nullptr;
        errno = 0;
        const auto length = std::wcstoull(header, &end, 10);
        if (errno || end == header || *end || header[0] < L'0' || header[0] > L'9')
            throw Error{L"Immich 서버가 올바르지 않은 파일 크기를 반환했습니다."};
        return length;
    }
    std::span<const unsigned char> read() {
        ensure_running(canceled);
        wait(WinHttpReadData(handle.get(), state->bytes.data(), static_cast<DWORD>(state->bytes.size()), nullptr));
        return {state->bytes.data(), state->count.load()};
    }
};

std::wstring string(const JsonObject& object, std::wstring_view key) {
    const auto value = object.TryLookup(winrt::hstring(key));
    return value && value.ValueType() == JsonValueType::String ? std::wstring(value.GetString()) : std::wstring{};
}

bool boolean(const JsonObject& object, std::wstring_view key) {
    const auto value = object.TryLookup(winrt::hstring(key));
    return value && value.ValueType() == JsonValueType::Boolean && value.GetBoolean();
}

Asset asset(const JsonObject& object) {
    Asset result{string(object, L"id"), string(object, L"originalFileName"), string(object, L"localDateTime"),
                 boolean(object, L"isFavorite")};
    if (!valid_id(result.id)) throw Error{L"Immich 서버가 잘못된 사진 ID를 반환했습니다."};
    if (result.date.empty()) result.date = string(object, L"fileCreatedAt");
    if (result.name.empty()) result.name = result.id;
    return result;
}

JsonObject object(const winrt::hstring& json) {
    JsonObject result;
    if (!JsonObject::TryParse(json, result)) throw Error{L"Immich 서버 응답 형식이 올바르지 않습니다."};
    return result;
}

void set(JsonObject& target, std::wstring_view key, std::wstring_view value) {
    if (!value.empty()) target.SetNamedValue(winrt::hstring(key), JsonValue::CreateStringValue(winrt::hstring(value)));
}

JsonArray identifiers(const std::wstring& id) {
    if (!valid_id(id)) throw Error{L"Immich ID가 올바르지 않습니다."};
    JsonArray ids;
    ids.Append(JsonValue::CreateStringValue(id));
    return ids;
}

void set_filter(JsonObject& filter, std::wstring_view name, std::wstring_view op, std::wstring_view value) {
    if (value.empty()) return;
    JsonObject condition;
    set(condition, op, value);
    filter.SetNamedValue(winrt::hstring(name), condition);
}

void set_id_filter(JsonObject& filter, const wchar_t* name, const std::wstring& id) {
    if (id.empty()) return;
    JsonObject condition;
    condition.SetNamedValue(L"any", identifiers(id));
    filter.SetNamedValue(name, condition);
}

std::wstring query_parameter(std::wstring_view value) {
    std::wstring result;
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    for (const unsigned char c : winrt::to_string(value)) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~') result += c;
        else {
            result += L'%';
            result += hex[c >> 4];
            result += hex[c & 15];
        }
    }
    return result;
}

std::wstring asset_route(std::wstring_view id) {
    if (!valid_id(id)) throw Error{L"Immich 사진 ID가 올바르지 않습니다."};
    return L"/assets/" + std::wstring(id);
}

std::string iso_time(const FILETIME& value) {
    SYSTEMTIME time{};
    if (!FileTimeToSystemTime(&value, &time)) throw Error{L"사진의 파일 날짜를 읽을 수 없습니다."};
    char buffer[32]{};
    sprintf_s(buffer, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", time.wYear, time.wMonth, time.wDay,
              time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
    return buffer;
}
}

struct Client::Connection {
    Apartment apartment;
    Endpoint target;
    std::wstring authorization;
    std::wstring cacheScope;
    bool authenticating;
    Internet session{nullptr, WinHttpCloseHandle}, server{nullptr, WinHttpCloseHandle};

    explicit Connection(const Profile& profile, bool login = false)
        : target(endpoint(profile, login)),
          authorization(login ? L"" : (profile.session ? L"Authorization: Bearer " : L"x-api-key: ") + profile.key + L"\r\n"),
          cacheScope(login ? std::wstring{} : cache_namespace(profile)), authenticating(login) {
        if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE)
            throw Error{L"Windows JSON 런타임을 초기화할 수 없습니다."};
    }

    // Cached tiles and previews do not need a WinHTTP session.
    void connect() {
        if (server) return;
        session.reset(WinHttpOpen(L"FW3 ImageView", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC));
        if (!session || !WinHttpSetTimeouts(session.get(), 3000, 5000, 5000, 5000)) transport_error();
        server.reset(WinHttpConnect(session.get(), target.host.c_str(), target.port, 0));
        if (!server) transport_error();
    }

    fs::path cached(std::wstring_view id, std::wstring_view suffix) const {
        return cache_file(cacheScope, id, suffix);
    }

    using Send = std::function<void(HttpRequest&)>;
    void request(const wchar_t* method, const std::wstring& route, const std::wstring& headers,
                 DWORD length, const Send& send, const Write& write, const Cancel& canceled) {
        ensure_running(canceled);
        connect();
        HttpRequest request(server.get(), method, target.base + route, target.secure, canceled);
        request.send(authorization + headers, length);
        if (send) send(request);
        const auto code = request.receive();
        if (authenticating && (code == 400 || code == 401))
            throw Error{L"Immich 로그인에 실패했습니다. 이메일과 비밀번호를 확인하세요."};
        if (code == 401 && route == L"/auth/logout") return;
        if (code == 401) throw Error{L"Immich 인증이 만료되었거나 유효하지 않습니다. 다시 연결하세요."};
        if (code == 403) throw Error{L"이 작업의 Immich API 권한이 없습니다."};
        if (code == 404) throw Error{L"Immich에서 요청한 항목을 찾을 수 없습니다. 서버 주소와 버전을 확인하세요."};
        if (code == 429) throw Error{L"Immich 서버 요청이 너무 많습니다. 잠시 후 다시 시도하세요."};
        if (code >= 300 && code < 400) throw Error{L"Immich 서버가 다른 주소로 이동을 요청했습니다. 최종 주소를 등록하세요."};
        if (code < 200 || code >= 300) throw Error{L"Immich 서버가 요청을 처리하지 못했습니다."};
        const auto expected = request.content_length();
        uint64_t received = 0;
        for (;;) {
            const auto bytes = request.read();
            if (bytes.empty()) break;
            received += bytes.size();
            if (expected && received > *expected) throw Error{L"Immich 응답 크기가 맞지 않습니다."};
            write(bytes);
        }
        if (expected && received != *expected) throw Error{L"Immich 응답이 완료되기 전에 연결이 끊겼습니다."};
    }

    winrt::hstring json(const wchar_t* method, const std::wstring& route, std::string body,
                        const Cancel& canceled, const std::wstring& headers = {}, DWORD size = 0,
                        const Send& stream = {}) {
        std::string response;
        const Send send = body.empty() ? stream : Send([&](HttpRequest& request) {
            request.write({reinterpret_cast<const unsigned char*>(body.data()), body.size()});
        });
        request(method, route, body.empty() ? headers : L"Content-Type: application/json\r\n",
                body.empty() ? size : static_cast<DWORD>(body.size()), send,
                [&](std::span<const unsigned char> bytes) {
                    if (bytes.size() > jsonLimit - response.size()) throw Error{L"Immich 응답이 너무 큽니다."};
                    response.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                }, canceled);
        return winrt::to_hstring(response);
    }
};

std::optional<Profile> load_profile() {
    FileHandle input(CreateFileW(long_path(data_directory() / L"profile.dat").c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!input) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) return {};
        throw Error{L"Immich 설정을 읽을 수 없습니다."};
    }
    std::array<unsigned char, 16384> buffer;
    DWORD count{};
    if (!ReadFile(input.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) ||
        !count || count == buffer.size()) throw Error{L"Immich 설정 파일을 읽을 수 없습니다."};
    DATA_BLOB encrypted{count, buffer.data()}, clear{};
    if (!CryptUnprotectData(&encrypted, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear))
        throw Error{L"Immich 설정을 복호화할 수 없습니다. API 키를 다시 등록하세요."};
    const std::unique_ptr<void, decltype(&LocalFree)> owner(clear.pbData, LocalFree);
    if (clear.cbData % sizeof(wchar_t)) throw Error{L"Immich 설정 형식이 올바르지 않습니다."};
    const std::wstring_view value(reinterpret_cast<wchar_t*>(clear.pbData), clear.cbData / sizeof(wchar_t));
    const auto split = value.find(L'\n');
    if (split == value.npos) throw Error{L"Immich 설정 형식이 올바르지 않습니다."};
    const auto suffix = value.find(L'\n', split + 1);
    const bool session = suffix != value.npos && value.substr(suffix + 1) == L"session";
    if (suffix != value.npos && !session) throw Error{L"Immich 설정 형식이 올바르지 않습니다."};
    Profile profile{std::wstring(value.substr(0, split)), std::wstring(value.substr(split + 1, suffix == value.npos ?
        value.npos : suffix - split - 1)), session};
    SecureZeroMemory(clear.pbData, clear.cbData);
    (void)endpoint(profile);
    return profile;
}

std::wstring environment(const wchar_t* name) {
    const auto size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    const auto count = GetEnvironmentVariableW(name, value.data(), size);
    if (!count || count >= size) return {};
    value.resize(count);
    return value;
}

std::optional<Profile> active_profile() {
    auto url = environment(L"IMMICH_INSTANCE_URL");
    auto key = environment(L"IMMICH_API_KEY");
    if (url.empty() || key.empty()) return load_profile();
    return Profile{std::move(url), std::move(key)};
}

std::wstring suggested_server() {
    auto server = environment(L"IMMICH_INSTANCE_URL");
    if (!server.empty()) return server;
    FileHandle input(CreateFileW(long_path(data_directory() / L"server.txt").c_str(), GENERIC_READ, FILE_SHARE_READ,
                                 nullptr, OPEN_EXISTING, 0, nullptr));
    if (!input) return {};
    std::array<char, 2048> bytes{};
    DWORD count{};
    if (!ReadFile(input.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) ||
        !count || count == bytes.size()) return {};
    server = winrt::to_hstring(std::string_view(bytes.data(), count));
    while (server.ends_with(L'\r') || server.ends_with(L'\n')) server.pop_back();
    return server;
}

void store_profile(const Profile& profile) {
    (void)endpoint(profile);
    auto value = profile.url + L"\n" + profile.key + (profile.session ? L"\nsession" : L"");
    DATA_BLOB clear{static_cast<DWORD>(value.size() * sizeof(wchar_t)),
                    reinterpret_cast<unsigned char*>(value.data())}, encrypted{};
    const auto result = CryptProtectData(&clear, L"FW3 ImageView Immich", nullptr, nullptr, nullptr,
                                         CRYPTPROTECT_UI_FORBIDDEN, &encrypted);
    SecureZeroMemory(value.data(), clear.cbData);
    if (!result) throw Error{L"Windows에서 Immich 설정을 암호화할 수 없습니다."};
    const std::unique_ptr<void, decltype(&LocalFree)> owner(encrypted.pbData, LocalFree);
    const ProfileLock lock;
    const auto directory = data_directory();
    fs::create_directories(directory);
    StagingFile file(directory);
    write_bytes(file.file.value, {encrypted.pbData, encrypted.cbData});
    file.commit(directory / L"profile.dat", true);
}

void forget_profile(const Profile& profile) {
    const ProfileLock lock;
    const auto saved = load_profile();
    if (!saved || saved->url != profile.url || saved->key != profile.key || saved->session != profile.session) return;
    const auto path = long_path(data_directory() / L"profile.dat");
    if (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND)
        throw Error{L"저장된 Immich 연결을 지울 수 없습니다."};
}

bool valid_id(std::wstring_view id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const wchar_t c = id[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != L'-') return false;
        } else if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) return false;
    }
    return true;
}

bool valid_date(std::wstring_view date) {
    if (date.size() != 10 || date[4] != L'-' || date[7] != L'-') return false;
    for (size_t i = 0; i < date.size(); ++i)
        if (i != 4 && i != 7 && (date[i] < L'0' || date[i] > L'9')) return false;
    const auto part = [&](size_t start, size_t count) {
        unsigned value = 0;
        for (size_t i = start; i < start + count; ++i) value = value * 10 + date[i] - L'0';
        return value;
    };
    return std::chrono::year_month_day(std::chrono::year(part(0, 4)), std::chrono::month(part(5, 2)),
                                       std::chrono::day(part(8, 2))).ok() && part(0, 4) > 0;
}

fs::path suggested_name(std::wstring_view name) {
    std::wstring safe(name.substr(0, 180));
    for (auto& c : safe) if (c < 32 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos) c = L'_';
    while (!safe.empty() && (safe.back() == L' ' || safe.back() == L'.')) safe.pop_back();
    if (safe.empty()) return L"Immich";
    const auto first = safe.substr(0, safe.find(L'.'));
    if (_wcsicmp(first.c_str(), L"CON") == 0 || _wcsicmp(first.c_str(), L"PRN") == 0 ||
        _wcsicmp(first.c_str(), L"AUX") == 0 || _wcsicmp(first.c_str(), L"NUL") == 0 ||
        (first.size() == 4 && (_wcsnicmp(first.c_str(), L"COM", 3) == 0 || _wcsnicmp(first.c_str(), L"LPT", 3) == 0)))
        safe.insert(safe.begin(), L'_');
    return safe;
}

Client::Client(const Profile& profile) : connection(std::make_unique<Connection>(profile)) {}
Client::~Client() = default;

Profile Client::login(const Credentials& credentials, const Cancel& canceled) {
    Profile profile{credentials.url, {}, true};
    Connection connection(profile, true);
    JsonObject body;
    set(body, L"email", credentials.email);
    set(body, L"password", credentials.password);
    const auto result = object(connection.json(L"POST", L"/auth/login", winrt::to_string(body.Stringify()), canceled));
    profile.key = string(result, L"accessToken");
    (void)endpoint(profile);
    return profile;
}

void Client::logout(const Cancel& canceled) {
    (void)connection->json(L"POST", L"/auth/logout", {}, canceled);
}

void Client::check(const Cancel& canceled) {
    const auto version = object(connection->json(L"GET", L"/server/version", {}, canceled));
    if (!version.HasKey(L"major")) throw Error{L"Immich 서버 버전을 확인할 수 없습니다."};
    (void)photos({}, 1, canceled);
}

std::vector<Album> Client::albums(const Cancel& canceled) {
    JsonArray array;
    if (!JsonArray::TryParse(connection->json(L"GET", L"/albums", {}, canceled), array))
        throw Error{L"Immich 앨범 목록을 읽을 수 없습니다."};
    std::vector<Album> result;
    for (const auto& item : array) {
        const auto row = item.GetObject();
        Album entry{string(row, L"id"), string(row, L"albumName"), string(row, L"albumThumbnailAssetId")};
        if (const auto count = row.TryLookup(L"assetCount"); count && count.ValueType() == JsonValueType::Number) {
            const auto value = count.GetNumber();
            if (value >= 0 && value <= UINT32_MAX) entry.count = static_cast<size_t>(value);
        }
        if (valid_id(entry.id)) result.push_back(std::move(entry));
    }
    return result;
}

std::optional<std::wstring> Client::find_person(std::wstring_view name, const Cancel& canceled) {
    JsonArray people;
    if (!JsonArray::TryParse(connection->json(L"GET", L"/search/person?name=" + query_parameter(name), {}, canceled), people))
        throw Error{L"Immich 인물 검색 결과를 읽을 수 없습니다."};
    std::wstring candidate, exact;
    size_t matches = 0, exactMatches = 0;
    for (const auto& row : people) {
        const auto entry = row.GetObject();
        auto id = string(entry, L"id");
        if (!valid_id(id)) continue;
        ++matches;
        candidate = id;
        const auto found = string(entry, L"name");
        if (CompareStringOrdinal(found.data(), static_cast<int>(found.size()), name.data(),
                                 static_cast<int>(name.size()), TRUE) == CSTR_EQUAL) {
            ++exactMatches;
            exact = std::move(id);
        }
    }
    if (exactMatches == 1) return exact;
    if (matches == 1) return candidate;
    if (matches > 1) throw Error{L"여러 인물이 검색되었습니다. Immich에 등록된 인물 이름을 정확히 입력하세요."};
    return {};
}

Page Client::photos(const Query& query, unsigned page, const Cancel& canceled, std::wstring_view cursor) {
    if ((!query.from.empty() && !valid_date(query.from)) || (!query.through.empty() && !valid_date(query.through)) ||
        (!query.from.empty() && !query.through.empty() && query.from > query.through))
        throw Error{L"촬영 기간을 YYYY-MM-DD 형식으로 확인하세요."};
    JsonObject body;
    const auto from = query.from.empty() ? L"" : query.from + L"T00:00:00.000Z";
    const auto through = query.through.empty() ? L"" : query.through + L"T23:59:59.999Z";
    const bool smart = !query.smart.empty();
    const bool scopedAlbum = !query.album.empty();
    auto person = query.personId;
    if (person.empty() && !query.person.empty()) {
        auto found = find_person(query.person, canceled);
        if (!found) return {};
        person = std::move(*found);
    }
    body.SetNamedValue(L"size", JsonValue::CreateNumberValue(scopedAlbum && smart ? 250 : 100));
    if (smart) set(body, L"query", query.smart);
    if (scopedAlbum) {
        // The legacy top-level albumIds path rejects API-key clients in Immich 3.4.
        JsonObject filter;
        set_filter(filter, L"type", L"eq", L"IMAGE");
        if (!smart && !query.name.empty()) {
            std::wstring pattern = L"%";
            for (const wchar_t c : query.name) {
                if (c == L'%' || c == L'_' || c == L'\\') pattern += L'\\';
                pattern += c;
            }
            set_filter(filter, L"originalFileName", L"like", pattern + L'%');
        }
        set_filter(filter, L"city", L"eq", query.city);
        if (!from.empty() || !through.empty()) {
            JsonObject date;
            set(date, L"gte", from);
            set(date, L"lte", through);
            filter.SetNamedValue(L"takenAt", date);
        }
        if (query.favorites) {
            JsonObject favorite;
            favorite.SetNamedValue(L"eq", JsonValue::CreateBooleanValue(true));
            filter.SetNamedValue(L"isFavorite", favorite);
        }
        set_id_filter(filter, L"albumIds", query.album);
        set_id_filter(filter, L"personIds", person);
        body.SetNamedValue(L"filter", filter);
        if (!smart) {
            JsonObject order;
            set(order, L"field", L"localDateTime");
            set(order, L"direction", L"desc");
            body.SetNamedValue(L"orderBy", order);
            set(body, L"cursor", cursor);
        }
    } else {
        set(body, L"type", L"IMAGE");
        set(body, L"visibility", L"timeline");
        body.SetNamedValue(L"page", JsonValue::CreateNumberValue(page));
        if (!smart) {
            set(body, L"order", L"desc");
            set(body, L"originalFileName", query.name);
        }
        set(body, L"city", query.city);
        set(body, L"takenAfter", from);
        set(body, L"takenBefore", through);
        if (query.favorites) body.SetNamedValue(L"isFavorite", JsonValue::CreateBooleanValue(true));
        if (!person.empty()) body.SetNamedValue(L"personIds", identifiers(person));
    }
    const auto response = object(connection->json(L"POST", query.smart.empty() ? L"/search/metadata" : L"/search/smart",
                                                  winrt::to_string(body.Stringify()), canceled));
    const auto photos = response.GetNamedObject(L"assets");
    Page result;
    const auto next = photos.TryLookup(L"nextPage");
    double number = 0;
    if (next && next.ValueType() == JsonValueType::Number) number = next.GetNumber();
    if (next && next.ValueType() == JsonValueType::String) {
        const std::wstring value(next.GetString());
        if (!value.empty() && value.size() < 10 &&
            std::all_of(value.begin(), value.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
            number = std::wcstoul(value.c_str(), nullptr, 10);
    }
    if (number > page && number <= (std::numeric_limits<unsigned>::max)()) result.next = static_cast<unsigned>(number);
    if (scopedAlbum && !smart) {
        result.cursor = string(photos, L"nextCursor");
        if (!result.cursor.empty() && result.cursor != cursor && page < (std::numeric_limits<unsigned>::max)())
            result.next = page + 1;
    }
    for (const auto& item : photos.GetNamedArray(L"items")) result.items.push_back(asset(item.GetObject()));
    return result;
}

Asset Client::info(std::wstring_view id, const Cancel& canceled) {
    return asset(object(connection->json(L"GET", asset_route(id), {}, canceled)));
}

std::shared_ptr<Image> Client::preview(Decoder& decoder, std::wstring_view id, SIZE bounds,
                                       DecodeOptions options, const Cancel& canceled) {
    const bool tile = options.thumbnail;
    ensure_running(canceled);
    const auto path = connection->cached(id, tile ? L".tile" : L".preview");
    DWORD length{};
    if (const FileHandle cached(open_cached(path, previewLimit, &length)); cached) {
        auto bytes = std::make_unique_for_overwrite<unsigned char[]>(length);
        DWORD received{};
        if (ReadFile(cached.value, bytes.get(), length, &received, nullptr) && received == length) {
            Content content{std::move(bytes), length};
            try { return decoder.read({}, &content, bounds, options); }
            catch (const Error&) {} // Retry a damaged cache entry once, after releasing its handle.
        }
    }
    ensure_running(canceled);
    Content content;
    size_t capacity = 0;
    connection->request(L"GET", asset_route(id) + (tile ? L"/thumbnail?size=thumbnail" : L"/thumbnail?size=preview"),
        {}, 0, {}, [&](std::span<const unsigned char> bytes) {
            if (bytes.size() > previewLimit - content.size) throw Error{L"Immich 미리보기가 너무 큽니다."};
            const size_t needed = content.size + bytes.size();
            if (needed > capacity) {
                capacity = std::min<size_t>(previewLimit, std::max(needed, capacity * 2));
                auto storage = std::make_unique_for_overwrite<unsigned char[]>(capacity);
                if (content.size) std::memcpy(storage.get(), content.bytes.get(), content.size);
                content.bytes = std::move(storage);
            }
            std::memcpy(content.bytes.get() + content.size, bytes.data(), bytes.size());
            content.size = static_cast<DWORD>(needed);
        }, canceled);
    if (!content.size) throw Error{L"Immich 미리보기가 비어 있습니다."};
    ensure_running(canceled);
    auto decoded = decoder.read({}, &content, bounds, options);
    if (!decoded) return {};
    ensure_running(canceled);
    if (!path.empty()) {
        try {
            const ProfileLock lock(L"Local\\FW3.ImageView.Immich.Cache", 15);
            fs::create_directories(path.parent_path());
            if (make_cache_room(path, content.size)) {
                StagingFile file(path.parent_path());
                write_bytes(file.file.value, {content.bytes.get(), content.size});
                file.commit(path, true);
            }
        } catch (...) {} // The downloaded image is still usable if local caching fails.
    }
    return decoded;
}

void Client::original(std::wstring_view id, const Write& write, const Cancel& canceled) {
    connection->request(L"GET", asset_route(id) + L"/original", {}, 0, {}, write, canceled);
}

void Client::download(std::wstring_view id, const fs::path& file, bool replace, const Cancel& canceled) {
    const auto destination = fs::absolute(file);
    StagingFile temporary(destination.parent_path());
    bool received = false;
    original(id, [&](std::span<const unsigned char> bytes) {
        write_bytes(temporary.file.value, bytes);
        received = true;
    }, canceled);
    if (!received) throw Error{L"Immich 원본 파일이 비어 있습니다."};
    ensure_running(canceled);
    temporary.commit(destination, replace);
}

void Client::favorite(std::wstring_view id, bool enabled, const Cancel& canceled) {
    (void)connection->json(L"PUT", asset_route(id), enabled ? "{\"isFavorite\":true}" : "{\"isFavorite\":false}", canceled);
}

void Client::add_to_album(std::wstring_view id, std::wstring_view album, const Cancel& canceled) {
    if (!valid_id(album) || !valid_id(id)) throw Error{L"Immich 사진 또는 앨범 ID가 올바르지 않습니다."};
    const auto data = connection->json(L"PUT", L"/albums/" + std::wstring(album) + L"/assets",
                                       "{\"ids\":[\"" + winrt::to_string(id) + "\"]}", canceled);
    JsonArray results;
    if (!JsonArray::TryParse(data, results) || results.Size() != 1)
        throw Error{L"Immich 앨범 추가 결과를 확인할 수 없습니다."};
    const auto item = results.GetObjectAt(0);
    if (!boolean(item, L"success") && string(item, L"error") != L"duplicate")
        throw Error{L"Immich 앨범에 사진을 추가할 수 없습니다."};
}

Asset Client::upload(const fs::path& file, const Cancel& canceled) {
    if (!is_image(file.filename().native())) throw Error{L"ImageView에서 지원하는 이미지 파일을 선택하세요."};
    FileHandle input(CreateFileW(long_path(fs::absolute(file)).c_str(), GENERIC_READ, FILE_SHARE_READ,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!input || !GetFileInformationByHandle(input.value, &info)) throw Error{L"업로드할 파일을 읽을 수 없습니다."};
    const auto boundary = winrt::to_string(unique_name());
    const std::string separator = "--fw3-" + boundary;
    const auto field = [&](const char* name, const std::string& value) {
        return separator + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
    };
    const auto name = suggested_name(file.filename().native()).native();
    const auto head = field("fileCreatedAt", iso_time(info.ftCreationTime)) +
        field("fileModifiedAt", iso_time(info.ftLastWriteTime)) +
        field("filename", winrt::to_string(name)) +
        separator + "\r\nContent-Disposition: form-data; name=\"assetData\"; filename=\"" +
        winrt::to_string(name) + "\"\r\nContent-Type: application/octet-stream\r\n\r\n";
    const auto tail = "\r\n" + separator + "--\r\n";
    const auto length = uint64_t(info.nFileSizeLow) + head.size() + tail.size();
    if (info.nFileSizeHigh || !info.nFileSizeLow || length >= MAXDWORD)
        throw Error{L"이 파일 크기는 Immich 업로드에서 지원하지 않습니다."};
    const auto result = object(connection->json(L"POST", L"/assets", {}, canceled,
        L"Content-Type: multipart/form-data; boundary=fw3-" + std::wstring(winrt::to_hstring(boundary)) + L"\r\n",
        static_cast<DWORD>(length), [&](HttpRequest& request) {
            const auto send = [&](const std::string& text) {
                request.write({reinterpret_cast<const unsigned char*>(text.data()), text.size()});
            };
            send(head);
            std::array<unsigned char, 64 * 1024> buffer;
            DWORD remaining = info.nFileSizeLow;
            while (remaining) {
                ensure_running(canceled);
                DWORD read{};
                if (!ReadFile(input.value, buffer.data(), std::min(remaining, static_cast<DWORD>(buffer.size())), &read, nullptr) || !read)
                    throw Error{L"업로드 중 파일을 읽을 수 없습니다."};
                request.write({buffer.data(), read});
                remaining -= read;
            }
            send(tail);
        }));
    Asset uploaded{string(result, L"id"), name, {}, false};
    if (!valid_id(uploaded.id)) throw Error{L"Immich 업로드 결과를 확인할 수 없습니다."};
    return uploaded;
}

std::shared_ptr<Image> Original::load(Client& client, const Asset& asset, Decoder& decoder, SIZE bounds,
                                      DecodeOptions options, const Cancel& canceled) {
    ensure_running(canceled);
    const auto extension = suggested_name(asset.name).extension().native();
    const auto cached = client.connection->cached(asset.id, L".original" + extension);
    cached_.reset(open_cached(cached, originalCacheLimit));
    if (cached_) {
        path_ = cached;
        try { return decoder.read(path_, nullptr, bounds, options); }
        catch (const Error&) {
            path_.clear();
            cached_.reset();
        }
    }
    ensure_running(canceled);
    const auto directory = data_directory() / L"Temporary";
    fs::create_directories(directory);
    path_ = directory / (unique_name() + extension);
    client.download(asset.id, path_, false, canceled);
    auto decoded = decoder.read(path_, nullptr, bounds, options);
    if (!decoded) return {};
    ensure_running(canceled);
    try {
        std::error_code error;
        const auto bytes = fs::file_size(path_, error);
        if (cached.empty() || error || bytes > originalCacheLimit) return decoded;
        auto destination = cached;
        const ProfileLock lock(L"Local\\FW3.ImageView.Immich.Cache", 15);
        fs::create_directories(cached.parent_path());
        if (make_cache_room(cached, bytes) && MoveFileExW(long_path(path_).c_str(), long_path(cached).c_str(), MOVEFILE_REPLACE_EXISTING)) {
            path_.swap(destination);
            cached_.reset(open_cached(path_, originalCacheLimit));
        }
    } catch (...) {} // Keep using the downloaded temporary file.
    return decoded;
}

Original::~Original() { if (!cached_ && !path_.empty()) DeleteFileW(long_path(path_).c_str()); }
}
