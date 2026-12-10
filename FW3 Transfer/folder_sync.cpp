#include "folder_sync.hpp"
#include "remote_channel.hpp"
#include "sha256.hpp"

#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <system_error>
#include <thread>
#include <vector>

namespace fw3::transfer::folder_sync {
namespace {
using namespace std::chrono_literals;
using detail::Digest;
using detail::Wire;

constexpr std::uint64_t manifestLimit = 64 * 1024 * 1024;
constexpr std::size_t chunkSize = 128 * 1024;
constexpr unsigned maximumConnectionAttempts = 4;
constexpr std::wstring_view internalPrefix = L".fw3-sync-";

[[noreturn]] void fail(std::wstring message) { throw Error{std::move(message)}; }
void check_stop(std::stop_token stop) {
    if (stop.stop_requested()) throw Error{L"폴더 동기화를 일시 중지했습니다.", false, true};
}

struct NameOrder {
    using is_transparent = void;

    bool operator()(std::wstring_view a, std::wstring_view b) const {
        return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE)
            == CSTR_LESS_THAN;
    }
};

struct FileContent {
    std::uint64_t size{};
    Digest hash{};
    auto operator<=>(const FileContent&) const = default;
};

struct Entry {
    std::optional<FileContent> file;
    std::map<std::wstring, Entry, NameOrder> children;
    bool operator==(const Entry&) const = default;
};

class FileSources {
public:
    FileSources(const fs::path& root, const Entry& local) : root_(root), local_(local) {}

    std::optional<fs::path> find(const FileContent& file, std::stop_token stop) {
        if (!index_) {
            Index sources;
            collect(local_, root_, sources, stop);
            index_.emplace(std::move(sources));
        }
        const auto found = index_->files.find(file);
        if (found == index_->files.end()) return {};
        return index_->folders[found->second.folder] / found->second.name;
    }

private:
    struct Source {
        std::size_t folder;
        // The local manifest outlives the index and owns its file names.
        std::wstring_view name;
    };
    struct Index {
        std::map<FileContent, Source> files;
        std::vector<fs::path> folders;
    };

    static void collect(const Entry& entry, const fs::path& path, Index& sources, std::stop_token stop) {
        check_stop(stop);
        std::optional<std::size_t> folder;
        for (const auto& [name, child] : entry.children) {
            check_stop(stop);
            if (!child.file) {
                collect(child, path / name, sources, stop);
                continue;
            }
            const auto index = folder.value_or(sources.folders.size());
            if (sources.files.try_emplace(*child.file, Source{index, name}).second && !folder) {
                sources.folders.push_back(path);
                folder = index;
            }
        }
    }

