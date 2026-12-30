#include "remote_clipboard.hpp"
#include "transfer.hpp"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <ole2.h>
#include <wrl/client.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <future>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace fw3::transfer::remote {
namespace {
namespace fs = std::filesystem;
using Bytes = std::span<const char>;
constexpr size_t memoryLimit = 128 * 1024 * 1024;
constexpr size_t maxManifestEntries = 250000;
constexpr wchar_t marker[] = L"FW3Transfer.RemoteClipboard";
constexpr wchar_t windowClass[] = L"FW3TransferClipboardListener";
constexpr UINT retryTimer = 1;
constexpr UINT preparePaste = WM_APP + 1;
constexpr UINT fetchFiles = WM_APP + 2;
constexpr UINT cancelFetch = WM_APP + 3;

struct OpenClipboardScope {
    explicit OpenClipboardScope(HWND owner) : open(OpenClipboard(owner) != FALSE) {}
    ~OpenClipboardScope() { if (open) CloseClipboard(); }
    bool open;
};
struct Block {
    HGLOBAL memory{};
    explicit Block(size_t size) : memory(GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size)) {}
    ~Block() { if (memory) GlobalFree(memory); }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
    void publish(UINT format) {
        if (memory && SetClipboardData(format, memory)) memory = nullptr;
    }
};
struct GlobalView {
    HGLOBAL handle;
    const char* bytes;
    explicit GlobalView(HGLOBAL memory) : handle(memory), bytes(static_cast<const char*>(GlobalLock(memory))) {}
    ~GlobalView() { if (bytes) GlobalUnlock(handle); }
};
struct FileCache {
    fs::path folder;
    std::vector<fs::path> created;
    ~FileCache() {
        std::error_code ignored;
        for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it, ignored);
        if (!folder.empty()) fs::remove(folder, ignored);
    }
};
struct CreatedPath {
    std::vector<fs::path>& paths;
    bool created{};
    CreatedPath(std::vector<fs::path>& owned, const fs::path& path) : paths(owned) { paths.push_back(path); }
    ~CreatedPath() { if (!created) paths.pop_back(); }
};
struct Entry {
    char type{};
    std::wstring name;
    fs::path source;
    UINT format{};
    std::uint64_t size{};
    std::vector<char> bytes;
    std::shared_ptr<FileCache> cache;
};
using Entries = std::vector<Entry>;

[[noreturn]] void bad_packet() { throw std::runtime_error("Invalid remote clipboard data"); }

