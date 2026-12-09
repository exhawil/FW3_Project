#include "folder_sync.hpp"
#include "remote_channel.hpp"
#include "sha256.hpp"

#include <windows.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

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

using Files = std::map<FileContent, fs::path>;

bool internal_name(std::wstring_view name) {
    return name.size() >= internalPrefix.size() &&
        CompareStringOrdinal(name.data(), static_cast<int>(internalPrefix.size()), internalPrefix.data(),
                             static_cast<int>(internalPrefix.size()), TRUE) == CSTR_EQUAL;
}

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

Entry read_entry(const fs::path& path, Files* files, std::stop_token stop, unsigned depth = 0) {
    check_stop(stop);
    if (depth > 128) fail(L"동기화 폴더의 하위 경로가 너무 깊습니다.");
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        fail(L"동기화 폴더에서 경로 변경 또는 연결 폴더가 발견되었습니다.");
    Entry result;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
        for (const auto& child : fs::directory_iterator(path)) {
            const auto name = child.path().filename().native();
            if (!depth && internal_name(name)) continue;
            detail::relative(utf8(name));
            if (!result.children.emplace(name, read_entry(child.path(), files, stop, depth + 1)).second)
                fail(L"동기화 폴더에 대소문자만 다른 이름이 있습니다.");
        }
    } else {
        const auto size = fs::file_size(path);
        result.file = FileContent{size, file_sha256(path, size, stop)};
        if (files) files->try_emplace(*result.file, path);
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

void append_number(std::string& value, std::uint64_t size) {
    const auto bytes = number(size);
    value.append(bytes.data(), bytes.size());
}

void serialize(std::string& packet, const Entry& entry, std::stop_token stop) {
    check_stop(stop);
    if (entry.file) {
        packet += 'F';
        append_number(packet, entry.file->size);
        packet.append(entry.file->hash.data(), entry.file->hash.size());
    } else {
        packet += 'D';
        append_number(packet, entry.children.size());
        for (const auto& [name, child] : entry.children) {
            const auto encoded = utf8(name);
            append_number(packet, encoded.size());
            packet += encoded;
            serialize(packet, child, stop);
        }
    }
    if (packet.size() > manifestLimit) fail(L"동기화 목록이 너무 큽니다.");
}

std::string serialize(const Entry& root, std::stop_token stop) {
    std::string result;
    serialize(result, root, stop);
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
    std::map<std::wstring, bool, NameOrder> names;
    for (auto* tree : {&local, &remote, base}) {
        if (tree && !tree->file)
            for (const auto& [name, _] : tree->children) names.emplace(name, true);
    }
    for (const auto& [name, _] : names) {
        check_stop(stop);
        const auto* previous = find(base, name);
        const auto* left = find(&local, name);
        const auto* right = find(&remote, name);
        const Entry* winner = left;
        if (equal(left, right) || equal(right, previous)) {
            winner = left;
        } else if (equal(left, previous) || !left) {
            winner = right;
        } else if (right && !left->file && !right->file) {
            result.children.emplace(name, merge(previous, *left, *right, stop));
            continue;
        } else if (right) {
            for (unsigned id = 1; ; ++id) {
                const auto suffix = L" (FW3 충돌 " + std::to_wstring(id) + L")";
                auto stem = name.substr(0, 255 - suffix.size());
                if (IS_HIGH_SURROGATE(stem.back())) stem.pop_back();
                const auto conflict = stem + suffix;
                if (equal(find(&local, conflict), right) || equal(find(&remote, conflict), right)) break;
                if (!names.contains(conflict) && result.children.emplace(conflict, *right).second) break;
            }
        }
        if (winner) result.children.emplace(name, *winner);
    }
    return result;
}

void safe_parents(const fs::path& root, const fs::path& path) {
    for (auto parent = path.parent_path(); parent != root; parent = parent.parent_path())
        checked_path(parent, true);
    checked_path(root, true);
}

void stream_file(const fs::path& root, const fs::path& path, const FileContent& file,
                 const std::function<void(std::span<const char>)>& consume, std::stop_token stop) {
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
    std::vector<char> buffer(chunkSize);
    for (std::uint64_t offset = 0; offset < file.size;) {
        check_stop(stop);
        const auto count = static_cast<DWORD>(std::min(file.size - offset, buffer.size()));
        DWORD read{};
        if (!ReadFile(handle, buffer.data(), count, &read, nullptr) || read != count)
            fail(L"동기화 파일을 읽을 수 없습니다.");
        consume(std::span(buffer).first(count));
        offset += count;
    }
    if (fs::last_write_time(path) != before) fail(L"동기화 중 원본 파일이 바뀌었습니다.");
}

void fulfill(Wire& wire, const fs::path& root, const Files& files, std::stop_token stop) {
    for (;;) {
        char command{};
        wire.read({&command, 1});
        if (command == 'E') return;
        if (command != 'F') fail(L"잘못된 동기화 파일 요청입니다.");
        FileContent file{receive_number(wire)};
        wire.read(file.hash);
        const auto found = files.find(file);
        if (found == files.end()) fail(L"동기화 목록에 없는 파일입니다.");
        stream_file(root, found->second, file, wire.write, stop);
    }
}

void flush_staged_file(const fs::path& path) {
    const auto raw = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) fail(L"동기화 임시 파일을 마무리할 수 없습니다.");
    const std::unique_ptr<void, decltype(&CloseHandle)> handle(raw, CloseHandle);
    if (!FlushFileBuffers(handle.get())) fail(L"동기화 임시 파일을 디스크에 기록할 수 없습니다.");
}