    const fs::path& root_;
    const Entry& local_;
    std::optional<Index> index_;
};

bool internal_name(std::wstring_view name) {
    return name.size() >= internalPrefix.size() &&
        CompareStringOrdinal(name.data(), static_cast<int>(internalPrefix.size()), internalPrefix.data(),
                             static_cast<int>(internalPrefix.size()), TRUE) == CSTR_EQUAL;
}

class FolderWatch {
public:
    explicit FolderWatch(const fs::path& root) {
        const auto directory = CreateFileW(root.c_str(), FILE_LIST_DIRECTORY,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (directory == INVALID_HANDLE_VALUE || !event_) {
            if (directory != INVALID_HANDLE_VALUE) CloseHandle(directory);
            fail(L"동기화 폴더를 감시할 수 없습니다.");
        }
        directory_.reset(directory);
        arm();
    }

    ~FolderWatch() {
        if (pending_) {
            CancelIoEx(directory_.get(), &io_);
            DWORD ignored{};
            GetOverlappedResult(directory_.get(), &io_, &ignored, TRUE);
        }
    }

    HANDLE event() const { return event_.get(); }

    bool changed() {
        DWORD size{};
        if (!GetOverlappedResult(directory_.get(), &io_, &size, FALSE)) {
            const auto error = GetLastError();
            if (error == ERROR_IO_INCOMPLETE) return false;
            pending_ = false;
            if (error != ERROR_NOTIFY_ENUM_DIR) fail(L"동기화 폴더 감시가 중단되었습니다.");
            size = 0;
        }
        const bool rescan = !size || size > sizeof(records_) || has_user_changes(size);
        pending_ = false;
        arm();
        return rescan;
    }

private:
    bool has_user_changes(std::size_t size) const {
        constexpr auto header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
        std::size_t offset{};
        for (;;) {
            const auto remaining = size - offset;
            if (remaining < header || offset % sizeof(wchar_t)) return true;
            const auto* record = reinterpret_cast<const std::byte*>(records_.data()) + offset;
            DWORD length{}, next{};
            std::memcpy(&length, record + offsetof(FILE_NOTIFY_INFORMATION, FileNameLength), sizeof(length));
            std::memcpy(&next, record + offsetof(FILE_NOTIFY_INFORMATION, NextEntryOffset), sizeof(next));
            if (!length || length % sizeof(wchar_t) || length > remaining - header) return true;
            const std::wstring_view name(records_.data() + (offset + header) / sizeof(wchar_t), length / sizeof(wchar_t));
            if (!internal_name(name.substr(0, name.find(L'\\')))) return true;
            if (!next) return false;
            if (next < header + length || next >= remaining) return true;
            offset += next;
        }
    }

    void arm() {
        ResetEvent(event_.get());
        io_ = {};
        io_.hEvent = event_.get();
        constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                 FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
        if (!ReadDirectoryChangesW(directory_.get(), records_.data(), sizeof(records_), TRUE,
                                   filter, nullptr, &io_, nullptr) && GetLastError() != ERROR_IO_PENDING)
            fail(L"동기화 폴더를 감시할 수 없습니다.");
        pending_ = true;
    }

    std::unique_ptr<void, decltype(&CloseHandle)> event_{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    std::unique_ptr<void, decltype(&CloseHandle)> directory_{nullptr, CloseHandle};
    alignas(DWORD) std::array<wchar_t, 32 * 1024 / sizeof(wchar_t)> records_;
    OVERLAPPED io_{};
    bool pending_{};
};

bool token(std::string_view value) {
    return value.size() == 32 && value.find_first_not_of("0123456789abcdef") == value.npos;
}

fs::path checked_path(const fs::path& path, bool directory) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory)
        fail(L"동기화 경로가 변경되었거나 지원하지 않는 형식입니다.");
    return path;
}

bool within(const fs::path& parent, const fs::path& path) {
    auto it = path.begin();
    const NameOrder less;
    for (const auto& component : parent) {
        if (it == path.end() || less(component.native(), it->native()) || less(it->native(), component.native()))
            return false;
        ++it;
    }
    return true;
}

fs::path validate_root(const fs::path& data, const fs::path& folder) {
    const auto root = fs::absolute(folder).lexically_normal();
    const auto appData = fs::weakly_canonical(data);
    if (root == root.root_path() || root.native().starts_with(L"\\\\") ||
        within(root, appData) || within(appData, root))
        fail(L"앱 데이터나 드라이브 전체를 포함하지 않는 로컬 폴더를 선택하세요.");
    for (auto path = root; path != path.root_path(); path = path.parent_path()) checked_path(extended_path(path), true);
    return root;
}

Entry read_entry(const fs::path& path, std::stop_token stop, unsigned depth = 0) {
    check_stop(stop);
    if (depth > 128) fail(L"동기화 폴더의 하위 경로가 너무 깊습니다.");
    WIN32_FILE_ATTRIBUTE_DATA metadata{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &metadata) ||
        (metadata.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"동기화 폴더에서 경로 변경 또는 연결 폴더가 발견되었습니다.");
    Entry result;
    if (metadata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        visit_directory(path, [&](std::wstring_view name, std::uint32_t attributes, std::uint64_t size) {
            check_stop(stop);
            if (!depth && internal_name(name)) return;
            detail::validate_component(name);
            if (depth == 128) fail(L"동기화 폴더의 하위 경로가 너무 깊습니다.");
            if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
                fail(L"동기화 폴더에서 경로 변경 또는 연결 폴더가 발견되었습니다.");
            const auto child = path / name;
            auto item = attributes & FILE_ATTRIBUTE_DIRECTORY
                ? read_entry(child, stop, depth + 1) : Entry{FileContent{size, file_sha256(child, size, stop)}, {}};
            if (!result.children.emplace(name, std::move(item)).second)
                fail(L"동기화 폴더에 대소문자만 다른 이름이 있습니다.");
        });
    } else {
        const auto size = (static_cast<std::uint64_t>(metadata.nFileSizeHigh) << 32) | metadata.nFileSizeLow;
        result.file = FileContent{size, file_sha256(path, size, stop)};
    }
    return result;
}

std::array<char, 8> number(std::uint64_t value) {
    std::array<char, 8> bytes{};
    for (auto& byte : bytes) {
        byte = static_cast<char>(value & 0xff);
        value >>= 8;
    }
    return bytes;
}

std::uint64_t decode(std::span<const char> bytes) {
    std::uint64_t value{};
    for (auto it = bytes.rbegin(); it != bytes.rend(); ++it) value = (value << 8) | static_cast<unsigned char>(*it);
    return value;
}

std::uint64_t receive_number(Wire& wire) {
    std::array<char, 8> bytes{};
    wire.read(bytes);
    return decode(bytes);
}

void send_packet(Wire& wire, std::string_view value) {
    if (value.size() > manifestLimit) fail(L"동기화 목록이 너무 큽니다.");
    wire.write(number(value.size()));
    for (std::size_t offset = 0; offset < value.size(); offset += chunkSize)
        wire.write(value.substr(offset, chunkSize));
}

std::string receive_packet(Wire& wire) {
    const auto size = receive_number(wire);
    if (size > manifestLimit) fail(L"동기화 목록이 너무 큽니다.");
    std::string value(static_cast<std::size_t>(size), '\0');
    for (std::size_t offset = 0; offset < value.size(); offset += chunkSize)
        wire.read(std::span(value).subspan(offset, std::min(chunkSize, value.size() - offset)));
    return value;
}

template<class Write>
void serialize(const Entry& entry, std::stop_token stop, const Write& write) {
    check_stop(stop);
    const auto writeNumber = [&](std::uint64_t size) { write(number(size)); };
    if (entry.file) {
        write(std::string_view("F"));
        writeNumber(entry.file->size);
        write(entry.file->hash);
    } else {
        write(std::string_view("D"));
        writeNumber(entry.children.size());
        for (const auto& [name, child] : entry.children) {
            const auto encoded = utf8(name);
            writeNumber(encoded.size());
            write(encoded);
            serialize(child, stop, write);
        }
    }
}

template<class Write>
void write_manifest(const Entry& root, std::stop_token stop, const Write& write) {
    std::size_t written{};
    serialize(root, stop, [&](std::span<const char> bytes) {
        if (bytes.size() > manifestLimit - written) fail(L"동기화 목록이 너무 큽니다.");
        written += bytes.size();
        write(bytes);
    });
}

std::string serialize(const Entry& root, std::stop_token stop) {
    std::string result;
    write_manifest(root, stop, [&](std::span<const char> bytes) { result.append(bytes.data(), bytes.size()); });
    return result;
}

Entry deserialize(std::string_view& data, std::stop_token stop, unsigned depth) {
    check_stop(stop);
    if (depth > 128) fail(L"동기화 목록 경로가 너무 깊습니다.");
    const auto take = [&](std::size_t size) {
        if (size > data.size()) fail(L"동기화 목록이 손상되었습니다.");
        const auto result = data.substr(0, size);
        data.remove_prefix(size);
        return result;
    };
    const auto type = take(1).front();
    const auto size = decode(take(8));
    Entry entry;
    if (type == 'F') {
        entry.file = FileContent{size};
        const auto hash = take(entry.file->hash.size());
        std::ranges::copy(hash, entry.file->hash.begin());
    } else {
        if (type != 'D' || size > data.size() / 18) fail(L"동기화 목록 형식이 올바르지 않습니다.");
        for (std::uint64_t i = 0; i < size; ++i) {
            const auto length = decode(take(8));
            if (length > 1020) fail(L"동기화 파일 이름이 너무 깁니다.");
            const auto path = detail::relative(take(static_cast<std::size_t>(length)));
            if (path.has_parent_path() || (!depth && internal_name(path.native())) ||
                !entry.children.emplace(path.native(), deserialize(data, stop, depth + 1)).second)
                fail(L"잘못되었거나 중복된 동기화 경로입니다.");
        }
    }
    return entry;
}

Entry read_manifest(std::string_view data, std::stop_token stop) {
    auto result = deserialize(data, stop, 0);
    if (!data.empty() || result.file) fail(L"동기화 폴더 목록 형식이 올바르지 않습니다.");
    return result;
}

const Entry* find(const Entry* directory, std::wstring_view name) {
    if (!directory || directory->file) return nullptr;
    const auto found = directory->children.find(name);
    return found == directory->children.end() ? nullptr : &found->second;
}

bool equal(const Entry* first, const Entry* second) {
    return first == second || (first && second && *first == *second);
}

Entry merge(const Entry* base, const Entry& local, const Entry& remote, std::stop_token stop) {
    Entry result;
    const Entry empty;
    const auto& localItems = local.file ? empty.children : local.children;
    const auto& remoteItems = remote.file ? empty.children : remote.children;
    const auto& baseItems = base && !base->file ? base->children : empty.children;
    std::array positions{localItems.begin(), remoteItems.begin(), baseItems.begin()};
    const std::array ends{localItems.end(), remoteItems.end(), baseItems.end()};
    const NameOrder less;
    for (;;) {
        const std::wstring* first{};
        for (std::size_t i = 0; i < positions.size(); ++i) {
            if (positions[i] != ends[i] && (!first || less(positions[i]->first, *first)))
                first = &positions[i]->first;
        }
        if (!first) break;
        check_stop(stop);
        std::array<const std::wstring*, 3> names{};
        std::array<const Entry*, 3> entries{};
        for (std::size_t i = 0; i < positions.size(); ++i) {
            if (positions[i] != ends[i] && !less(*first, positions[i]->first)) {
                names[i] = &positions[i]->first;
                entries[i] = &positions[i]->second;
                ++positions[i];
            }
        }
        const auto [left, right, previous] = entries;
        const auto [leftName, rightName, previousName] = names;
        const auto& name = leftName && rightName && previousName && *leftName == *previousName ? *rightName : *first;
        const bool leftUnchanged = equal(left, previous) && (right || !left || *leftName == *previousName);
        const bool rightUnchanged = equal(right, previous) && (left || !right || *rightName == *previousName);
        const Entry* winner = left;
        if (equal(left, right) || rightUnchanged) {
            winner = left;
        } else if (leftUnchanged || !left) {
            winner = right;
        } else if (right && !left->file && !right->file) {
            result.children.emplace_hint(result.children.end(), name, merge(previous, *left, *right, stop));
            continue;
        } else if (right) {
            for (unsigned id = 1; ; ++id) {
                const auto suffix = L" (FW3 충돌 " + std::to_wstring(id) + L")";
                auto stem = name.substr(0, 255 - suffix.size());
                if (IS_HIGH_SURROGATE(stem.back())) stem.pop_back();
                const auto conflict = stem + suffix;
                const auto* localConflict = find(&local, conflict);
                const auto* remoteConflict = find(&remote, conflict);
                if (equal(localConflict, right) || equal(remoteConflict, right)) break;
                if (!localConflict && !remoteConflict && !find(base, conflict) &&
                    result.children.emplace(conflict, *right).second) break;
            }
        }
        if (winner) result.children.emplace_hint(result.children.end(), name, *winner);
    }
    return result;
}

void safe_parents(const fs::path& root, const fs::path& path) {
    for (auto parent = path.parent_path(); parent != root; parent = parent.parent_path())
        checked_path(parent, true);
    checked_path(root, true);
}

struct CopyBuffer {
    std::unique_ptr<char[]> storage;
    std::span<char> chunk(std::uint64_t remaining) {
        if (!storage) storage = std::make_unique_for_overwrite<char[]>(chunkSize);
        return {storage.get(), static_cast<std::size_t>(std::min<std::uint64_t>(remaining, chunkSize))};
    }
};

std::span<char> read_chunk(HANDLE file, CopyBuffer& buffer, std::uint64_t remaining) {
    const auto chunk = buffer.chunk(remaining);
    DWORD read{};
    const auto size = static_cast<DWORD>(chunk.size());
    if (!ReadFile(file, chunk.data(), size, &read, nullptr) || read != size)
        fail(L"동기화 파일을 읽을 수 없습니다.");
    return chunk;
}

void add_file_prefix(Sha256& hash, HANDLE file, CopyBuffer& buffer, std::uint64_t length, std::stop_token stop) {
    while (length) {
        check_stop(stop);
        const auto chunk = read_chunk(file, buffer, length);
        hash.add(chunk);
        length -= chunk.size();
    }
}

struct ResumeRequest {
    std::uint64_t offset{};
    Digest prefix{};
};

void request_file(Wire& wire, const FileContent& file, const ResumeRequest& resume) {
    const auto size = number(file.size);
    const auto offset = number(resume.offset);
    std::array<char, 1 + 2 * sizeof(std::uint64_t) + 2 * Digest{}.size()> request;
    request.front() = 'F';
    auto end = std::ranges::copy(size, request.begin() + 1).out;
    end = std::ranges::copy(file.hash, end).out;
    end = std::ranges::copy(offset, end).out;
    if (resume.offset) end = std::ranges::copy(resume.prefix, end).out;
    wire.write({request.data(), static_cast<std::size_t>(end - request.begin())});
}

void stream_file(const fs::path& root, const fs::path& path, const FileContent& file,
                 const std::function<void(std::span<const char>)>& consume, CopyBuffer& buffer, std::stop_token stop,
                 const ResumeRequest& resume = {}) {
    safe_parents(root, path);
    checked_path(path, false);
    const auto before = fs::last_write_time(path);
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE) fail(L"동기화 파일을 열 수 없습니다.");
    struct Close { HANDLE file; ~Close() { CloseHandle(file); } } close{handle};
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    LARGE_INTEGER length{};
    if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
        (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        !GetFileSizeEx(handle, &length) || static_cast<std::uint64_t>(length.QuadPart) != file.size)
        fail(L"동기화 중 원본 파일이 바뀌었습니다.");
    std::uint64_t offset{};
    if (resume.offset) {
        Sha256 prefix;
        add_file_prefix(prefix, handle, buffer, resume.offset, stop);
        if (prefix.digest() == resume.prefix) {
            offset = resume.offset;
            consume(std::string_view("C"));
        } else {
            if (!SetFilePointerEx(handle, {}, nullptr, FILE_BEGIN)) fail(L"동기화 원본을 처음부터 읽을 수 없습니다.");
            consume(std::string_view("R"));
        }
    }
    while (offset < file.size) {
        check_stop(stop);
        const auto chunk = read_chunk(handle, buffer, file.size - offset);
        consume(chunk);
        offset += chunk.size();
    }
    if (fs::last_write_time(path) != before) fail(L"동기화 중 원본 파일이 바뀌었습니다.");
}