bool fixed_format(UINT id) {
    switch (id) {
    case CF_UNICODETEXT: case CF_TEXT: case CF_OEMTEXT: case CF_LOCALE:
    case CF_DIB: case CF_DIBV5: case CF_ENHMETAFILE:
    case CF_SYLK: case CF_DIF: case CF_TIFF: case CF_RIFF: case CF_WAVE:
        return true;
    default:
        return false;
    }
}
bool portable_format(std::wstring_view name) {
    // Registered formats use the name, not the sender's dynamically assigned format number.
    // Shell paths, PIDLs, clipboard identity and OLE bookkeeping are specific to the source PC.
    constexpr std::wstring_view local[]{
        marker, L"Shell IDList Array", L"Shell Object Offsets", L"FileName", L"FileNameW",
        L"FileNameMap", L"FileNameMapW", L"FileContents", L"FileGroupDescriptor",
        L"FileGroupDescriptorW", L"Preferred DropEffect", L"Performed DropEffect",
        L"Logical Performed DropEffect", L"Paste Succeeded", L"InShellDragLoop",
        L"DragWindow", L"DataObject", L"Ole Private Data", L"Object Descriptor",
        L"Link Source Descriptor", L"Link Source", L"OwnerLink", L"ObjectLink",
        L"TargetCLSID", L"UntrustedDragDrop", L"ExcludeClipboardContentFromMonitorProcessing",
        L"CanUploadToCloudClipboard", L"CanIncludeInClipboardHistory"
    };
    return !name.empty() && name.size() < 256 && std::ranges::none_of(local, [&](auto reserved) {
        return CompareStringOrdinal(name.data(), static_cast<int>(name.size()),
                                    reserved.data(), static_cast<int>(reserved.size()), TRUE) == CSTR_EQUAL;
    }) && name.find(L'\0') == std::wstring_view::npos;
}
fs::path local_path(const fs::path& path) {
    auto value = path.lexically_normal().make_preferred().native();
    if (value.starts_with(LR"(\\?\)")) return value;
    if (value.starts_with(LR"(\\)")) return LR"(\\?\UNC\)" + value.substr(2);
    return LR"(\\?\)" + value;
}
bool valid_component(std::wstring_view name) {
    if (name.empty() || name.size() > 255 || name.back() == L'.' || name.back() == L' ') return false;
    if (std::ranges::any_of(name, [](wchar_t ch) {
        return ch < 32 || std::wstring_view(L"<>:\"/\\|?*").find(ch) != std::wstring_view::npos;
    })) return false;
    auto stem = std::wstring(name.substr(0, name.find(L'.')));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (!stem.empty()) CharUpperBuffW(stem.data(), static_cast<DWORD>(stem.size()));
    if (stem == L"CON" || stem == L"PRN" || stem == L"NUL" || stem == L"AUX" ||
        stem == L"CONIN$" || stem == L"CONOUT$") return false;
    return !(stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
             std::wstring_view(L"123456789¹²³").find(stem.back()) != std::wstring_view::npos);
}
fs::path relative_path(std::wstring_view value) {
    if (value.size() > 30000) bad_packet();
    for (auto remaining = value;;) {
        const auto separator = remaining.find(L'\\');
        if (!valid_component(remaining.substr(0, separator))) bad_packet();
        if (separator == std::wstring_view::npos) break;
        remaining.remove_prefix(separator + 1);
    }
    return fs::path(value);
}
bool equal_name(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
                                b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

void append_file(Entries& entries, const fs::path& source, const fs::path& relative) {
    if (entries.size() >= maxManifestEntries) throw std::runtime_error("Too many clipboard files");
    const auto attributes = GetFileAttributesW(source.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Clipboard files must be ordinary local files and directories");
    const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    relative_path(relative.native());
    entries.push_back({directory ? 'd' : 'f', relative.native(), source, 0, directory ? 0 : fs::file_size(source), {}, {}});
}

void append_paths(Entries& entries, const std::vector<fs::path>& paths, std::stop_token stop) {
    std::vector<std::wstring> names;
    for (const auto& original : paths) {
        if (stop.stop_requested()) return;
        const auto source = local_path(original);
        auto name = original.filename().native();
        for (unsigned suffix = 2; std::ranges::any_of(names, [&](const auto& item) { return equal_name(item, name); });
             ++suffix) {
            name = original.stem().native() + L"_" + std::to_wstring(suffix) + original.extension().native();
        }
        names.push_back(name);
        append_file(entries, source, fs::path(name));
        if (entries.back().type != 'd') continue;
        for (const auto& item : fs::recursive_directory_iterator(source)) {
            if (stop.stop_requested()) return;
            append_file(entries, item.path(), fs::path(name) / item.path().lexically_relative(source));
        }
    }
}

void integer(std::vector<char>& output, std::uint64_t number, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) {
        output.push_back(static_cast<char>(number & 255));
        number >>= 8;
    }
}
std::uint64_t integer(Bytes& input, unsigned bytes) {
    if (input.size() < bytes) bad_packet();
    std::uint64_t value{};
    for (unsigned i = 0; i < bytes; ++i)
        value |= std::uint64_t(static_cast<unsigned char>(input[i])) << (8 * i);
    input = input.subspan(bytes);
    return value;
}

fs::path unique_folder(const fs::path& parent);

struct Medium {
    STGMEDIUM value{};
    ~Medium() { if (value.tymed != TYMED_NULL) ReleaseStgMedium(&value); }
};
struct WriteFileScope {
    HANDLE handle;
    ~WriteFileScope() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    void write(const void* bytes, DWORD count) const {
        DWORD written{};
        if (!WriteFile(handle, bytes, count, &written, nullptr) || written != count)
            throw std::runtime_error("Unable to stage clipboard attachment");
    }
};

void spool_content(IDataObject& data, LONG index, const fs::path& path, std::stop_token stop, FileCache& cache) {
    FORMATETC query{static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS)),
                    nullptr, DVASPECT_CONTENT, index, TYMED_ISTREAM | TYMED_HGLOBAL};
    Medium medium;
    if (FAILED(data.GetData(&query, &medium.value)))
        throw std::runtime_error("Clipboard attachment cannot be read");
    CreatedPath staged(cache.created, path);
    WriteFileScope file{CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Unable to stage clipboard attachment");
    staged.created = true;
    if (medium.value.tymed == TYMED_ISTREAM && medium.value.pstm) {
        std::array<char, 64 * 1024> block;
        while (!stop.stop_requested()) {
            ULONG got{};
            const auto result = medium.value.pstm->Read(block.data(), static_cast<ULONG>(block.size()), &got);
            if (FAILED(result) || got > block.size()) throw std::runtime_error("Unable to read clipboard attachment");
            file.write(block.data(), got);
            if (!got || result == S_FALSE) break;
        }
    } else if (medium.value.tymed == TYMED_HGLOBAL) {
        const auto length = GlobalSize(medium.value.hGlobal);
        const GlobalView bytes(medium.value.hGlobal);
        if (length && !bytes.bytes) throw std::runtime_error("Unable to read clipboard attachment");
        for (size_t offset = 0; offset < length && !stop.stop_requested();) {
            const auto count = static_cast<DWORD>(std::min<size_t>(length - offset, 64 * 1024));
            file.write(bytes.bytes + offset, count);
            offset += count;
        }
    } else {
        throw std::runtime_error("Unsupported clipboard attachment storage");
    }
}