void materialize(Wire& wire, const fs::path& root, const Entry& entry, const Files& files,
                 const fs::path& destination, std::stop_token stop) {
    check_stop(stop);
    if (!entry.file) {
        fs::create_directory(destination);
        checked_path(destination, true);
        for (const auto& [name, child] : entry.children)
            materialize(wire, root, child, files, destination / name, stop);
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
    if (existed) {
        const auto size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        if (size == file.size && file_sha256_handle(raw, file.size, stop) == file.hash) {
            if (!FlushFileBuffers(raw)) fail(L"동기화 임시 파일을 디스크에 기록할 수 없습니다.");
            return;
        }
        if (!SetFilePointerEx(raw, {}, nullptr, FILE_BEGIN) || !SetEndOfFile(raw))
            fail(L"동기화 임시 파일을 초기화할 수 없습니다.");
    }
    Sha256 hash;
    const auto write = [&](std::span<const char> bytes) {
        DWORD written{};
        if (!WriteFile(raw, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) || written != bytes.size())
            fail(L"동기화 임시 파일을 저장할 수 없습니다.");
        hash.add(bytes);
    };
    if (const auto own = files.find(file); own != files.end()) {
        stream_file(root, own->second, file, write, stop);
    } else {
        wire.write(std::string_view("F"));
        wire.write(number(file.size));
        wire.write(file.hash);
        std::vector<char> buffer(chunkSize);
        for (std::uint64_t offset = 0; offset < file.size;) {
            check_stop(stop);
            const auto count = static_cast<std::size_t>(std::min(file.size - offset, buffer.size()));
            const auto bytes = std::span(buffer).first(count);
            wire.read(bytes);
            write(bytes);
            offset += count;
        }
    }
    if (hash.digest() != file.hash)
        fail(L"동기화 파일의 SHA-256 검증에 실패했습니다.");
    check_stop(stop);
    if (!FlushFileBuffers(raw)) fail(L"동기화 임시 파일을 디스크에 기록할 수 없습니다.");
}

fs::path prepare_staging(const fs::path& folder, std::string_view key, bool needed, std::stop_token stop) {
    const auto staging = folder / L"Staging";
    const auto target = staging / wide(key);
    if (fs::exists(staging)) {
        checked_path(staging, true);
        for (const auto& entry : fs::directory_iterator(staging)) {
            check_stop(stop);
            const auto name = utf8(entry.path().filename().native());
            if (name.size() != 64 || name.find_first_not_of("0123456789abcdef") != name.npos) continue;
            if (!needed || entry.path() != target) {
                checked_path(entry.path(), true);
                fs::remove_all(entry.path());
            }
        }
    }
    if (needed) {
        fs::create_directories(target);
        checked_path(target, true);
    }
    return target;
}

fs::path transaction_path(const Settings& settings) {
    return extended_path(settings.folder) / (std::wstring(internalPrefix) + wide(settings.generation));
}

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

void discard_committed_transaction(const fs::path& transaction) {
    fs::remove_all(transaction / L"previous");
    fs::remove_all(transaction / L"prepared");
    fs::remove_all(transaction);
}

void recover(const Settings& settings, std::stop_token stop, const fs::path& reusable = {}) {
    const auto transaction = transaction_path(settings);
    if (!fs::exists(transaction)) return;
    checked_path(transaction, true);
    check_stop(stop);
    if (fs::exists(transaction / L"committed")) {
        discard_committed_transaction(transaction);
        return;
    }
    const auto backup = transaction / L"previous";
    if (fs::exists(backup)) {
        const auto item = checked_path(transaction / L"item", false);
        if (fs::file_size(item) > 1021) fail(L"동기화 복구 경로가 너무 깁니다.");
        std::ifstream journal(item, std::ios::binary);
        std::string name;
        if (!std::getline(journal, name)) fail(L"동기화 복구 경로를 읽을 수 없습니다.");
        journal.close();
        const auto relative = detail::relative(name);
        if (relative.has_parent_path() || internal_name(relative.native()))
            fail(L"동기화 복구 경로가 올바르지 않습니다.");
        const auto root = transaction.parent_path();
        const auto original = root / relative;
        if (!MoveFileExW(backup.c_str(), original.c_str(), MOVEFILE_WRITE_THROUGH)) {
            if (!fs::exists(original)) fail(L"동기화 원본을 복구할 수 없습니다.");
            const auto expected = transaction / L"expected";
            if (!fs::exists(transaction / L"prepared") && fs::exists(expected)) {
                const auto size = fs::file_size(checked_path(expected, false));
                if (size > manifestLimit) fail(L"동기화 복구 기록이 너무 큽니다.");
                std::string snapshot(static_cast<std::size_t>(size), '\0');
                std::ifstream input(expected, std::ios::binary);
                if (!input.read(snapshot.data(), static_cast<std::streamsize>(snapshot.size())))
                    fail(L"동기화 복구 기록을 읽을 수 없습니다.");
                input.close();
                std::string_view bytes(snapshot);
                const auto previous = deserialize(bytes, stop, 1);
                if (!bytes.empty()) fail(L"동기화 복구 기록 형식이 올바르지 않습니다.");
                if (read_entry(backup, nullptr, stop, 1) == previous) {
                    write_durable_setting(transaction / L"committed", "1");
                    discard_committed_transaction(transaction);
                    return;
                }
            }
            const auto saved = root / (L"FW3 동기화 복구 " + wide(detail::nonce()));
            fs::rename(backup, saved);
        }
    }
    if (!reusable.empty())
        MoveFileExW((transaction / L"prepared").c_str(), reusable.c_str(), MOVEFILE_WRITE_THROUGH);
    fs::remove_all(transaction);
}

void publish(const Settings& settings, const fs::path& staged, const std::wstring& name, const Entry* previous,
             const Entry* desired, std::stop_token stop) {
    check_stop(stop);
    const auto root = checked_path(extended_path(settings.folder), true);
    const auto current = root / name;
    const auto transaction = transaction_path(settings);
    if (!fs::create_directory(transaction)) fail(L"동기화 작업을 먼저 복구해야 합니다.");
    bool movedFromStaging = false;
    try {
        write_durable_setting(transaction / L"item", utf8(name) + '\n');
        if (previous && desired)
            write_durable_setting(transaction / L"expected", serialize(*previous, stop));
        const bool exists = fs::exists(current);
        if (exists != bool(previous) || (exists && read_entry(current, nullptr, stop, 1) != *previous))
            fail(L"사용자가 수정한 파일이 있어 폴더 동기화를 다시 시작합니다.");
        const auto prepared = transaction / L"prepared";
        if (desired) {
            movedFromStaging = MoveFileExW(staged.c_str(), prepared.c_str(), MOVEFILE_WRITE_THROUGH) != FALSE;
            if (!movedFromStaging) {
                if (GetLastError() != ERROR_NOT_SAME_DEVICE) fail(L"검증된 동기화 항목을 준비할 수 없습니다.");
                copy_verified(staged, prepared, *desired, stop);
            } else {
                try {
                    if (read_entry(prepared, nullptr, stop, 1) != *desired)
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
            fs::rename(current, backup);
            if (read_entry(backup, nullptr, stop, 1) != *previous)
                fail(L"동기화 도중 수정한 항목이 있어 변경을 되돌립니다.");
        }
        check_stop(stop);
        if (desired && !MoveFileExW(prepared.c_str(), current.c_str(), MOVEFILE_WRITE_THROUGH))
            fail(L"동기화된 항목을 받은 폴더에 저장할 수 없습니다.");
        write_durable_setting(transaction / L"committed", "1");
        discard_committed_transaction(transaction);
    } catch (...) {
        // Restore the current item before returning from a paused or failed transaction.
        recover(settings, {}, movedFromStaging ? staged : fs::path{});
        check_stop(stop);
        throw;
    }
}

using Changes = std::map<std::wstring, bool, NameOrder>;

Changes changes_between(const Entry& before, const Entry& after) {
    Changes changes;
    for (const auto& [name, item] : before.children)
        if (!equal(&item, find(&after, name))) changes[name] = false;
    for (const auto& [name, item] : after.children)
        if (!equal(&item, find(&before, name))) changes[name] = true;
    return changes;
}

void prepare(Wire& wire, const fs::path& root, const fs::path& staging, const Entry& desired, const Changes& changes,
             const Files& files, std::stop_token stop) {
    for (const auto& [name, install] : changes)
        if (install) materialize(wire, root, *find(&desired, name), files, staging / name, stop);
    wire.write(std::string_view("E"));
}

void run_session(Wire& wire, const fs::path& data, const Settings& settings, bool coordinator,
                 std::stop_token stop) {
    const auto root = extended_path(validate_root(data, settings.folder));
    recover(settings, stop);
    std::string peerGeneration(32, '\0');
    wire.write(settings.generation);
    wire.read(peerGeneration);
    if (!token(peerGeneration)) fail(L"상대 폴더의 동기화 설정이 올바르지 않습니다.");
    Files files;
    const auto local = read_entry(root, &files, stop);
    Entry desired;
    std::string desiredManifest;
    bool baselineChanged = true;
    const auto folder = extended_path(data / L"Folder Sync");
    const auto baseline = folder / L"state.bin";
    const auto pair = settings.generation + peerGeneration;
    if (coordinator) {
        const auto remote = read_manifest(receive_packet(wire), stop);
        Entry previous;
        std::optional<std::string> snapshot;
        if (std::ifstream stream(baseline, std::ios::binary); stream) {
            std::string version(pair.size(), '\0');
            stream.read(version.data(), static_cast<std::streamsize>(version.size()));
            if (version == pair) {
                const auto size = fs::file_size(baseline);
                if (size < version.size() || size - version.size() > manifestLimit)
                    fail(L"저장된 동기화 목록이 너무 큽니다.");
                snapshot.emplace(static_cast<std::size_t>(size - version.size()), '\0');
                if (!stream.read(snapshot->data(), static_cast<std::streamsize>(snapshot->size())))
                    fail(L"동기화 기록을 읽을 수 없습니다.");
                previous = read_manifest(*snapshot, stop);
            }
        }
        desired = merge(&previous, local, remote, stop);
        desiredManifest = serialize(desired, stop);
        baselineChanged = !snapshot || desiredManifest != *snapshot;
        send_packet(wire, desiredManifest);
    } else {
        send_packet(wire, serialize(local, stop));
        desiredManifest = receive_packet(wire);
        desired = read_manifest(desiredManifest, stop);
    }
    const auto changes = changes_between(local, desired);
    const auto target = prepare_staging(folder, detail::manifest_key(pair + desiredManifest), !changes.empty(), stop);
    if (coordinator) {
        prepare(wire, root, target, desired, changes, files, stop);
        fulfill(wire, root, files, stop);
    } else {
        fulfill(wire, root, files, stop);
        prepare(wire, root, target, desired, changes, files, stop);
    }
    for (const auto& [name, install] : changes)
        publish(settings, target / name, name, find(&local, name), install ? find(&desired, name) : nullptr, stop);
    const auto confirm = [&] {
        char finished{};
        wire.read({&finished, 1});
        if (finished != 'D') fail(L"상대 PC가 동기화 완료를 확인하지 않았습니다.");
    };
    if (coordinator) {
        confirm();
        if (baselineChanged) write_durable_setting(baseline, pair + desiredManifest);
        wire.write(std::string_view("D"));
    } else {
        wire.write(std::string_view("D"));
        confirm();
    }
    if (!changes.empty()) fs::remove_all(target);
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
    fs::path data;
    Settings settings;
    std::function<void(std::wstring, Status)> status;
    std::function<void()> listening;
    std::mutex mutex, session;
    std::stop_source active;
    std::wstring address;
    std::string presenceSession;
    bool busy{};
    std::unique_ptr<void, decltype(&CloseHandle)> wake{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    std::unique_ptr<void, decltype(&CloseHandle)> incomingDone{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    std::jthread worker, listener;

    State(fs::path folder, Settings config, std::function<void(std::wstring, Status)> notify,
          std::function<void()> onListening)
        : data(std::move(folder)), settings(std::move(config)), status(std::move(notify)),
          listening(std::move(onListening)) {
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

    std::optional<std::stop_token> begin(std::stop_token stop) {
        std::lock_guard lock(mutex);
        if (busy || stop.stop_requested()) return std::nullopt;
        active = std::stop_source{};
        return active.get_token();
    }

    void interrupt() {
        std::lock_guard lock(mutex);
        active.request_stop();
        SetEvent(wake.get());
    }

    void work(std::stop_token stop) {
        std::stop_callback cancel(stop, [this] { interrupt(); });
        std::optional<Network> network;
        struct LockFile {
            HANDLE value{INVALID_HANDLE_VALUE};
            ~LockFile() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
        } lockFile;
        try {
            const auto root = extended_path(validate_root(data, settings.folder));
            const auto folder = extended_path(data / L"Folder Sync");
            fs::create_directories(folder);
            lockFile.value = CreateFileW((folder / L"sync.lock").c_str(), GENERIC_WRITE, 0,
                                          nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (lockFile.value == INVALID_HANDLE_VALUE) fail(L"이미 이 기기에서 폴더를 동기화 중입니다.");
            recover(settings, stop);
            network.emplace();
            const bool coordinator = remote::device_id(data) < settings.peer;
            listener = std::jthread([this, coordinator](std::stop_token incoming) {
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
                        try {
                            accept(*token);
                            notify(L"폴더 동기화 중…");
                            run_session(wire, data, settings, coordinator, *token);
                            notify(L"폴더 동기화 완료");
                        } catch (const Error& error) {
                            if (!token->stop_requested() && !error.interrupted) notify(error.message, Status::error);
                        } catch (const std::exception& error) {
                            if (!token->stop_requested()) notify(wide(error.what()), Status::error);
                        }
                    }, listening);
                } catch (const Error& error) { if (!incoming.stop_requested()) notify(error.message, Status::error); }
                catch (const std::exception& error) { if (!incoming.stop_requested()) notify(wide(error.what()), Status::error); }
            });
            const HANDLE watch = FindFirstChangeNotificationW(root.c_str(), TRUE,
                FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
                FILE_NOTIFY_CHANGE_SIZE);
            if (watch == INVALID_HANDLE_VALUE) fail(L"동기화 폴더를 감시할 수 없습니다.");
            struct EndWatch { HANDLE value; ~EndWatch() { FindCloseChangeNotification(value); } } endWatch{watch};
            const HANDLE events[]{wake.get(), watch, incomingDone.get()};
            bool pending = true, waitingForIncoming = false;
            DWORD retry = 0;
            unsigned attempts = 0;
            while (!stop.stop_requested()) {
                std::wstring target;
                {
                    std::lock_guard lock(mutex);
                    if (!busy) target = address;
                }
                const DWORD delay = pending && !target.empty() && !waitingForIncoming ? retry : INFINITE;
                const auto signal = WaitForMultipleObjects(3, events, FALSE, delay);
                if (stop.stop_requested()) break;
                if (signal == WAIT_OBJECT_0 || signal == WAIT_OBJECT_0 + 1) {
                    if (signal == WAIT_OBJECT_0 + 1 && !FindNextChangeNotification(watch))
                        fail(L"동기화 폴더 감시가 중단되었습니다.");
                    pending = true;
                    retry = 500;
                    attempts = 0;
                    continue;
                }
                if (signal == WAIT_OBJECT_0 + 2) {
                    waitingForIncoming = false;
                    continue;
                }
                if (signal != WAIT_TIMEOUT) fail(L"동기화 폴더 감시를 기다릴 수 없습니다.");
                std::unique_lock lock(session, std::try_to_lock);
                if (!lock) {
                    waitingForIncoming = true;
                    continue;
                }
                const auto token = begin(stop);
                if (!token) continue;
                ++attempts;
                try {
                    if (detail::connect(data, target, settings.peer, *token, [&](Wire& wire, std::stop_token token) {
                            notify(L"폴더 동기화 중…");
                            run_session(wire, data, settings, coordinator, token);
                        })) {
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
                if (attempts >= maximumConnectionAttempts) {
                    pending = false;
                    notify(L"폴더 동기화 대기 중 · 상대 PC 응답 또는 새로 고침을 기다립니다.", Status::error);
                    continue;
                }
                retry = attempts == 1 ? (coordinator ? 1900 : 3100) : retry * 2;
            }
        } catch (const Error& error) { if (!stop.stop_requested()) notify(error.message, Status::stopped); }
        catch (const std::exception& error) { if (!stop.stop_requested()) notify(wide(error.what()), Status::stopped); }
        listener.request_stop();
        interrupt();
        if (listener.joinable()) listener.join();
    }
};

Engine::Engine(fs::path data, Settings settings, std::function<void(std::wstring, Status)> status,
               std::function<void()> listening)
    : state_(std::make_unique<State>(std::move(data), std::move(settings), std::move(status), std::move(listening))) {}
Engine::~Engine() = default;

void Engine::set_address(std::wstring address, std::string presenceSession) {
    std::lock_guard lock(state_->mutex);
    if (state_->address == address && state_->presenceSession == presenceSession) return;
    state_->address = std::move(address);
    state_->presenceSession = std::move(presenceSession);
    SetEvent(state_->wake.get());
}

void Engine::set_busy(bool busy) {
    {
        std::lock_guard lock(state_->mutex);
        if (state_->busy == busy) return;
        state_->busy = busy;
        if (busy) state_->active.request_stop();
        SetEvent(state_->wake.get());
    }
    state_->notify(busy ? L"폴더 동기화 일시 정지 · 전송 또는 원격 연결 중" : L"폴더 동기화 대기 중");
}

void Engine::refresh() { SetEvent(state_->wake.get()); }
void Engine::stop() { state_->worker.request_stop(); }

} // namespace fw3::transfer::folder_sync