void fulfill(Wire& wire, const fs::path& root, FileSources& files, CopyBuffer& buffer, std::stop_token stop) {
    for (;;) {
        char command{};
        wire.read({&command, 1});
        if (command == 'E') return;
        if (command != 'F') fail(L"잘못된 동기화 파일 요청입니다.");
        FileContent file{receive_number(wire)};
        wire.read(file.hash);
        ResumeRequest resume{receive_number(wire)};
        if (resume.offset && resume.offset >= file.size) fail(L"동기화 이어받기 위치가 올바르지 않습니다.");
        if (resume.offset) wire.read(resume.prefix);
        const auto found = files.find(file, stop);
        if (!found) fail(L"동기화 목록에 없는 파일입니다.");
        stream_file(root, *found, file, wire.write, buffer, stop, resume);
    }
}

void flush_staged_file(const fs::path& path) {
    const auto raw = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) fail(L"동기화 임시 파일을 마무리할 수 없습니다.");
    const std::unique_ptr<void, decltype(&CloseHandle)> handle(raw, CloseHandle);
    if (!FlushFileBuffers(handle.get())) fail(L"동기화 임시 파일을 디스크에 기록할 수 없습니다.");
}

void materialize(Wire& wire, const fs::path& root, const Entry& entry, FileSources& files,
                 const fs::path& destination, CopyBuffer& buffer, std::stop_token stop) {
    check_stop(stop);
    if (!entry.file) {
        fs::create_directory(destination);
        checked_path(destination, true);
        for (const auto& [name, child] : entry.children)
            materialize(wire, root, child, files, destination / name, buffer, stop);
        return;
    }
    const auto& file = *entry.file;
    const auto raw = CreateFileW(destination.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                 FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    if (raw == INVALID_HANDLE_VALUE) fail(L"동기화 임시 파일을 열 수 없습니다.");
    const std::unique_ptr<void, decltype(&CloseHandle)> output(raw, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(raw) != FILE_TYPE_DISK || !GetFileInformationByHandle(raw, &info) || info.nNumberOfLinks != 1 ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        fail(L"동기화 임시 파일은 일반 파일이어야 합니다.");
    const auto size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (existed && size == file.size && file_sha256_handle(raw, file.size, stop) == file.hash) {
        if (!FlushFileBuffers(raw)) fail(L"동기화 임시 파일을 디스크에 기록할 수 없습니다.");
        return;
    }
    const auto reset = [raw] {
        if (!SetFilePointerEx(raw, {}, nullptr, FILE_BEGIN) || !SetEndOfFile(raw))
            fail(L"동기화 임시 파일을 초기화할 수 없습니다.");
    };
    const auto own = file.size ? files.find(file, stop) : std::nullopt;
    const auto partial = !own && size < file.size ? size : 0;
    if (existed && !partial) reset();
    std::uint64_t resumed{};
    std::optional<Sha256> hash(std::in_place);
    const auto write = [&](std::span<const char> bytes) {
        DWORD written{};
        if (!WriteFile(raw, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written != bytes.size())
            fail(L"동기화 임시 파일을 저장할 수 없습니다.");
        hash->add(bytes);
    };
    if (own) {
        stream_file(root, *own, file, write, buffer, stop);
    } else if (file.size) {
        ResumeRequest request{partial};
        if (partial) {
            add_file_prefix(*hash, raw, buffer, partial, stop);
            request.prefix = hash->digest_so_far();
        }
        request_file(wire, file, request);
        if (partial) {
            char response{};
            wire.read({&response, 1});
            if (response == 'C') resumed = partial;
            else if (response == 'R') {
                reset();
                hash.emplace();
            }
            else fail(L"동기화 이어받기 응답이 올바르지 않습니다.");
        }
        for (auto offset = resumed; offset < file.size;) {
            check_stop(stop);
            const auto bytes = buffer.chunk(file.size - offset);
            wire.read(bytes);
            write(bytes);
            offset += bytes.size();
        }
    }
    if (hash->digest() != file.hash)
        fail(L"동기화 파일의 SHA-256 검증에 실패했습니다.");
    check_stop(stop);
    if (!FlushFileBuffers(raw)) fail(L"동기화 임시 파일을 디스크에 기록할 수 없습니다.");
}

bool plain_directory(const fs::path& path) {
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

void remove_sync_tree(const fs::path& path, std::stop_token stop, std::error_code& error) {
    check_stop(stop);
    constexpr DWORD directoryFlags = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const auto result = GetLastError();
        if (result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND)
            error.assign(result, std::system_category());
        return;
    }
    if ((attributes & directoryFlags) == FILE_ATTRIBUTE_DIRECTORY) {
        const auto raw = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (raw == INVALID_HANDLE_VALUE) {
            error.assign(GetLastError(), std::system_category());
            return;
        }
        const std::unique_ptr<void, decltype(&CloseHandle)> directory(raw, CloseHandle);
        FILE_ATTRIBUTE_TAG_INFO info{};
        if (!GetFileInformationByHandleEx(raw, FileAttributeTagInfo, &info, sizeof(info))) {
            error.assign(GetLastError(), std::system_category());
            return;
        }
        if ((info.FileAttributes & directoryFlags) == FILE_ATTRIBUTE_DIRECTORY) {
            for (fs::directory_iterator entry(path, error), end; !error && entry != end; entry.increment(error)) {
                remove_sync_tree(entry->path(), stop, error);
                if (error) return;
            }
            if (error) return;
        }
    }
    check_stop(stop);
    fs::remove(path, error);
}

void clean_staging_directory(const fs::path& folder, std::stop_token stop) {
    if (!plain_directory(folder)) return;
    std::error_code ignored;
    remove_sync_tree(folder, stop, ignored);
}

fs::path prepare_staging(const fs::path& folder, std::string_view key, bool needed, std::stop_token stop) {
    check_stop(stop);
    const auto staging = folder / L"Staging";
    const auto target = staging / wide(key);
    if (needed) {
        fs::create_directories(staging);
        checked_path(staging, true);
    }
    if (plain_directory(staging)) {
        std::error_code error;
        fs::directory_iterator entry(staging, error), end;
        for (; !error && entry != end; entry.increment(error)) {
            check_stop(stop);
            if (needed && entry->path() == target) continue;
            const auto name = entry->path().filename().native();
            if (name.size() == 64 && name.find_first_not_of(L"0123456789abcdef") == name.npos)
                clean_staging_directory(entry->path(), stop);
        }
    }
    if (needed) {
        fs::create_directory(target);
        checked_path(target, true);
    }
    return target;
}

fs::path transaction_path(const Settings& settings) {
    return extended_path(settings.folder) / (std::wstring(internalPrefix) + wide(settings.generation));
}

class SyncLock {
public:
    explicit SyncLock(const fs::path& folder) {
        fs::create_directories(folder);
        const auto file = CreateFileW((folder / L"sync.lock").c_str(), GENERIC_WRITE, 0,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) fail(L"이미 이 기기에서 폴더를 동기화 중입니다.");
        handle_.reset(file);
    }
private:
    std::unique_ptr<void, decltype(&CloseHandle)> handle_{nullptr, CloseHandle};
};

DWORD CALLBACK progress(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD,
                        HANDLE, HANDLE, LPVOID token) {
    return static_cast<const std::stop_token*>(token)->stop_requested() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

void copy_verified(const fs::path& source, const fs::path& destination, const Entry& entry, std::stop_token stop) {
    check_stop(stop);
    if (!entry.file) {
        checked_path(source, true);
        fs::create_directory(destination);
        for (const auto& [name, child] : entry.children)
            copy_verified(source / name, destination / name, child, stop);
        return;
    }
    checked_path(source, false);
    if (!CopyFileExW(source.c_str(), destination.c_str(), progress, &stop, nullptr, COPY_FILE_FAIL_IF_EXISTS)) {
        check_stop(stop);
        fail(L"검증된 동기화 파일을 다른 드라이브로 옮길 수 없습니다.");
    }
    if (file_sha256(destination, entry.file->size, stop) != entry.file->hash)
        fail(L"복사된 동기화 항목이 일치하지 않습니다.");
    flush_staged_file(destination);
}

void discard_committed_transaction(const fs::path& transaction, std::stop_token stop) {
    // Keep the committed marker until the old and prepared copies are gone.
    for (const auto& path : {transaction / L"previous", transaction / L"prepared", transaction}) {
        std::error_code error;
        remove_sync_tree(path, stop, error);
        if (error) throw fs::filesystem_error("remove sync transaction", path, error);
    }
}

std::string entry_fingerprint(const Entry& entry, std::stop_token stop) {
    Sha256 hash;
    std::array<char, 32 * 1024> buffer;
    std::size_t used{};
    write_manifest(entry, stop, [&](std::span<const char> bytes) {
        if (bytes.size() > buffer.size() - used) {
            hash.add({buffer.data(), used});
            used = 0;
        }
        if (bytes.size() >= buffer.size()) {
            hash.add(bytes);
        } else {
            std::copy(bytes.begin(), bytes.end(), buffer.begin() + used);
            used += bytes.size();
        }
    });
    hash.add({buffer.data(), used});
    return detail::digest_hex(hash.digest());
}

bool matches_publication(const fs::path& transaction, const fs::path& backup, const fs::path& original,
                         std::stop_token stop) {
    const auto publication = transaction / L"publication";
    if (fs::exists(transaction / L"prepared") || !fs::exists(publication)) return false;
    constexpr auto fingerprintBytes = 2 * Digest{}.size();
    std::array<char, 2 * fingerprintBytes> fingerprints{};
    std::ifstream input(checked_path(publication, false), std::ios::binary);
    if (!input.read(fingerprints.data(), fingerprints.size()) || input.peek() != std::char_traits<char>::eof())
        return false;
    const std::string_view recorded(fingerprints.data(), fingerprints.size());
    try {
        return entry_fingerprint(read_entry(backup, stop, 1), stop) == recorded.substr(0, fingerprintBytes) &&
               entry_fingerprint(read_entry(original, stop, 1), stop) == recorded.substr(fingerprintBytes);
    } catch (const Error&) {
        check_stop(stop);
        return false;
    } catch (const fs::filesystem_error&) {
        return false;
    }
}

fs::path journal_component(const fs::path& path) {
    const auto item = checked_path(path, false);
    if (fs::file_size(item) > 1021) fail(L"동기화 복구 경로가 너무 깁니다.");
    std::ifstream journal(item, std::ios::binary);
    std::string name;
    if (!std::getline(journal, name)) fail(L"동기화 복구 경로를 읽을 수 없습니다.");
    auto relative = detail::relative(name);
    if (relative.has_parent_path() || internal_name(relative.native()))
        fail(L"동기화 복구 경로가 올바르지 않습니다.");
    return relative;
}

void recover(const Settings& settings, std::stop_token stop, const fs::path& reusable = {}) {
    const auto transaction = transaction_path(settings);
    if (!fs::exists(transaction)) return;
    checked_path(transaction, true);
    check_stop(stop);
    if (fs::exists(transaction / L"committed")) {
        discard_committed_transaction(transaction, stop);
        return;
    }
    const auto backup = transaction / L"previous";
    if (fs::exists(backup)) {
        const auto root = transaction.parent_path();
        const auto originalName = journal_component(transaction / L"item");
        const auto original = root / originalName;
        const auto destination = transaction / L"destination";
        if (fs::exists(destination)) {
            const auto latestName = journal_component(destination);
            const NameOrder less;
            if (less(originalName.native(), latestName.native()) || less(latestName.native(), originalName.native()))
                fail(L"동기화 복구 경로가 올바르지 않습니다.");
            if (matches_publication(transaction, backup, root / latestName, stop)) {
                write_durable_setting(transaction / L"committed", "1");
                discard_committed_transaction(transaction, stop);
                return;
            }
        }
        if (!MoveFileExW(backup.c_str(), original.c_str(), MOVEFILE_WRITE_THROUGH)) {
            if (!fs::exists(original)) fail(L"동기화 원본을 복구할 수 없습니다.");
            if (matches_publication(transaction, backup, original, stop)) {
                write_durable_setting(transaction / L"committed", "1");
                discard_committed_transaction(transaction, stop);
                return;
            }
            const auto saved = root / (L"FW3 동기화 복구 " + wide(detail::nonce()));
            if (!MoveFileExW(backup.c_str(), saved.c_str(), MOVEFILE_WRITE_THROUGH))
                fail(L"동기화 원본을 복구 파일로 보존할 수 없습니다.");
        }
    }
    if (!reusable.empty())
        MoveFileExW((transaction / L"prepared").c_str(), reusable.c_str(), MOVEFILE_WRITE_THROUGH);
    fs::remove_all(transaction);
}

struct Change {
    // Both input trees outlive the plan and stay unchanged through publication.
    const std::wstring* name;
    const Entry* previous;
    const Entry* desired;
    const std::wstring* previousName{};
    bool spellingOnly{};

    bool needs_staging() const { return desired && !spellingOnly; }
};
using Changes = std::vector<Change>;

void publish(const Settings& settings, const fs::path& staged, const Change& change, std::stop_token stop) {
    check_stop(stop);
    const auto& [name, previous, desired, previousName, spellingOnly] = change;
    const auto root = checked_path(extended_path(settings.folder), true);
    const auto& originalName = previousName ? *previousName : *name;
    const auto current = root / originalName;
    const auto transaction = transaction_path(settings);
    if (!fs::create_directory(transaction)) fail(L"동기화 작업을 먼저 복구해야 합니다.");
    bool movedFromStaging = false;
    try {
        write_durable_setting(transaction / L"item", utf8(originalName) + '\n');
        if (previous && change.needs_staging()) {
            if (originalName != *name) write_durable_setting(transaction / L"destination", utf8(*name) + '\n');
            const auto before = entry_fingerprint(*previous, stop);
            const auto after = entry_fingerprint(*desired, stop);
            write_durable_setting(transaction / L"publication", {before, after});
        }
        const bool exists = fs::exists(current);
        if (originalName != *name && exists) {
            WIN32_FIND_DATAW info{};
            const auto search = FindFirstFileW(current.c_str(), &info);
            if (search == INVALID_HANDLE_VALUE) fail(L"이름을 변경할 동기화 항목이 사라졌습니다.");
            FindClose(search);
            if (originalName != info.cFileName) fail(L"사용자가 수정한 파일이 있어 폴더 동기화를 다시 시작합니다.");
        }
        if (exists != bool(previous) || (exists && read_entry(current, stop, 1) != *previous))
            fail(L"사용자가 수정한 파일이 있어 폴더 동기화를 다시 시작합니다.");
        const auto prepared = transaction / L"prepared";
        if (change.needs_staging()) {
            movedFromStaging = MoveFileExW(staged.c_str(), prepared.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
            if (!movedFromStaging) {
                if (GetLastError() != ERROR_NOT_SAME_DEVICE) fail(L"검증된 동기화 항목을 준비할 수 없습니다.");
                copy_verified(staged, prepared, *desired, stop);
            } else {
                try {
                    if (read_entry(prepared, stop, 1) != *desired)
                        fail(L"동기화 임시 항목이 목록 또는 SHA-256과 일치하지 않습니다.");
                } catch (...) {
                    // Keep verified partial work on pause; discard a staging tree that cannot be verified.
                    if (!stop.stop_requested()) movedFromStaging = false;
                    throw;
                }
            }
        }
        check_stop(stop);
        const auto backup = transaction / L"previous";
        if (exists) {
            if (!MoveFileExW(current.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH))
                fail(L"동기화 원본을 임시 위치로 옮길 수 없습니다.");
            if (read_entry(backup, stop, 1) != *previous)
                fail(L"동기화 도중 수정한 항목이 있어 변경을 되돌립니다.");
        }
        check_stop(stop);
        // For a spelling-only rename, moving the original out of the journal preserves the file identity.
        const auto& ready = spellingOnly ? backup : prepared;
        if (desired && !MoveFileExW(ready.c_str(), (root / *name).c_str(), MOVEFILE_WRITE_THROUGH))
            fail(L"동기화된 항목을 받은 폴더에 저장할 수 없습니다.");
        write_durable_setting(transaction / L"committed", "1");
    } catch (...) {
        // Restore the current item before returning from a paused or failed transaction.
        recover(settings, {}, movedFromStaging ? staged : fs::path{});
        check_stop(stop);
        throw;
    }
    discard_committed_transaction(transaction, stop);
}

Changes changes_between(const Entry& before, const Entry& after, std::stop_token stop) {
    Changes changes;
    auto left = before.children.begin();
    auto right = after.children.begin();
    const auto leftEnd = before.children.end();
    const auto rightEnd = after.children.end();
    const NameOrder less;
    while (left != leftEnd || right != rightEnd) {
        check_stop(stop);
        if (right == rightEnd || (left != leftEnd && less(left->first, right->first))) {
            changes.push_back({&left->first, &left->second, nullptr});
            ++left;
        } else if (left == leftEnd || less(right->first, left->first)) {
            changes.push_back({&right->first, nullptr, &right->second});
            ++right;
        } else {
            const bool renamed = left->first != right->first;
            const bool contentChanged = left->second != right->second;
            if (renamed || contentChanged)
                changes.push_back({&right->first, &left->second, &right->second,
                                   renamed ? &left->first : nullptr, !contentChanged});
            ++left;
            ++right;
        }
    }
    return changes;
}

void prepare(Wire& wire, const fs::path& root, const fs::path& staging, const Changes& changes,
             FileSources& files, CopyBuffer& buffer, std::stop_token stop) {
    for (const auto& change : changes)
        if (change.needs_staging()) materialize(wire, root, *change.desired, files, staging / *change.name, buffer, stop);
    wire.write(std::string_view("E"));
}

bool matches_saved_manifest(std::istream& stream, std::string_view expected, std::stop_token stop) {
    std::array<char, 32 * 1024> block;
    while (!expected.empty()) {
        check_stop(stop);
        const auto size = std::min(expected.size(), block.size());
        if (!stream.read(block.data(), static_cast<std::streamsize>(size)))
            fail(L"동기화 기록을 읽을 수 없습니다.");
        if (expected.substr(0, size) != std::string_view(block.data(), size)) return false;
        expected.remove_prefix(size);
    }
    return true;
}

void run_session(Wire& wire, const fs::path& data, const Settings& settings, bool coordinator,
                 std::stop_token stop) {
    const auto root = extended_path(validate_root(data, settings.folder));
    recover(settings, stop);
    std::string peerGeneration(32, '\0');
    wire.write(settings.generation);
    wire.read(peerGeneration);
    if (!token(peerGeneration)) fail(L"상대 폴더의 동기화 설정이 올바르지 않습니다.");
    const auto local = read_entry(root, stop);
    FileSources files(root, local);
    Entry desired;
    std::string desiredManifest;
    bool baselineChanged = true;
    bool inSync = false;
    const auto folder = extended_path(data / L"Folder Sync");
    const auto baseline = folder / L"state.bin";
    const auto pair = settings.generation + peerGeneration;
    if (coordinator) {
        const auto remote = read_manifest(receive_packet(wire), stop);
        inSync = local == remote;
        if (inSync) desiredManifest = serialize(local, stop);
        std::optional<std::string> snapshot;
        if (std::ifstream stream(baseline, std::ios::binary); stream) {
            std::string version(pair.size(), '\0');
            stream.read(version.data(), static_cast<std::streamsize>(version.size()));
            if (version == pair) {
                const auto size = fs::file_size(baseline);
                if (size < version.size() || size - version.size() > manifestLimit)
                    fail(L"저장된 동기화 목록이 너무 큽니다.");
                const auto manifestSize = static_cast<std::size_t>(size - version.size());
                if (inSync) {
                    baselineChanged = manifestSize != desiredManifest.size() ||
                                      !matches_saved_manifest(stream, desiredManifest, stop);
                } else {
                    snapshot.emplace(manifestSize, '\0');
                    if (!stream.read(snapshot->data(), static_cast<std::streamsize>(snapshot->size())))
                        fail(L"동기화 기록을 읽을 수 없습니다.");
                }
            }
        }
        if (!inSync) {
            const auto previous = snapshot ? read_manifest(*snapshot, stop) : Entry{};
            desired = merge(&previous, local, remote, stop);
            desiredManifest = serialize(desired, stop);
            baselineChanged = !snapshot || desiredManifest != *snapshot;
        }
        send_packet(wire, desiredManifest);
    } else {
        const auto localManifest = serialize(local, stop);
        send_packet(wire, localManifest);
        desiredManifest = receive_packet(wire);
        inSync = desiredManifest == localManifest;
        if (!inSync) desired = read_manifest(desiredManifest, stop);
    }
    const auto changes = inSync ? Changes{} : changes_between(local, desired, stop);
    const bool needsStaging = std::ranges::any_of(changes, &Change::needs_staging);
    const auto target = prepare_staging(folder, needsStaging ? detail::manifest_key(pair, desiredManifest) : std::string{},
                                        needsStaging, stop);
    CopyBuffer buffer;
    if (coordinator) {
        prepare(wire, root, target, changes, files, buffer, stop);
        fulfill(wire, root, files, buffer, stop);
    } else {
        fulfill(wire, root, files, buffer, stop);
        prepare(wire, root, target, changes, files, buffer, stop);
    }
    for (const auto& change : changes)
        publish(settings, target / *change.name, change, stop);
    const auto confirm = [&] {
        char finished{};
        wire.read({&finished, 1});
        if (finished != 'D') fail(L"상대 PC가 동기화 완료를 확인하지 않았습니다.");
    };
    if (coordinator) {
        confirm();
        if (baselineChanged) write_durable_setting(baseline, {pair, desiredManifest});
        wire.write(std::string_view("D"));
    } else {
        wire.write(std::string_view("D"));
        confirm();
    }
    if (needsStaging) clean_staging_directory(target, stop);
}

} // namespace

Settings load(const fs::path& data) {
    std::ifstream input(data / L"folder-sync.txt", std::ios::binary);
    Settings result;
    std::string folder;
    if (!(input >> result.enabled >> result.peer >> result.generation >> std::quoted(folder)) ||
        !remote::valid_device_id(result.peer) || !token(result.generation)) return {};
    result.folder = wide(folder);
    return result;
}

void save(const fs::path& data, const Settings& settings) {
    const SyncLock lock(extended_path(data / L"Folder Sync"));
    auto previous = load(data);
    if (!previous.folder.empty() &&
        (previous.folder != settings.folder || previous.generation != settings.generation)) {
        const auto drive = GetDriveTypeW(previous.folder.root_path().c_str());
        if (drive == DRIVE_NO_ROOT_DIR || drive == DRIVE_UNKNOWN)
            fail(L"이전 동기화 폴더의 드라이브를 연결한 뒤 설정을 변경하세요.");
        if (fs::exists(extended_path(previous.folder))) {
            previous.folder = validate_root(data, previous.folder);
            recover(previous, {});
        }
    }
    std::ostringstream output;
    output << settings.enabled << ' ' << settings.peer << ' ' << settings.generation << ' '
           << std::quoted(utf8(settings.folder.native())) << '\n';
    write_durable_setting(data / L"folder-sync.txt", output.str());
}

Settings configure(const fs::path& data, const fs::path& folder, std::string peer) {
    if (!remote::valid_device_id(peer) || peer == remote::device_id(data))
        fail(L"동기화할 상대 PC를 선택하세요.");
    auto root = validate_root(data, folder);
    auto current = load(data);
    if (current.folder == root && current.peer == peer) {
        current.enabled = true;
        return current;
    }
    return {std::move(root), std::move(peer), detail::nonce(), true};
}

struct Engine::State {
    struct PeerLocation {
        std::wstring address;
        std::string presenceSession;
        bool operator==(const PeerLocation&) const = default;
    };

    fs::path data;
    Settings settings;
    std::function<void(std::wstring, Status)> status;
    std::function<void()> listening;
    std::mutex mutex, session;
    std::stop_source active{std::nostopstate};
    PeerLocation peer;
    bool busy{}, resumeAfterPause{};
    std::atomic_bool rescanRequested{};
    std::atomic_bool waitingForPeerAnnouncement{};
    std::atomic_uint64_t workRevision{1}, incomingRevision{};
    std::unique_ptr<void, decltype(&CloseHandle)> wake{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    std::unique_ptr<void, decltype(&CloseHandle)> incomingDone{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    std::jthread worker, listener;

    State(fs::path folder, Settings config, std::function<void(std::wstring, Status)> notify,
          std::function<void()> onListening, bool initiallyBusy)
        : data(std::move(folder)), settings(std::move(config)), status(std::move(notify)),
          listening(std::move(onListening)), busy(initiallyBusy) {
        if (!wake || !incomingDone) fail(L"동기화 이벤트를 만들 수 없습니다.");
        worker = std::jthread([this](std::stop_token stop) { work(stop); });
    }

    ~State() {
        worker.request_stop();
        if (worker.joinable()) worker.join();
    }

    void notify(std::wstring message, Status kind = Status::progress) {
        if (status) status(std::move(message), kind);
    }

    std::optional<std::stop_token> begin(std::stop_token stop, const PeerLocation* expected = nullptr) {
        std::lock_guard lock(mutex);
        if (busy || stop.stop_requested() || (expected && *expected != peer)) return std::nullopt;
        active = std::stop_source{};
        return active.get_token();
    }

    struct SessionLifetime {
        State& state;
        ~SessionLifetime() {
            std::lock_guard lock(state.mutex);
            state.active = std::stop_source{std::nostopstate};
        }
    };

    void interrupt() {
        std::lock_guard lock(mutex);
        active.request_stop();
        SetEvent(wake.get());
    }

    void request_rescan() {
        ++workRevision;
        rescanRequested.store(true);
        SetEvent(wake.get());
    }

    void work(std::stop_token stop) {
        std::stop_callback cancel(stop, [this] { interrupt(); });
        std::optional<Network> network;
        std::optional<SyncLock> syncLock;
        try {
            const auto root = extended_path(validate_root(data, settings.folder));
            const auto folder = extended_path(data / L"Folder Sync");
            syncLock.emplace(folder);
            recover(settings, stop);
            network.emplace();
            const bool coordinator = remote::device_id(data) < settings.peer;
            listener = std::jthread([this, coordinator, stop](std::stop_token listenerStop) {
                std::stop_source cancellation;
                const auto cancel = [&] { cancellation.request_stop(); };
                std::stop_callback stopWithEngine(stop, cancel);
                std::stop_callback stopWithWorker(listenerStop, cancel);
                const auto incoming = cancellation.get_token();
                try {
                    detail::listen(data, settings.peer, incoming, [&](Wire& wire, const auto& accept) {
                        struct SignalDone {
                            HANDLE event{};
                            ~SignalDone() { if (event) SetEvent(event); }
                        } done;
                        std::unique_lock lock(session, std::try_to_lock);
                        if (!lock) return;
                        done.event = incomingDone.get();
                        const auto token = begin(incoming);
                        if (!token) return;
                        const SessionLifetime current{*this};
                        // Only this revision is known to predate the incoming manifest snapshot.
                        const auto revision = workRevision.load();
                        try {
                            accept(*token);
                            notify(L"폴더 동기화 중…");
                            run_session(wire, data, settings, coordinator, *token);
                            if (!token->stop_requested()) {
                                incomingRevision.store(revision);
                                notify(L"폴더 동기화 완료");
                            }
                        } catch (const Error& error) {
                            if (!token->stop_requested() && !error.interrupted) notify(error.message, Status::error);
                        } catch (const std::exception& error) {
                            if (!token->stop_requested()) notify(wide(error.what()), Status::error);
                        }
                    }, listening);
                } catch (const Error& error) { if (!incoming.stop_requested()) notify(error.message, Status::error); }
                catch (const std::exception& error) { if (!incoming.stop_requested()) notify(wide(error.what()), Status::error); }
            });
            FolderWatch watch(root);
            const HANDLE events[]{wake.get(), watch.event(), incomingDone.get()};
            using Clock = std::chrono::steady_clock;
            auto nextAttempt = Clock::now();
            bool pending = true, waitingForIncoming = false;
            DWORD retry = 0;
            unsigned attempts = 0;
            const auto incomingCoveredWork = [&] {
                if (incomingRevision.load() != workRevision.load()) return false;
                pending = false;
                waitingForPeerAnnouncement.store(false);
                return true;
            };
            while (!stop.stop_requested()) {
                PeerLocation target;
                {
                    std::lock_guard lock(mutex);
                    if (!busy) target = peer;
                }
                DWORD delay = INFINITE;
                if (pending && !target.address.empty() && !waitingForIncoming) {
                    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(nextAttempt - Clock::now());
                    delay = static_cast<DWORD>(std::max(0ms, remaining).count());
                }
                const auto signal = WaitForMultipleObjects(3, events, FALSE, delay);
                if (stop.stop_requested()) break;
                if (signal == WAIT_OBJECT_0 || signal == WAIT_OBJECT_0 + 1) {
                    if (signal == WAIT_OBJECT_0 && !rescanRequested.exchange(false)) continue;
                    if (signal == WAIT_OBJECT_0 + 1) {
                        if (!watch.changed()) continue;
                        ++workRevision;
                    }
                    if (incomingCoveredWork()) continue;
                    waitingForPeerAnnouncement.store(false);
                    pending = true;
                    nextAttempt = Clock::now() + 500ms;
                    attempts = 0;
                    continue;
                }
                if (signal == WAIT_OBJECT_0 + 2) {
                    waitingForIncoming = false;
                    incomingCoveredWork();
                    continue;
                }
                if (signal != WAIT_TIMEOUT) fail(L"동기화 폴더 감시를 기다릴 수 없습니다.");
                std::unique_lock lock(session, std::try_to_lock);
                if (!lock) {
                    waitingForIncoming = true;
                    continue;
                }
                if (incomingCoveredWork()) continue;
                const auto token = begin(stop, &target);
                if (!token) continue;
                const SessionLifetime current{*this};
                try {
                    if (detail::connect(data, target.address, settings.peer, *token, [&](Wire& wire, std::stop_token token) {
                            notify(L"폴더 동기화 중…");
                            run_session(wire, data, settings, coordinator, token);
                        })) {
                        if (token->stop_requested()) continue;
                        notify(L"폴더 동기화 완료");
                        pending = false;
                        retry = 0;
                        continue;
                    }
                } catch (const Error& error) {
                    if (token->stop_requested()) continue;
                    if (!error.interrupted) notify(error.message, Status::error);
                    if (!error.unavailable && !error.interrupted) {
                        pending = false;
                        continue;
                    }
                } catch (const std::exception& error) {
                    if (token->stop_requested()) continue;
                    notify(wide(error.what()), Status::error);
                    pending = false;
                    continue;
                }
                if (token->stop_requested()) continue;
                if (++attempts >= maximumConnectionAttempts) {
                    pending = false;
                    waitingForPeerAnnouncement.store(true);
                    notify(L"폴더 동기화 대기 중 · 상대 PC 응답 또는 새로 고침을 기다립니다.", Status::error);
                    continue;
                }
                retry = attempts == 1 ? (coordinator ? 1900 : 3100) : retry * 2;
                nextAttempt = Clock::now() + std::chrono::milliseconds(retry);
            }
        } catch (const Error& error) { if (!stop.stop_requested()) notify(error.message, Status::stopped); }
        catch (const std::exception& error) { if (!stop.stop_requested()) notify(wide(error.what()), Status::stopped); }
        listener.request_stop();
        interrupt();
        if (listener.joinable()) listener.join();
    }
};

Engine::Engine(fs::path data, Settings settings, std::function<void(std::wstring, Status)> status,
               std::function<void()> listening, bool initiallyBusy)
    : state_(std::make_unique<State>(std::move(data), std::move(settings), std::move(status), std::move(listening), initiallyBusy)) {}
Engine::~Engine() = default;

void Engine::set_address(std::wstring address, std::string presenceSession) {
    std::lock_guard lock(state_->mutex);
    State::PeerLocation next{std::move(address), std::move(presenceSession)};
    if (state_->peer == next) return;
    if (!state_->peer.address.empty()) state_->active.request_stop();
    state_->peer = std::move(next);
    state_->request_rescan();
}

void Engine::peer_announced() {
    if (state_->waitingForPeerAnnouncement.exchange(false)) state_->request_rescan();
}

void Engine::set_busy(bool busy) {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->busy == busy) return;
        state_->busy = busy;
        if (busy) state_->resumeAfterPause = state_->active.request_stop();
        if (!busy && std::exchange(state_->resumeAfterPause, false)) state_->request_rescan();
        else SetEvent(state_->wake.get());
    }
    state_->notify(busy ? L"폴더 동기화 일시 정지 · 전송 또는 원격 연결 중" : L"폴더 동기화 대기 중");
}

void Engine::refresh() { state_->request_rescan(); }
void Engine::stop() { state_->worker.request_stop(); }

} // namespace fw3::transfer::folder_sync