template<class Info>
std::wstring descriptor_name(const Info& descriptor) {
    const auto start = std::begin(descriptor.cFileName), end = std::end(descriptor.cFileName);
    const auto terminator = std::find(start, end, 0);
    if (terminator == start || terminator == end) bad_packet();
    if constexpr (sizeof(*start) == sizeof(wchar_t)) {
        return {start, terminator};
    } else {
        const auto length = static_cast<int>(terminator - start);
        const auto needed = MultiByteToWideChar(CP_ACP, 0, start, length, nullptr, 0);
        if (!needed) bad_packet();
        std::wstring result(needed, L'\0');
        MultiByteToWideChar(CP_ACP, 0, start, length, result.data(), needed);
        return result;
    }
}

template<class Group, class Info>
Entries spool_group(IDataObject& data, HGLOBAL handle, const fs::path& staging, std::stop_token stop) {
    const auto size = GlobalSize(handle);
    const GlobalView view(handle);
    constexpr auto start = offsetof(Group, fgd);
    if (!view.bytes || size < start) bad_packet();
    UINT count{};
    std::memcpy(&count, view.bytes, sizeof(count));
    if (count > maxManifestEntries || count > (size - start) / sizeof(Info)) bad_packet();
    auto cache = std::make_shared<FileCache>();
    const auto root = unique_folder(staging);
    cache->folder = local_path(root);
    const auto directory = [&](const fs::path& path) {
        CreatedPath staged(cache->created, path);
        if (CreateDirectoryW(path.c_str(), nullptr)) staged.created = true;
        else if (GetLastError() != ERROR_ALREADY_EXISTS ||
                 (GetFileAttributesW(path.c_str()) & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
                      FILE_ATTRIBUTE_DIRECTORY) bad_packet();
    };
    for (UINT index = 0; index < count; ++index) {
        if (stop.stop_requested()) return {};
        Info item{};
        std::memcpy(&item, view.bytes + start + index * sizeof(Info), sizeof(item));
        const auto relative = relative_path(descriptor_name(item));
        auto parent = cache->folder;
        for (const auto& component : relative.parent_path()) {
            parent /= component;
            directory(parent);
        }
        const auto destination = cache->folder / relative;
        if ((item.dwFlags & FD_ATTRIBUTES) && (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            directory(destination);
        else
            spool_content(data, static_cast<LONG>(index), destination, stop, *cache);
    }
    std::vector<fs::path> paths;
    for (const auto& item : fs::directory_iterator(cache->folder))
        paths.push_back(root / item.path().filename());
    Entries entries;
    append_paths(entries, paths, stop);
    for (auto& item : entries) item.cache = cache;
    return entries;
}

Entries virtual_files(const fs::path& staging, std::stop_token stop) {
    Microsoft::WRL::ComPtr<IDataObject> source;
    if (FAILED(OleGetClipboard(source.GetAddressOf()))) return {};
    for (const bool unicode : {true, false}) {
        FORMATETC query{static_cast<CLIPFORMAT>(RegisterClipboardFormatW(unicode ? CFSTR_FILEDESCRIPTORW :
                         CFSTR_FILEDESCRIPTORA)), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        Medium medium;
        if (FAILED(source->GetData(&query, &medium.value)) || medium.value.tymed != TYMED_HGLOBAL) continue;
        return unicode ? spool_group<FILEGROUPDESCRIPTORW, FILEDESCRIPTORW>(*source.Get(), medium.value.hGlobal, staging, stop)
                       : spool_group<FILEGROUPDESCRIPTORA, FILEDESCRIPTORA>(*source.Get(), medium.value.hGlobal, staging, stop);
    }
    return {};
}

enum class Capture { automatic, paste, fetch };

bool file_formats() {
    return IsClipboardFormatAvailable(CF_HDROP) ||
           IsClipboardFormatAvailable(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW)) ||
           IsClipboardFormatAvailable(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORA)) ||
           IsClipboardFormatAvailable(RegisterClipboardFormatW(CFSTR_FILECONTENTS));
}

Entries snapshot(HWND window, UINT bridgeMarker, std::stop_token stop, bool& opened, DWORD& sequence,
                 const fs::path& staging, Capture mode, bool& deferred) {
    Entries entries;
    std::vector<fs::path> paths;
    bool hasVirtual{};
    {
        OpenClipboardScope clipboard(window);
        opened = clipboard.open;
        if (!opened || IsClipboardFormatAvailable(bridgeMarker) ||
            IsClipboardFormatAvailable(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing")))
            return {};
        // Check formats before GetClipboardData: delayed rendering can itself spool huge files.
        const bool filesAvailable = file_formats();
        if (mode == Capture::automatic && filesAvailable) {
            deferred = true;
            sequence = GetClipboardSequenceNumber();
            return {};
        }
        if (mode == Capture::fetch && (!filesAvailable || GetClipboardSequenceNumber() != sequence)) return {};
        if (IsClipboardFormatAvailable(CF_HDROP)) {
            const auto files = static_cast<HDROP>(GetClipboardData(CF_HDROP));
            if (!files) throw std::runtime_error("Clipboard file list unavailable");
            const auto count = DragQueryFileW(files, UINT_MAX, nullptr, 0);
            if (!count || count > maxManifestEntries) bad_packet();
            for (UINT i = 0; i < count; ++i) {
                const auto length = DragQueryFileW(files, i, nullptr, 0);
                if (!length || length > 32767) bad_packet();
                std::wstring path(length + 1, L'\0');
                if (DragQueryFileW(files, i, path.data(), length + 1) != length) bad_packet();
                path.resize(length);
                paths.emplace_back(path);
            }
        } else {
            hasVirtual = filesAvailable;
            size_t total{};
            for (UINT id = 0; !hasVirtual && (id = EnumClipboardFormats(id)) != 0 && entries.size() < 128;) {
                if (stop.stop_requested()) return {};
                std::wstring name;
                if (id >= 0xc000) {
                    wchar_t buffer[256]{};
                    const auto length = GetClipboardFormatNameW(id, buffer, static_cast<int>(std::size(buffer)));
                    if (length <= 0 || !portable_format({buffer, static_cast<size_t>(length)})) continue;
                    name.assign(buffer, length);
                } else if (!fixed_format(id)) continue;
                const auto data = GetClipboardData(id);
                if (!data) continue;
                Entry entry{'m', std::move(name), {}, id >= 0xc000 ? 0u : id, 0, {}, {}};
                if (id == CF_ENHMETAFILE) {
                    const auto metafile = static_cast<HENHMETAFILE>(data);
                    const auto length = GetEnhMetaFileBits(metafile, 0, nullptr);
                    if (!length || length > memoryLimit - total) continue;
                    entry.bytes.resize(length);
                    if (GetEnhMetaFileBits(metafile, length, reinterpret_cast<BYTE*>(entry.bytes.data())) != length)
                        continue;
                } else {
                    const size_t length = GlobalSize(data);
                    if (!length || length > memoryLimit - total) continue;
                    const GlobalView view(data);
                    if (!view.bytes) continue;
                    entry.bytes.assign(view.bytes, view.bytes + length);
                }
                entry.size = entry.bytes.size();
                total += entry.bytes.size();
                entries.push_back(std::move(entry));
            }
        }
        sequence = GetClipboardSequenceNumber();
    }
    if (hasVirtual && !stop.stop_requested()) {
        auto attachments = virtual_files(staging, stop);
        if (attachments.empty()) throw std::runtime_error("Clipboard attachment unavailable");
        return attachments;
    }
    append_paths(entries, paths, stop);
    return entries;
}

bool write_global(UINT format, const void* data, size_t size) {
    Block block(size);
    if (!block.memory) return false;
    const auto target = GlobalLock(block.memory);
    if (!target) return false;
    std::memcpy(target, data, size);
    GlobalUnlock(block.memory);
    block.publish(format);
    return !block.memory;
}

std::vector<char> drop_data(const fs::path& folder, const std::vector<fs::path>& roots) {
    std::wstring paths;
    for (const auto& item : roots) {
        paths += (folder / item).native();
        paths += L'\0';
    }
    paths += L'\0';
    DROPFILES header{};
    header.pFiles = sizeof(DROPFILES);
    header.fWide = TRUE;
    std::vector<char> data(sizeof(header) + paths.size() * sizeof(wchar_t));
    std::memcpy(data.data(), &header, sizeof(header));
    std::memcpy(data.data() + sizeof(header), paths.data(), paths.size() * sizeof(wchar_t));
    return data;
}

fs::path unique_folder(const fs::path& parent) {
    GUID id{};
    wchar_t name[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, static_cast<int>(std::size(name))))
        throw std::runtime_error("Unable to name clipboard folder");
    fs::create_directories(local_path(parent));
    const auto result = parent / name;
    if (!fs::create_directory(local_path(result))) throw std::runtime_error("Unable to create clipboard folder");
    return result;
}

struct Outbound {
    Entries entries;
    std::vector<char> buffer;
    size_t index{};
    std::uint64_t offset{};
    bool header{}, started{};
    HANDLE file{INVALID_HANDLE_VALUE};
    void close() {
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            file = INVALID_HANDLE_VALUE;
        }
    }
    ~Outbound() { close(); }

    Bytes packet() {
        if (!started) { started = true; return {"b", 1}; }
        if (index == entries.size()) return {"e", 1};
        const auto& entry = entries[index];
        if (!header) {
            buffer.assign(1, entry.type);
            integer(buffer, entry.format, 4);
            integer(buffer, entry.size, 8);
            const auto name = utf8(entry.name);
            if (name.size() > clipboardPacket - buffer.size()) throw std::runtime_error("Clipboard name too long");
            buffer.insert(buffer.end(), name.begin(), name.end());
            if (entry.type == 'f') {
                file = CreateFileW(entry.source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                BY_HANDLE_FILE_INFORMATION info{};
                LARGE_INTEGER size{};
                if (file == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(file, &info) ||
                    (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
                    !GetFileSizeEx(file, &size) || static_cast<std::uint64_t>(size.QuadPart) != entry.size)
                    throw std::runtime_error("Clipboard file changed before transfer");
            }
            header = true;
            if (entry.size == 0) advance();
            return buffer;
        }
        // One TLS record including the channel header and clipboard opcode.
        constexpr size_t body = 16 * 1024 - 5 - 1;
        const auto count = static_cast<DWORD>(std::min<std::uint64_t>(body, entry.size - offset));
        buffer.resize(static_cast<size_t>(count) + 1);
        buffer.front() = '+';
        if (entry.type == 'f') {
            DWORD got{};
            if (!ReadFile(file, buffer.data() + 1, count, &got, nullptr) || count != got)
                throw std::runtime_error("Unable to read clipboard file");
        } else {
            std::memcpy(buffer.data() + 1, entry.bytes.data() + static_cast<size_t>(offset), count);
        }
        offset += count;
        if (offset == entry.size) advance();
        return buffer;
    }
    void advance() {
        close();
        offset = 0;
        header = false;
        ++index;
    }
};

struct Inbound {
    explicit Inbound(DWORD sequenceValue) : sequence(sequenceValue) {}
    DWORD sequence;
    fs::path folder;
    std::vector<fs::path> roots;
    std::vector<fs::path> created;
    Entries formats;
    HANDLE file{INVALID_HANDLE_VALUE};
    size_t entryCount{}, memory{};
    std::uint64_t remaining{};
    bool published{};
    ~Inbound() {
        close();
        if (!published && !folder.empty()) {
            std::error_code ignored;
            for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it, ignored);
            fs::remove(local_path(folder), ignored);
        }
    }
    void close() {
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            file = INVALID_HANDLE_VALUE;
        }
    }
    void header(char type, Bytes packet, const fs::path& staging) {
        if (remaining || ++entryCount > maxManifestEntries) bad_packet();
        const auto format = static_cast<UINT>(integer(packet, 4));
        const auto size = integer(packet, 8);
        const auto name = wide({packet.data(), packet.size()});
        if (!packet.empty() && name.empty()) bad_packet();
        if (type == 'm') {
            if (!folder.empty() || formats.size() >= 128 || !size || size > memoryLimit - memory ||
                (format ? (!name.empty() || !fixed_format(format)) : !portable_format(name))) bad_packet();
            formats.push_back({type, name, {}, format, size, {}, {}});
            formats.back().bytes.reserve(static_cast<size_t>(size));
            memory += static_cast<size_t>(size);
        } else {
            if (!formats.empty() || format || size > INT64_MAX || (type == 'd' && size)) bad_packet();
            const auto relative = relative_path(name);
            if (folder.empty()) folder = unique_folder(staging);
            auto parent = local_path(folder);
            for (const auto& component : relative.parent_path()) {
                parent /= component;
                const auto attr = GetFileAttributesW(parent.c_str());
                if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
                    (attr & FILE_ATTRIBUTE_REPARSE_POINT)) bad_packet();
            }
            const auto path = local_path(folder / relative);
            CreatedPath staged(created, path);
            if (type == 'd') {
                if (!CreateDirectoryW(path.c_str(), nullptr)) throw std::runtime_error("Unable to store clipboard directory");
            } else {
                file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                   FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Unable to store clipboard file");
            }
            staged.created = true;
            if (!relative.has_parent_path()) roots.push_back(relative);
        }
        remaining = size;
        if (!remaining) close();
    }
    void body(Bytes bytes) {
        if (bytes.empty() || bytes.size() > remaining) bad_packet();
        if (file != INVALID_HANDLE_VALUE) {
            DWORD written{};
            if (!WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
                written != bytes.size()) throw std::runtime_error("Unable to write clipboard file");
        } else {
            auto& data = formats.back().bytes;
            data.insert(data.end(), bytes.begin(), bytes.end());
        }
        remaining -= bytes.size();
        if (!remaining) close();
    }
    void apply(HWND owner, UINT bridgeMarker) {
        if (remaining || (roots.empty() && formats.empty())) return;
        const auto paths = roots.empty() ? std::vector<char>{} : drop_data(folder, roots);
        for (unsigned attempt = 0; attempt < 8; ++attempt) {
            {
                OpenClipboardScope clipboard(owner);
                if (clipboard.open) {
                    if (GetClipboardSequenceNumber() != sequence || !EmptyClipboard()) return;
                    // Mark before publishing the data so our clipboard listeners never echo it back.
                    const DWORD flag = 0;
                    write_global(bridgeMarker, &flag, sizeof(flag));
                    write_global(RegisterClipboardFormatW(L"CanUploadToCloudClipboard"), &flag, sizeof(flag));
                    if (!paths.empty()) {
                        published = write_global(CF_HDROP, paths.data(), paths.size());
                        const DWORD copy = DROPEFFECT_COPY;
                        write_global(RegisterClipboardFormatW(L"Preferred DropEffect"), &copy, sizeof(copy));
                    } else {
                        for (const auto& entry : formats) {
                            const auto id = entry.format ? entry.format : RegisterClipboardFormatW(entry.name.c_str());
                            if (!id) continue;
                            if (id == CF_ENHMETAFILE) {
                                const auto handle = SetEnhMetaFileBits(static_cast<UINT>(entry.bytes.size()),
                                    reinterpret_cast<const BYTE*>(entry.bytes.data()));
                                if (handle && !SetClipboardData(id, handle)) DeleteEnhMetaFile(handle);
                            } else {
                                write_global(id, entry.bytes.data(), entry.bytes.size());
                            }
                        }
                    }
                    return;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
};
} // namespace

struct Clipboard::State {
    explicit State(fs::path directory, std::function<void()> notify, bool isHost)
        : folder(std::move(directory)), wake(std::move(notify)), host(isHost) {
        std::promise<HWND> result;
        auto available = result.get_future();
        listener = std::jthread([this, result = std::move(result)](std::stop_token token) mutable {
            stop = token;
            const auto instance = GetModuleHandleW(nullptr);
            WNDCLASSW klass{};
            klass.hInstance = instance;
            klass.lpfnWndProc = procedure;
            klass.lpszClassName = windowClass;
            if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
                result.set_value(nullptr);
                return;
            }
            const auto hwnd = CreateWindowExW(0, windowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                              nullptr, instance, this);
            if (!hwnd || !AddClipboardFormatListener(hwnd)) {
                if (hwnd) DestroyWindow(hwnd);
                result.set_value(nullptr);
                return;
            }
            sequence = GetClipboardSequenceNumber();
            const auto ole = OleInitialize(nullptr);
            result.set_value(hwnd);
            MSG message{};
            while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
            if (SUCCEEDED(ole)) OleUninitialize();
            RemoveClipboardFormatListener(hwnd);
            DestroyWindow(hwnd);
        });
        window = available.get();
    }
    ~State() {
        listener.request_stop();
        if (window) PostMessageW(window, WM_CLOSE, 0, 0);
        if (listener.joinable()) listener.join();
    }
    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM w, LPARAM l) noexcept {
        auto* state = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            state = static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        }
        if (message == WM_CLOSE) { PostQuitMessage(0); return 0; }
        if (state && state->host && (message == fetchFiles || message == cancelFetch)) {
            try {
                if (message == cancelFetch) state->replace({});
                else if (state->offer && state->offer == w && state->sequence == GetClipboardSequenceNumber()) {
                    state->offer = 0;
                    state->changed(hwnd, Capture::fetch);
                }
            } catch (...) {}
            return 0;
        }
        if (state && (message == preparePaste || message == WM_CLIPBOARDUPDATE ||
                      (message == WM_TIMER && w == retryTimer))) {
            const bool paste = message == preparePaste;
            if (paste && state->preparation.load() != w) return 0;
            KillTimer(hwnd, retryTimer);
            bool prepared{};
            try { prepared = state->changed(hwnd, paste ? Capture::paste : Capture::automatic, w); } catch (...) {}
            if (paste && state->preparation.compare_exchange_strong(w, w | (prepared ? 1u : 2u)))
                if (state->wake) state->wake();
            return 0;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }
    bool changed(HWND hwnd, Capture mode, WPARAM ticket = 0) {
        auto current = GetClipboardSequenceNumber();
        if (stop.stop_requested()) return false;
        if (current == sequence && mode == Capture::automatic) return true;
        if (mode == Capture::paste && current == sequence && memoryExported) {
            std::lock_guard hold(mutex);
            if (preparation.load() != ticket) return false;
            preparedEntries.reset(); // Finish the existing memory transaction before the shortcut.
            return true;
        }
        if (mode == Capture::fetch && current != sequence) return false;
        bool opened{}, deferred{};
        auto entries = snapshot(hwnd, format, stop, opened, current, folder, mode, deferred);
        if (!opened) {
            if (++attempts < 12) SetTimer(hwnd, retryTimer, 25, nullptr);
            else {
                if (sequence != current) {
                    offer = 0;
                    memoryExported = false;
                    replace({});
                }
                sequence = current;
                attempts = 0;
            }
            return false;
        }
        attempts = 0;
        const bool changedSequence = sequence != current;
        sequence = current;
        memoryExported = false;
        if (stop.stop_requested() || current != GetClipboardSequenceNumber()) return false;
        if (mode == Capture::paste) {
            // A timed-out or cancelled paste must never leak into the automatic sender.
            std::lock_guard hold(mutex);
            if (preparation.load() != ticket) return false;
            preparedEntries = std::move(entries);
            return true;
        }
        offer = 0;
        if (host && deferred) {
            // Offer a session-local ticket only. Never include a path or file contents.
            offer = (lastOffer % 0xffffff) + 1;
            lastOffer = offer;
        }
        memoryExported = !entries.empty() && entries.front().type == 'm';
        if (!entries.empty() || changedSequence || offer) replace(std::move(entries), offer);
        return true;
    }

    void replace(Entries entries, unsigned ticket = 0) {
        std::optional<Entries> replaced;
        {
            std::lock_guard lock(mutex);
            if (!ticket && entries.empty() && !waiting.load()) return;
            pendingOffer = ticket;
            replaced.swap(newest);
            newest = std::move(entries);
            waiting.store(true);
        }
        if (wake) wake();
    }

    fs::path folder;
    std::function<void()> wake;
    UINT format{RegisterClipboardFormatW(marker)};
    HWND window{};
    DWORD sequence{};
    unsigned attempts{};
    const bool host;
    std::atomic_bool memoryExported{};
    unsigned offer{}, lastOffer{}, pendingOffer{};
    std::array<char, 4> offerPacket{};
    std::optional<Entries> preparedEntries;
    std::stop_token stop;
    std::mutex mutex;
    std::optional<Entries> newest;
    std::atomic_bool waiting{};
    // Low two bits encode pending, ready or failed. Ignore late completions after cancellation.
    std::atomic<WPARAM> preparation{};
    std::unique_ptr<Outbound> sending;
    std::unique_ptr<Inbound> receiving;
    std::jthread listener;
};

Clipboard::Clipboard(fs::path directory, std::function<void()> wake, bool host)
    : state_(std::make_unique<State>(std::move(directory), std::move(wake), host)) {}
Clipboard::~Clipboard() = default;
bool Clipboard::ready() const noexcept { return state_->waiting.load(); }
void Clipboard::request_paste() {
    const WPARAM ticket = (state_->preparation.load() & ~WPARAM{3}) + 4;
    state_->preparation.store(ticket);
    if (!state_->window || !PostMessageW(state_->window, preparePaste, ticket, 0))
        state_->preparation.store(ticket | 2);
}

std::optional<bool> Clipboard::paste_result() const noexcept {
    const auto result = state_->preparation.load() & 3;
    if (!result) return {};
    return result == 1;
}

bool Clipboard::cancel_paste() {
    state_->preparation.fetch_or(3);
    state_->memoryExported.store(false);
    std::lock_guard lock(state_->mutex);
    state_->preparedEntries.reset();
    const bool started = !!state_->sending;
    state_->sending.reset();
    state_->waiting.store(state_->newest.has_value());
    return started;
}

Bytes Clipboard::next(bool allowReplacement, bool paste) {
    std::optional<Entries> entries;
    if (allowReplacement || !state_->sending) {
        std::lock_guard lock(state_->mutex);
        if (paste && allowReplacement && state_->preparedEntries) {
            entries.swap(state_->preparedEntries);
            state_->newest.reset();
        } else if (!paste || allowReplacement) {
            entries.swap(state_->newest);
            if (const auto ticket = std::exchange(state_->pendingOffer, 0u)) {
                state_->sending.reset();
                state_->waiting.store(false);
                state_->offerPacket = {'o', char(ticket), char(ticket >> 8), char(ticket >> 16)};
                return state_->offerPacket;
            }
        }
    }
    // An empty replacement discards pending data. If a transaction was already started,
    // a fresh empty transaction tells the receiver to discard its partial copy as well.
    if (entries && (!entries->empty() || state_->sending)) {
        auto sending = std::make_unique<Outbound>();
        sending->entries = std::move(*entries);
        state_->sending = std::move(sending);
    }
    Bytes packet;
    try {
        if (state_->sending) packet = state_->sending->packet();
    } catch (...) { packet = {"x", 1}; }
    if (packet.empty() || packet.front() == 'e' || packet.front() == 'x') {
        state_->sending.reset();
        std::lock_guard lock(state_->mutex);
        state_->waiting.store(state_->newest.has_value());
    }
    return packet;
}
void Clipboard::accept(Bytes packet) {
    if (!state_->window || packet.empty() || packet.size() > clipboardPacket) return;
    const auto kind = packet.front();
    packet = packet.subspan(1);
    try {
        if (state_->host && kind == 'r' && packet.size() == 3) {
            PostMessageW(state_->window, fetchFiles, static_cast<WPARAM>(integer(packet, 3)), 0);
            return;
        }
        if (state_->host && kind == 'c' && packet.empty()) {
            PostMessageW(state_->window, cancelFetch, 0, 0);
            return;
        }
        if (kind == 'b' && packet.empty()) {
            state_->receiving = std::make_unique<Inbound>(GetClipboardSequenceNumber());
            return;
        }
        if (!state_->receiving) return;
        auto& incoming = *state_->receiving;
        switch (kind) {
        case 'f': case 'd': case 'm': incoming.header(kind, packet, state_->folder); break;
        case '+': incoming.body(packet); break;
        case 'e':
            if (packet.empty()) incoming.apply(state_->window, state_->format);
            [[fallthrough]];
        case 'x': default: state_->receiving.reset(); break;
        }
    } catch (...) { state_->receiving.reset(); }
}

} // namespace fw3::transfer::remote
