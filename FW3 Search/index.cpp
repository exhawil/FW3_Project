#include "index.hpp"
#include "../FW3 UI_Core/Fw3FileNameSearch.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <io.h>
#include <map>
#include <numeric>
#include <span>
#include <unordered_map>
#include <unordered_set>

namespace ntfs {
namespace {
using Bytes = std::span<const uint8_t>;
using Buffer = std::span<uint8_t>;
constexpr uint32_t standardInfo = 0x10, attributeList = 0x20, fileName = 0x30, data = 0x80;
constexpr uint16_t inUse = 1, directory = 2;
constexpr uint32_t none = UINT32_MAX;

struct Handle {
    HANDLE value;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
struct AlignedBuffer {
    uint8_t* value;
    explicit AlignedBuffer(size_t size)
        : value(static_cast<uint8_t*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) {
        if (!value) throw std::bad_alloc();
    }
    ~AlignedBuffer() { VirtualFree(value, 0, MEM_RELEASE); }
};

template<class T> T read(Bytes bytes, size_t offset) {
    T value{};
    if (offset <= bytes.size() && sizeof(T) <= bytes.size() - offset)
        memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}
void check(std::stop_token stop) { if (stop.stop_requested()) throw Cancelled{}; }
[[noreturn]] void corrupt() { throw Error{L"NTFS MFT 구조를 읽을 수 없습니다. F5로 다시 시도하세요."}; }
[[noreturn]] void systemError(const wchar_t* message, DWORD code = GetLastError()) {
    throw Error{std::wstring(message) + L" (Windows 오류 " + std::to_wstring(code) + L")"};
}

bool fixRecord(Buffer record, bool alreadyFixedAllowed = false) {
    if (read<uint32_t>(record, 0) != 0x454C4946) return false; // FILE
    const auto offset = read<uint16_t>(record, 4);
    const auto count = read<uint16_t>(record, 6);
    if (count < 2 || offset < 8 || offset + size_t(count) * 2 > record.size() ||
        record.size() % (count - 1) != 0) return false;
    const auto stride = record.size() / (count - 1);
    if (stride < 512 || stride % 512 != 0) return false;
    const auto marker = read<uint16_t>(record, offset);
    bool raw = true, fixed = alreadyFixedAllowed;
    for (size_t i = 1; i < count; ++i) {
        const auto tail = read<uint16_t>(record, stride * i - 2);
        raw &= tail == marker;
        fixed &= tail == read<uint16_t>(record, offset + i * 2);
    }
    if (!raw) return fixed;
    for (size_t i = 1; i < count; ++i)
        memcpy(record.data() + stride * i - 2, record.data() + offset + i * 2, 2);
    return true;
}

template<class Callback> bool attributes(Bytes record, Callback callback) {
    const size_t used = read<uint32_t>(record, 24);
    size_t pos = read<uint16_t>(record, 20);
    if (used > record.size() || pos < 24 || pos > used) return false;
    while (used - pos >= 4) {
        const auto type = read<uint32_t>(record, pos);
        if (type == UINT32_MAX) return true;
        const size_t length = read<uint32_t>(record, pos + 4);
        if (length < 24 || length > used - pos) return false;
        callback(type, record.subspan(pos, length));
        pos += length;
    }
    return false;
}
Bytes residentValue(Bytes attr) {
    if (attr[8] != 0) return {};
    const size_t length = read<uint32_t>(attr, 16), offset = read<uint16_t>(attr, 20);
    if (offset < 24 || offset > attr.size() || length > attr.size() - offset) return {};
    return attr.subspan(offset, length);
}

struct Run { uint64_t start, location, count; };
std::vector<Run> dataRuns(Bytes attr, uint64_t clusterCount) {
    if (attr.size() < 64 || !attr[8]) corrupt();
    size_t pos = read<uint16_t>(attr, 32);
    if (pos < 64 || pos >= attr.size()) corrupt();
    uint64_t vcn = read<uint64_t>(attr, 16), lcn = 0;
    const auto last = read<uint64_t>(attr, 24);
    if (last >= clusterCount || last < vcn) corrupt();
    std::vector<Run> runs;
    while (pos < attr.size() && attr[pos] != 0) {
        const unsigned countBytes = attr[pos] & 15, offsetBytes = attr[pos++] >> 4;
        if (!countBytes || !offsetBytes || countBytes > 8 || offsetBytes > 8 ||
            countBytes + offsetBytes > attr.size() - pos) corrupt();
        uint64_t count = 0, delta = 0;
        for (unsigned i = 0; i < countBytes; ++i) count |= uint64_t(attr[pos++]) << (i * 8);
        for (unsigned i = 0; i < offsetBytes; ++i) delta |= uint64_t(attr[pos++]) << (i * 8);
        if (offsetBytes < 8 && (attr[pos - 1] & 128)) delta |= UINT64_MAX << (offsetBytes * 8);
        lcn += delta; // Unsigned addition applies the sign-extended on-disk delta.
        if (!count || vcn > last || count > last + 1 - vcn ||
            lcn >= clusterCount || count > clusterCount - lcn) corrupt();
        runs.push_back({vcn, lcn, count});
        vcn += count;
    }
    if (pos == attr.size() || vcn != last + 1) corrupt();
    return runs;
}

void readAt(HANDLE volume, uint64_t offset, Buffer out) {
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    DWORD readCount = 0;
    if (!SetFilePointerEx(volume, position, nullptr, FILE_BEGIN) ||
        !ReadFile(volume, out.data(), static_cast<DWORD>(out.size()), &readCount, nullptr))
        systemError(L"MFT 데이터를 읽을 수 없습니다");
    if (readCount != out.size()) corrupt();
}

void readStream(HANDLE volume, uint64_t cluster, const std::vector<Run>& runs,
                uint64_t offset, Buffer out) {
    auto run = std::upper_bound(runs.begin(), runs.end(), offset / cluster,
        [](uint64_t vcn, const Run& candidate) { return vcn < candidate.start; });
    if (run == runs.begin()) corrupt();
    --run;
    while (!out.empty()) {
        if (run == runs.end() || offset < run->start * cluster ||
            offset >= (run->start + run->count) * cluster) corrupt();
        const auto length = static_cast<size_t>(std::min<uint64_t>(out.size(),
            (run->start + run->count) * cluster - offset));
        readAt(volume, run->location * cluster + offset - run->start * cluster, out.first(length));
        out = out.subspan(length);
        offset += length;
        ++run;
    }
}

std::vector<uint8_t> metadataRecord(HANDLE volume, uint64_t id, DWORD recordSize) {
    NTFS_FILE_RECORD_INPUT_BUFFER input{};
    input.FileReferenceNumber.QuadPart = static_cast<LONGLONG>(id & recordMask);
    constexpr auto header = offsetof(NTFS_FILE_RECORD_OUTPUT_BUFFER, FileRecordBuffer);
    std::vector<uint8_t> bytes(sizeof(NTFS_FILE_RECORD_OUTPUT_BUFFER) + recordSize - 1);
    DWORD returned = 0;
    if (!DeviceIoControl(volume, FSCTL_GET_NTFS_FILE_RECORD, &input, sizeof(input), bytes.data(),
        static_cast<DWORD>(bytes.size()), &returned, nullptr)) systemError(L"$MFT 레코드를 열 수 없습니다");
    if (returned < header + recordSize || (read<uint64_t>(bytes, 0) & recordMask) != (id & recordMask) ||
        read<uint32_t>(bytes, 8) != recordSize) corrupt();
    std::vector<uint8_t> record(bytes.begin() + header, bytes.begin() + header + recordSize);
    if (!fixRecord(record, true)) corrupt();
    return record;
}

template<class Callback>
void readAttributeList(HANDLE volume, const NTFS_VOLUME_DATA_BUFFER& geometry, Bytes attribute, Callback consume) {
    if (!attribute[8]) {
        consume(residentValue(attribute));
        return;
    }
    const auto cluster = geometry.BytesPerCluster;
    const auto length = read<uint64_t>(attribute, 48);
    if (!length || length > 64 * 1024 * 1024) corrupt();
    const auto aligned = static_cast<size_t>((length + cluster - 1) / cluster * cluster);
    AlignedBuffer buffer(aligned);
    readStream(volume, cluster, dataRuns(attribute, geometry.TotalClusters.QuadPart), 0, {buffer.value, aligned});
    consume({buffer.value, static_cast<size_t>(length)});
}

std::vector<Run> mftRuns(HANDLE volume, const NTFS_VOLUME_DATA_BUFFER& geometry) {
    const auto cluster = uint64_t(geometry.BytesPerCluster);
    const auto clusters = uint64_t(geometry.TotalClusters.QuadPart);
    const auto recordSize = geometry.BytesPerFileRecordSegment;
    const auto firstCluster = geometry.MftStartLcn.QuadPart;
    if (firstCluster < 0 || uint64_t(firstCluster) >= clusters) corrupt();
    AlignedBuffer first(recordSize);
    Buffer base{first.value, recordSize};
    readAt(volume, uint64_t(firstCluster) * cluster, base);
    if (!fixRecord(base)) base = {}; // A concurrent MFT write can invalidate the raw header.
    std::vector<uint8_t> fallback;
    if (base.empty()) {
        fallback = metadataRecord(volume, 0, recordSize);
        base = fallback;
    }
    std::vector<Run> runs;
    std::vector<uint64_t> extensionRecords;
    const auto parseList = [&](Bytes list) {
        for (size_t i = 0; list.size() - i >= 26;) {
            const size_t length = read<uint16_t>(list, i + 4);
            if (length < 26 || length > list.size() - i) corrupt();
            if (read<uint32_t>(list, i) == data && list[i + 6] == 0) {
                const auto id = read<uint64_t>(list, i + 16);
                if (id & recordMask) extensionRecords.push_back(id);
            }
            i += length;
        }
    };
    const auto appendRuns = [&](Bytes attr) {
        auto more = dataRuns(attr, clusters);
        runs.insert(runs.end(), more.begin(), more.end());
    };
    if (!attributes(base, [&](uint32_t type, Bytes attr) {
        if (type == data && attr[9] == 0) appendRuns(attr);
        if (type == attributeList) readAttributeList(volume, geometry, attr, parseList);
    })) corrupt();
    std::sort(extensionRecords.begin(), extensionRecords.end());
    extensionRecords.erase(std::unique(extensionRecords.begin(), extensionRecords.end()), extensionRecords.end());
    for (auto id : extensionRecords) {
        const auto ext = metadataRecord(volume, id, geometry.BytesPerFileRecordSegment);
        if ((read<uint64_t>(ext, 32) & recordMask) != 0 ||
            read<uint16_t>(ext, 16) != (id >> 48)) corrupt();
        if (!attributes(ext, [&](uint32_t type, Bytes attr) {
            if (type == data && attr[9] == 0) appendRuns(attr);
        })) corrupt();
    }
    std::sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.start < b.start; });
    uint64_t end = 0;
    for (const auto& run : runs) {
        if (run.start != end) corrupt();
        end += run.count;
    }
    if (runs.empty() || end * cluster < uint64_t(geometry.MftValidDataLength.QuadPart)) corrupt();
    return runs;
}

struct Extension { uint64_t base; Metadata metadata; };

bool ingest(Index& index, std::vector<Extension>& extensions, Buffer record, uint64_t id, bool fixed = false,
            std::vector<Entry>* names = nullptr) {
    if (!(read<uint16_t>(record, 22) & inUse) || (!fixed && !fixRecord(record))) return false;
    const auto flags = read<uint16_t>(record, 22);
    const auto base = read<uint64_t>(record, 32);
    Metadata metadata{};
    metadata.flags = flags;
    metadata.sequence = read<uint16_t>(record, 16);
    const auto reference = base ? base : (uint64_t(metadata.sequence) << 48) | id;
    const size_t first = names ? names->size() : index.entries.size();
    if (!attributes(record, [&](uint32_t type, Bytes attr) {
        if (type == standardInfo) {
            const auto value = residentValue(attr);
            metadata.created = read<uint64_t>(value, 0);
            metadata.modified = read<uint64_t>(value, 8);
        } else if (type == data && attr[9] == 0) {
            if (!attr[8]) {
                const auto value = residentValue(attr);
                if (value.data()) metadata.size = value.size();
            } else if (attr.size() >= 64 && read<uint64_t>(attr, 16) == 0)
                metadata.size = read<uint64_t>(attr, 48);
        } else if (type == fileName && (reference & recordMask) >= 16) {
            const auto value = residentValue(attr);
            if (value.size() < 66 || !value[64] || value[65] == 2 || value[65] > 3 ||
                value.size() - 66 < size_t(value[64]) * sizeof(wchar_t)) return;
            std::wstring name(value[64], L'\0');
            memcpy(name.data(), value.data() + 66, name.size() * sizeof(wchar_t));
            Entry entry{read<uint64_t>(value, 0), reference, std::move(name), (flags & directory) != 0};
            if (names) names->push_back(std::move(entry));
            else index.entries.push_back(std::move(entry));
        }
    })) {
        if (names) names->resize(first);
        else index.entries.resize(first);
        return false;
    }
    if (!base) index.metadata.edit(id) = metadata;
    else if (metadata.created || metadata.modified || metadata.size != UINT64_MAX)
        extensions.push_back({base, metadata});
    return true;
}

const Metadata* findRecord(const Index& index, uint64_t reference) {
    const auto id = reference & recordMask;
    if (id >= index.metadata.size()) return nullptr;
    const auto& metadata = index.metadata[id];
    return (metadata.flags & inUse) && metadata.sequence == (reference >> 48) ? &metadata : nullptr;
}

void mergeExtensions(Index& index, const std::vector<Extension>& extensions) {
    for (const auto& extension : extensions) {
        if (!findRecord(index, extension.base)) continue;
        auto& target = index.metadata.edit(extension.base & recordMask);
        if (extension.metadata.created) target.created = extension.metadata.created;
        if (extension.metadata.modified) target.modified = extension.metadata.modified;
        if (extension.metadata.size != UINT64_MAX) target.size = extension.metadata.size;
    }
}

void connect(Index& index, const std::vector<Extension>& extensions, std::stop_token stop) {
    mergeExtensions(index, extensions);
    if (index.entries.size() >= INT_MAX) throw Error{L"한 볼륨의 인덱스 항목 수가 Windows 목록 한도를 넘었습니다."};
    index.children.resize(index.metadata.size(), none);
    index.records.resize(index.metadata.size(), none);
    for (size_t i = 0; i < index.entries.size(); ++i) {
        if ((i & 8191) == 0) check(stop);
        auto& entry = index.entries.edit(i);
        entry.next = none;
        const auto* parent = findRecord(index, entry.parent);
        const auto* item = findRecord(index, entry.record);
        if (!item) continue;
        entry.directory = (item->flags & directory) != 0;
        auto& record = index.records.edit(entry.record & recordMask);
        entry.sameRecord = record;
        record = static_cast<uint32_t>(i);
        if (!parent || !(parent->flags & directory)) continue;
        auto& head = index.children.edit(entry.parent & recordMask);
        entry.next = head;
        head = static_cast<uint32_t>(i);
    }
}

std::shared_ptr<Index> scanRecords(HANDLE volume, uint64_t cluster, size_t recordSize,
                                  uint64_t length, const std::vector<Run>& runs, std::stop_token stop) {
    const auto count = length / recordSize;
    if (count > INT_MAX) corrupt();
    constexpr size_t batch = 8 * 1024 * 1024;
    AlignedBuffer buffer(batch);
    auto index = std::make_shared<Index>();
    index->metadata.resize(static_cast<size_t>(count));
    std::vector<Extension> extensions;
    for (uint64_t offset = 0; offset < length;) {
        check(stop);
        const auto bytes = static_cast<size_t>(std::min<uint64_t>(batch, length - offset));
        readStream(volume, cluster, runs, offset, {buffer.value, bytes});
        for (size_t pos = 0; pos < bytes; pos += recordSize)
            ingest(*index, extensions, {buffer.value + pos, recordSize}, (offset + pos) / recordSize);
        offset += bytes;
    }
    connect(*index, extensions, stop);
    return index;
}

constexpr uint64_t cacheSignature = 0x3158444E49335746; // FW3INDX1
constexpr size_t maximumReplayRecords = 32768;
constexpr int64_t cacheRewriteInterval = 1024 * 1024;
struct CacheHeader {
    uint64_t signature, serial, journal;
    int64_t nextUsn;
    uint64_t records, entries;
};
struct CacheEntry {
    uint64_t parent, record;
    uint32_t length, reserved;
};
static_assert(sizeof(CacheHeader) == 48 && sizeof(CacheEntry) == 24 && sizeof(Metadata) == 32);

struct ReadView {
    const uint8_t* data;
    ~ReadView() { if (data) UnmapViewOfFile(data); }
};

std::shared_ptr<Index> loadCache(const std::filesystem::path& path, uint64_t serial,
                                 uint64_t recordCount, const USN_JOURNAL_DATA_V0& journal,
                                 CacheHeader& header, std::stop_token stop) {
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    LARGE_INTEGER length{};
    if (file.value == INVALID_HANDLE_VALUE || !GetFileSizeEx(file.value, &length) ||
        length.QuadPart < sizeof(header) || uint64_t(length.QuadPart) > SIZE_MAX) return {};
    const auto mapping = CreateFileMappingW(file.value, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!mapping) return {};
    const ReadView view{static_cast<const uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0))};
    CloseHandle(mapping);
    if (!view.data) return {};
    Bytes buffer{view.data, static_cast<size_t>(length.QuadPart)};
    header = read<CacheHeader>(buffer, 0);
    buffer = buffer.subspan(sizeof(header));
    if (header.signature != cacheSignature || header.serial != serial || header.journal != journal.UsnJournalID ||
        header.nextUsn < 0 || header.nextUsn < std::max(journal.FirstUsn, journal.LowestValidUsn) ||
        header.nextUsn > journal.NextUsn || header.records < 16 || header.records > recordCount ||
        header.records > buffer.size() / sizeof(Metadata) || header.entries >= INT_MAX)
        return {};
    const auto metadataBytes = static_cast<size_t>(header.records) * sizeof(Metadata);
    if (header.entries > (buffer.size() - metadataBytes) / (sizeof(CacheEntry) + sizeof(wchar_t))) return {};
    auto index = std::make_shared<Index>();
    index->metadata.resize(static_cast<size_t>(header.records));
    size_t metadataOffset = 0;
    for (const auto& block : index->metadata.blocks()) {
        check(stop);
        const auto bytes = block->size() * sizeof(Metadata);
        std::memcpy(block->data(), buffer.data() + metadataOffset, bytes);
        metadataOffset += bytes;
    }
    buffer = buffer.subspan(metadataBytes);
    for (size_t i = 0; i < header.entries; ++i) {
        if ((i & 8191) == 0) check(stop);
        const auto entry = read<CacheEntry>(buffer, 0);
        if (buffer.size() < sizeof(entry) || !entry.length || entry.length > 255 || entry.reserved ||
            (entry.record & recordMask) >= header.records || buffer.size() - sizeof(entry) < entry.length * sizeof(wchar_t))
            return {};
        std::wstring name(entry.length, L'\0');
        std::memcpy(name.data(), buffer.data() + sizeof(entry), entry.length * sizeof(wchar_t));
        if (name.find(L'\0') != name.npos) return {};
        index->entries.push_back({entry.parent, entry.record, std::move(name), false});
        buffer = buffer.subspan(sizeof(entry) + entry.length * sizeof(wchar_t));
    }
    return buffer.empty() ? index : nullptr;
}

std::optional<USN_JOURNAL_DATA_V0> queryJournal(HANDLE volume) {
    USN_JOURNAL_DATA_V0 journal{};
    DWORD received = 0;
    if (!DeviceIoControl(volume, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &journal, sizeof(journal), &received, nullptr) ||
        received < sizeof(journal) || journal.NextUsn < 0) return std::nullopt;
    return journal;
}

std::unordered_set<uint64_t> changedRecords(HANDLE volume, const USN_JOURNAL_DATA_V0& journal, USN start,
                                            std::stop_token stop) {
    std::unordered_set<uint64_t> changed;
    if (start == journal.NextUsn) return changed;
    // Large gaps are cheaper to handle using the existing sequential MFT scan.
    if (journal.NextUsn - start > 32 * 1024 * 1024) corrupt();
    std::vector<uint8_t> buffer(256 * 1024);
    READ_USN_JOURNAL_DATA_V1 input{};
    input.ReasonMask = UINT32_MAX;
    input.UsnJournalID = journal.UsnJournalID;
    input.MinMajorVersion = input.MaxMajorVersion = 2;
    while (start < journal.NextUsn) {
        check(stop);
        input.StartUsn = start;
        DWORD received = 0;
        if (!DeviceIoControl(volume, FSCTL_READ_USN_JOURNAL, &input, sizeof(input), buffer.data(),
            static_cast<DWORD>(buffer.size()), &received, nullptr) || received < sizeof(USN)) corrupt();
        const Bytes bytes{buffer.data(), received};
        const auto next = read<USN>(bytes, 0);
        if (next <= start) corrupt();
        for (size_t offset = sizeof(USN); offset < bytes.size();) {
            const auto record = bytes.subspan(offset);
            const auto length = read<DWORD>(record, offsetof(USN_RECORD_V2, RecordLength));
            if (length < offsetof(USN_RECORD_V2, FileName) || length > record.size() ||
                read<WORD>(record, offsetof(USN_RECORD_V2, MajorVersion)) != 2) corrupt();
            if (read<USN>(record, offsetof(USN_RECORD_V2, Usn)) >= journal.NextUsn) break;
            const auto id = read<DWORDLONG>(record, offsetof(USN_RECORD_V2, FileReferenceNumber)) & recordMask;
            const auto parent = read<DWORDLONG>(record, offsetof(USN_RECORD_V2, ParentFileReferenceNumber)) & recordMask;
            if (id >= 5) changed.insert(id);
            if (parent >= 5) changed.insert(parent);
            if (changed.size() > maximumReplayRecords) corrupt();
            offset += length;
        }
        start = next;
    }
    return changed;
}

void refreshRecords(HANDLE volume, const NTFS_VOLUME_DATA_BUFFER& geometry, Index& index,
                    const std::unordered_set<uint64_t>& changed, std::stop_token stop,
                    std::vector<uint64_t>* topology = nullptr) {
    if (changed.empty()) return;
    const Index original = index;
    const auto recordSize = geometry.BytesPerFileRecordSegment;
    const auto recordCount = uint64_t(geometry.MftValidDataLength.QuadPart) / recordSize;
    const auto runs = mftRuns(volume, geometry);
    AlignedBuffer storage(recordSize);
    const auto readRecord = [&](uint64_t id) -> Buffer {
        if (id >= recordCount) corrupt();
        const Buffer record{storage.value, recordSize};
        readStream(volume, geometry.BytesPerCluster, runs, id * recordSize, record);
        if (!(read<uint16_t>(record, 22) & inUse)) return {};
        if (!fixRecord(record)) corrupt();
        return record;
    };
    constexpr uint64_t sequenceShift = 48;
    std::unordered_set<uint64_t> parents;
    std::vector<uint32_t> added;
    std::vector<Extension> extensions;
    std::vector<uint64_t> extra;
    std::vector<Entry> names;
    std::vector<uint32_t> oldSlots;
    for (const auto id : changed) {
        check(stop);
        if (id >= recordCount) corrupt();
        if (id >= index.metadata.size()) {
            const auto count = static_cast<size_t>(id + 1);
            index.metadata.resize(count);
            index.records.resize(count, none);
            index.children.resize(count, none);
        }
        oldSlots.clear();
        if (id < original.records.size())
            for (auto slot = original.records[id]; slot != none; slot = original.entries[slot].sameRecord)
                oldSlots.push_back(slot);
        index.metadata.edit(id) = {};
        auto record = readRecord(id);
        names.clear();
        extra.clear();
        if (!record.empty()) {
            if (read<uint64_t>(record, 32)) corrupt();
            const auto base = (uint64_t(read<uint16_t>(record, 16)) << sequenceShift) | id;
            if (!attributes(record, [&](uint32_t type, Bytes attr) {
            if (type != attributeList) return;
            readAttributeList(volume, geometry, attr, [&](Bytes list) {
                if (list.empty()) corrupt();
                for (size_t pos = 0; pos < list.size();) {
                    const auto length = read<uint16_t>(list, pos + 4);
                    if (length < 26 || length > list.size() - pos) corrupt();
                    const auto kind = read<uint32_t>(list, pos);
                    const auto reference = read<uint64_t>(list, pos + 16);
                    if (reference != base && (kind == standardInfo || kind == fileName ||
                        (kind == data && !list[pos + 6] && !read<uint64_t>(list, pos + 8))))
                        extra.push_back(reference);
                    pos += length;
                }
            });
            }) || !ingest(index, extensions, record, id, true, &names)) corrupt();
            std::sort(extra.begin(), extra.end());
            extra.erase(std::unique(extra.begin(), extra.end()), extra.end());
            for (const auto reference : extra) {
                check(stop);
                auto extension = readRecord(reference & recordMask);
                if (extension.empty() || read<uint64_t>(extension, 32) != base ||
                    read<uint16_t>(extension, 16) != (reference >> sequenceShift) ||
                    !ingest(index, extensions, extension, reference & recordMask, true, &names)) corrupt();
            }
        }
        const bool wasDirectory = id < original.metadata.size() && (original.metadata[id].flags & directory);
        const bool isDirectory = (index.metadata[id].flags & directory) != 0;
        if (topology && (wasDirectory || isDirectory)) {
            const bool moved = wasDirectory != isDirectory || oldSlots.size() != names.size() ||
                std::any_of(names.begin(), names.end(), [&](const Entry& name) {
                    return std::none_of(oldSlots.begin(), oldSlots.end(), [&](uint32_t slot) {
                        const auto& old = original.entries[slot];
                        return old.record == name.record && old.parent == name.parent && old.name == name.name;
                    });
                });
            if (moved) topology->push_back(id);
        }
        for (const auto slot : oldSlots) {
            parents.insert(original.entries[slot].parent & recordMask);
            index.entries.edit(slot) = {};
            index.freeEntries.push_back(slot);
        }
        uint32_t head = none;
        for (auto& name : names) {
            parents.insert(name.parent & recordMask);
            name.directory = isDirectory;
            name.sameRecord = head;
            if (index.freeEntries.empty()) {
                if (index.entries.size() >= INT_MAX) corrupt();
                head = static_cast<uint32_t>(index.entries.size());
                index.entries.push_back(std::move(name));
            } else {
                head = index.freeEntries.back();
                index.freeEntries.pop_back();
                index.entries.edit(head) = std::move(name);
            }
            added.push_back(head);
        }
        index.records.edit(id) = head;
        if (wasDirectory != isDirectory || (wasDirectory && isDirectory &&
            original.metadata[id].sequence != index.metadata[id].sequence)) parents.insert(id);
    }
    mergeExtensions(index, extensions);
    for (const auto parent : parents) {
        if (parent >= index.children.size()) continue;
        uint32_t head = none, last = none;
        if (parent < original.children.size()) {
            for (auto slot = original.children[parent]; slot != none; slot = original.entries[slot].next) {
                const auto& entry = original.entries[slot];
                if (changed.contains(entry.record & recordMask)) continue;
                const auto* metadata = findRecord(index, entry.parent);
                if (!metadata || !(metadata->flags & directory)) continue;
                if (last == none) head = slot;
                else if (index.entries[last].next != slot) index.entries.edit(last).next = slot;
                last = slot;
            }
        }
        if (last != none && index.entries[last].next != none) index.entries.edit(last).next = none;
        index.children.edit(parent) = head;
    }
    for (const auto slot : added) {
        auto& entry = index.entries.edit(slot);
        const auto* parent = findRecord(index, entry.parent);
        if (!parent || !(parent->flags & directory)) continue;
        auto& head = index.children.edit(entry.parent & recordMask);
        entry.next = head;
        head = slot;
    }
}

NTFS_VOLUME_DATA_BUFFER volumeGeometry(HANDLE volume) {
    NTFS_VOLUME_DATA_BUFFER geometry{};
    DWORD returned = 0;
    if (!DeviceIoControl(volume, FSCTL_GET_NTFS_VOLUME_DATA, nullptr, 0, &geometry,
        sizeof(geometry), &returned, nullptr)) systemError(L"NTFS 볼륨 정보를 읽을 수 없습니다");
    const auto recordSize = geometry.BytesPerFileRecordSegment;
    const auto sector = geometry.BytesPerSector, cluster = geometry.BytesPerCluster;
    const auto length = geometry.MftValidDataLength.QuadPart;
    if (returned < sizeof(geometry) || sector < 512 || !std::has_single_bit(sector) ||
        cluster < sector || !std::has_single_bit(cluster) || recordSize < sector ||
        recordSize > 65536 || !std::has_single_bit(recordSize) || length <= 0 || length % recordSize ||
        geometry.TotalClusters.QuadPart <= 0 || uint64_t(geometry.TotalClusters.QuadPart) > uint64_t(INT64_MAX) / cluster ||
        uint64_t(length) / recordSize > INT_MAX) corrupt();
    return geometry;
}

int compareName(std::wstring_view a, std::wstring_view b) {
    if (a.empty() || b.empty()) return int(b.empty()) - int(a.empty());
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
        static_cast<int>(b.size()), TRUE) - CSTR_EQUAL;
}
bool matches(std::wstring_view value, std::wstring_view query, DWORD flags = FIND_FROMSTART) {
    return fw3::file_search::contains(value,query,flags);
}

std::wstring pathForOpen(const std::wstring& path) {
    if (path.size() < MAX_PATH || path.starts_with(L"\\\\?\\") || path.starts_with(L"\\\\.\\")) return path;
    std::wstring absolute(32768, L'\0');
    const auto length = GetFullPathNameW(path.c_str(), static_cast<DWORD>(absolute.size()), absolute.data(), nullptr);
    if (!length || length >= absolute.size()) return path;
    absolute.resize(length);
    if (absolute.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + absolute.substr(2);
    return L"\\\\?\\" + absolute;
}
}

Folder identify(const std::wstring& path) {
    const auto openPath = pathForOpen(path);
    Handle handle{CreateFileW(openPath.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE |
        FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr)};
    if (handle.value == INVALID_HANDLE_VALUE) systemError(L"선택한 폴더를 열 수 없습니다");
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle.value, &info)) systemError(L"폴더 ID를 확인할 수 없습니다");
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) throw Error{L"폴더 경로를 선택하세요."};
    wchar_t fileSystem[32]{};
    if (!GetVolumeInformationByHandleW(handle.value, nullptr, 0, nullptr, nullptr, nullptr,
        fileSystem, ARRAYSIZE(fileSystem)) || _wcsicmp(fileSystem, L"NTFS") != 0)
        throw Error{L"로컬 NTFS 볼륨의 폴더를 선택하세요."};
    std::wstring finalPath(32768, L'\0');
    const auto length = GetFinalPathNameByHandleW(handle.value, finalPath.data(),
        static_cast<DWORD>(finalPath.size()), VOLUME_NAME_GUID);
    if (!length || length >= finalPath.size())
        throw Error{L"로컬 NTFS 볼륨의 경로를 확인할 수 없습니다."};
    const auto end = finalPath.find(L'}');
    if (end == std::wstring::npos) corrupt();
    const uint64_t id = (uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
    return {finalPath.substr(0, end + 1), path, id};
}

IndexLoad readCachedIndex(const std::wstring& volume, const std::filesystem::path& cacheFile,
                          bool rebuild, std::stop_token stop) {
    Handle handle{CreateFileW(volume.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, 0, nullptr)};
    if (handle.value == INVALID_HANDLE_VALUE) systemError(L"NTFS 볼륨을 열 수 없습니다. 관리자 권한이 필요합니다");
    auto journal = cacheFile.empty() ? std::optional<USN_JOURNAL_DATA_V0>{} : queryJournal(handle.value);
    auto geometry = volumeGeometry(handle.value);
    if (journal && !rebuild) {
        try {
            CacheHeader header{};
            const auto serial = static_cast<uint64_t>(geometry.VolumeSerialNumber.QuadPart);
            const auto records = uint64_t(geometry.MftValidDataLength.QuadPart) / geometry.BytesPerFileRecordSegment;
            if (auto index = loadCache(cacheFile, serial, records, *journal, header, stop)) {
                const auto changed = changedRecords(handle.value, *journal, header.nextUsn, stop);
                connect(*index, {}, stop);
                refreshRecords(handle.value, geometry, *index, changed, stop);
                IndexLoad result{std::move(index), {}, changed.size(),
                    CacheCheckpoint{cacheFile, serial, journal->UsnJournalID, journal->NextUsn}};
                if (!changed.empty() && journal->NextUsn - header.nextUsn >= cacheRewriteInterval)
                    result.checkpoint = CacheCheckpoint{cacheFile, serial, journal->UsnJournalID, journal->NextUsn};
                return result;
            }
        } catch (const Error&) {
            // A reset, truncated journal or changed file during a record read can invalidate replay.
        }
        journal = queryJournal(handle.value);
        geometry = volumeGeometry(handle.value);
    }
    const auto runs = mftRuns(handle.value, geometry);
    IndexLoad result{scanRecords(handle.value, geometry.BytesPerCluster, geometry.BytesPerFileRecordSegment,
        uint64_t(geometry.MftValidDataLength.QuadPart), runs, stop), {}, {}, {}};
    // Checkpoint before the scan so that the next run replays changes concurrent with it.
    if (journal) result.checkpoint = CacheCheckpoint{cacheFile,
        static_cast<uint64_t>(geometry.VolumeSerialNumber.QuadPart), journal->UsnJournalID, journal->NextUsn};
    result.cursor = result.checkpoint;
    return result;
}

std::shared_ptr<Index> readIndex(const std::wstring& volume, std::stop_token stop) {
    return readCachedIndex(volume, {}, true, stop).index;
}

LiveUpdate pollIndex(const std::wstring& volume, const std::shared_ptr<const Index>& index,
                     const CacheCheckpoint& cursor, std::stop_token stop) {
    Handle handle{CreateFileW(volume.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, 0, nullptr)};
    LiveUpdate result;
    if (handle.value == INVALID_HANDLE_VALUE) { result.journalLost = true; return result; }
    const auto journal = queryJournal(handle.value);
    if (!journal || journal->UsnJournalID != cursor.journal || journal->NextUsn < cursor.nextUsn ||
        cursor.nextUsn < std::max(journal->FirstUsn, journal->LowestValidUsn)) {
        result.journalLost = true;
        return result;
    }
    if (journal->NextUsn == cursor.nextUsn) return result;
    result.cursor = CacheCheckpoint{cursor.file, cursor.serial, cursor.journal, journal->NextUsn};
    try {
        auto changed = changedRecords(handle.value, *journal, cursor.nextUsn, stop);
        if (changed.empty()) return result;
        const auto geometry = volumeGeometry(handle.value);
        if (static_cast<uint64_t>(geometry.VolumeSerialNumber.QuadPart) != cursor.serial) corrupt();
        auto updated = std::make_shared<Index>(*index);
        std::vector<uint64_t> directories;
        refreshRecords(handle.value, geometry, *updated, changed, stop, &directories);
        result.topologyChanged = !directories.empty();
        for (const Index* snapshot : {index.get(), static_cast<const Index*>(updated.get())}) {
            std::vector<uint64_t> pending = directories;
            std::unordered_set<uint64_t> visited;
            while (!pending.empty() && !result.rebuildView) {
                check(stop);
                const auto parent = pending.back();
                pending.pop_back();
                if (parent >= snapshot->children.size() || !visited.insert(parent).second) continue;
                for (auto slot = snapshot->children[parent]; slot != none; slot = snapshot->entries[slot].next) {
                    const auto& child = snapshot->entries[slot];
                    const auto record = child.record & recordMask;
                    changed.insert(record);
                    if (child.directory) pending.push_back(record);
                    if (changed.size() > 250000) {
                        result.rebuildView = true;
                        break;
                    }
                }
            }
        }
        result.changed.assign(changed.begin(), changed.end());
        result.index = std::move(updated);
    } catch (const Error&) {
        result.cursor.reset();
        result.journalLost = true;
    }
    return result;
}

bool saveIndexCache(const Index& index, const CacheCheckpoint& checkpoint, std::stop_token stop) {
    if (stop.stop_requested()) return false;
    std::error_code error;
    std::filesystem::create_directories(checkpoint.file.parent_path(), error);
    if (error) return false;
    auto temporary = checkpoint.file;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L".tmp";
    std::vector<char> buffer(1024 * 1024);
    FILE* stream = nullptr;
    if (_wfopen_s(&stream, temporary.c_str(), L"wbx")) return false;
    (void)setvbuf(stream, buffer.data(), _IOFBF, buffer.size());
    const auto write = [stream](const void* bytes, size_t size) { return std::fwrite(bytes, 1, size, stream) == size; };
    const CacheHeader header{cacheSignature, checkpoint.serial, checkpoint.journal, checkpoint.nextUsn,
        index.metadata.size(), index.entries.size() - index.freeEntries.size()};
    bool complete = write(&header, sizeof(header));
    for (const auto& block : index.metadata.blocks()) {
        if (!complete) break;
        complete = !stop.stop_requested() && write(block->data(), block->size() * sizeof(Metadata));
    }
    for (size_t i = 0; complete && i < index.entries.size(); ++i) {
        const auto& entry = index.entries[i];
        if (!entry.record) continue;
        const CacheEntry record{entry.parent, entry.record, static_cast<uint32_t>(entry.name.size()), 0};
        complete = ((i & 8191) || !stop.stop_requested()) && write(&record, sizeof(record)) &&
            write(entry.name.data(), entry.name.size() * sizeof(wchar_t));
    }
    complete = complete && !stop.stop_requested() && std::fflush(stream) == 0 && _commit(_fileno(stream)) == 0;
    const bool closed = std::fclose(stream) == 0;
    if (complete && closed && !stop.stop_requested() &&
        MoveFileExW(temporary.c_str(), checkpoint.file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temporary.c_str());
    return false;
}

static uint64_t folderRecord(const Index& index, const Folder& folder) {
    const auto root = folder.record & recordMask;
    if (root >= index.metadata.size() || !(index.metadata[root].flags & directory) ||
        ((folder.record >> 48) && !findRecord(index, folder.record)))
        throw Error{L"현재 인덱스에 이 폴더가 없습니다. F5로 갱신하세요."};
    return root;
}

void FileTotal::add(uint64_t bytes) {
    if (bytes == UINT64_MAX) {
        ++unknownFileSizes;
        return;
    }
    merge({bytes});
}

void FileTotal::merge(const FileTotal& child) {
    unknownFileSizes += child.unknownFileSizes;
    if (child.sizeOverflow || child.totalBytes > UINT64_MAX - totalBytes) {
        totalBytes = UINT64_MAX;
        sizeOverflow = true;
    } else totalBytes += child.totalBytes;
}

std::wstring_view extensionOf(std::wstring_view name) {
    return fw3::file_search::extension(name);
}

Filter makeFilter(std::wstring query, ItemKind kind, std::wstring_view extensionText) {
    return {fw3::file_search::query_text(query),kind,
        kind == ItemKind::Folders ? std::vector<std::wstring>{} : fw3::file_search::extensions(extensionText)};
}

static bool matchesExtension(std::wstring_view name,const Filter& filter) {
    return fw3::file_search::matches_extension(name,filter.extensions);
}

bool catalogNameMatches(std::wstring_view name,const Filter& filter) {
    return matchesExtension(name,filter) && (filter.query.empty() || matches(name,filter.query));
}

std::wstring excludePath(std::wstring_view text) {
    if (text.empty()) return {};
    std::wstring path(text);
    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.starts_with(L"\\\\?\\UNC\\")) path = L"\\\\" + path.substr(8);
    else if (path.starts_with(L"\\\\?\\")) path.erase(0, 4);
    const auto required = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!required || required > 32768) return {};
    std::wstring absolute(required, L'\0');
    const auto count = GetFullPathNameW(path.c_str(), required, absolute.data(), nullptr);
    if (!count || count >= required) return {};
    absolute.resize(count);
    while (absolute.size() > 3 && absolute.back() == L'\\') absolute.pop_back();
    return absolute;
}

static bool excludedPath(std::wstring_view path, const std::vector<std::wstring>& excluded) {
    for (const auto& prefix : excluded) {
        if (prefix.empty() || path.size() < prefix.size()) continue;
        if (path.size() != prefix.size() && prefix.back() != L'\\' && path[prefix.size()] != L'\\') continue;
        if (!compareName(path.substr(0, prefix.size()), prefix)) return true;
    }
    return false;
}

static void appendName(std::wstring& path, std::wstring_view name) {
    if (!path.ends_with(L'\\')) path += L'\\';
    path += name;
}

Listing collect(std::shared_ptr<const Index> index, const Folder& folder, bool recursive, std::stop_token stop,
                const std::vector<std::wstring>& excluded) {
    const auto root = folderRecord(*index, folder);
    auto locations = std::make_shared<IndexBlocks<std::wstring>>();
    const auto rootPath = excluded.empty() ? folder.displayPath : excludePath(folder.displayPath);
    locations->push_back(rootPath);
    Listing listing{std::move(index), locations, {}};
    if (excludedPath(rootPath, excluded)) return listing;
    struct Parent { uint64_t record; uint32_t location; };
    std::vector<Parent> pending{{root, 0}};
    std::vector<bool> visited(recursive ? listing.index->metadata.size() : 0);
    if (recursive) visited[root] = true;
    while (!pending.empty()) {
        const auto parent = pending.back();
        pending.pop_back();
        for (auto i = listing.index->children[parent.record]; i != none; i = listing.index->entries[i].next) {
            if ((listing.rows.size() & 4095) == 0) check(stop);
            const auto& entry = listing.index->entries[i];
            const auto id = entry.record & recordMask;
            std::wstring path;
            if (entry.directory && !excluded.empty()) {
                path = (*locations)[parent.location];
                appendName(path, entry.name);
                if (excludedPath(path, excluded)) continue;
            }
            listing.rows.push_back({i, parent.location});
            if (!entry.directory) listing.total.add(listing.index->metadata[id].size);
            if (!recursive || !entry.directory || listing.index->children[id] == none || visited[id]) continue;
            visited[id] = true;
            if (path.empty()) {
                path = (*locations)[parent.location];
                appendName(path, entry.name);
            }
            pending.push_back({id, static_cast<uint32_t>(locations->size())});
            locations->push_back(std::move(path));
        }
    }
    return listing;
}

static bool dateMatches(const Metadata& meta, const Filter& filter) {
    if (!filter.dateFrom && !filter.dateUntil) return true;
    const auto stamp = filter.dateField == DateField::Created ? meta.created : meta.modified;
    return stamp && stamp >= filter.dateFrom && (!filter.dateUntil || stamp < filter.dateUntil);
}
static bool sizeMatches(uint64_t bytes, const Filter& filter) {
    return bytes >= filter.minSize.value_or(0) && bytes <= filter.maxSize.value_or(UINT64_MAX);
}

Listing filterListing(const Listing& base, const Filter& filter, std::stop_token stop) {
    if (!filter.active()) return base;
    Listing result{base.index, base.locations, {}};
    const auto& query = filter.query;
    const auto slash = query.rfind(L'\\');
    const bool hasPathSeparator = slash != query.npos;
    const auto prefix = hasPathSeparator ? std::wstring_view(query).substr(0, slash + 1) : std::wstring_view{};
    const auto tail = hasPathSeparator ? std::wstring_view(query).substr(slash + 1) : std::wstring_view{};
    enum class PathMatch : uint8_t { Unchecked, None, Full, Prefix };
    std::vector<PathMatch> locationMatches(query.empty() ? 0 : base.locations->size());
    std::wstring parentWithSeparator;
    const bool sizeFilter = filter.minSize || filter.maxSize;
    const bool metadataFilter = sizeFilter || filter.dateFrom || filter.dateUntil;
    for (size_t i = 0; i < base.rows.size(); ++i) {
        if ((i & 4095) == 0) check(stop);
        const auto row = base.rows[i];
        const auto& entry = base.index->entries[row.entry];
        if ((entry.directory && (filter.kind == ItemKind::Files || !filter.extensions.empty() || sizeFilter)) ||
            (!entry.directory && filter.kind == ItemKind::Folders)) continue;
        if (metadataFilter) {
            const auto& meta = base.index->metadata[entry.record & recordMask];
            if (sizeFilter && (meta.size == UINT64_MAX || !sizeMatches(meta.size, filter))) continue;
            if (!dateMatches(meta, filter)) continue;
        }
        if (!matchesExtension(entry.name,filter)) continue;
        if (!query.empty() && (hasPathSeparator || !matches(entry.name, query))) {
            auto& pathMatch = locationMatches[row.location];
            if (pathMatch == PathMatch::Unchecked) {
                const auto& location = (*base.locations)[row.location];
                if (hasPathSeparator) {
                    std::wstring_view parent = location;
                    if (!parent.ends_with(L'\\')) {
                        parentWithSeparator.assign(location);
                        parentWithSeparator += L'\\';
                        parent = parentWithSeparator;
                    }
                    if (matches(parent, query)) pathMatch = PathMatch::Full;
                    else if (matches(parent, prefix, FIND_ENDSWITH)) pathMatch = PathMatch::Prefix;
                    else pathMatch = PathMatch::None;
                } else pathMatch = matches(location, query) ? PathMatch::Full : PathMatch::None;
            }
            if (pathMatch != PathMatch::Full &&
                !(pathMatch == PathMatch::Prefix && matches(entry.name, tail, FIND_STARTSWITH))) continue;
        }
        result.rows.push_back(row);
        if (!entry.directory) result.total.add(base.index->metadata[entry.record & recordMask].size);
    }
    return result;
}

const std::wstring& FolderTree::name(uint32_t node) const {
    return node ? index->entries[nodes[node].entry].name : rootPath;
}

std::wstring FolderTree::fullPath(uint32_t node) const {
    auto path = rootPath;
    std::vector<uint32_t> parts;
    for (; node; node = nodes[node].parent) parts.push_back(node);
    for (auto part = parts.rbegin(); part != parts.rend(); ++part) {
        if (!path.ends_with(L'\\')) path += L'\\';
        path += name(*part);
    }
    return path;
}

FolderTree collectTree(std::shared_ptr<const Index> index, const Folder& folder, std::stop_token stop,
                       const std::vector<std::wstring>& excluded) {
    const auto root = folderRecord(*index, folder);
    FolderTree tree{std::move(index), excluded.empty() ? folder.displayPath : excludePath(folder.displayPath), {TreeNode{}}, root};
    if (excludedPath(tree.rootPath, excluded)) { tree.nodes.clear(); return tree; }
    std::vector<bool> visited(tree.index->metadata.size());
    visited[root] = true;
    size_t processed = 0;
    for (uint32_t node = 0; node < tree.nodes.size(); ++node) {
        check(stop);
        const auto record = node ? tree.index->entries[tree.nodes[node].entry].record & recordMask : root;
        const auto depth = tree.nodes[node].depth + 1;
        const auto first = static_cast<uint32_t>(tree.nodes.size());
        const auto path = excluded.empty() ? std::wstring{} : tree.fullPath(node);
        FileTotal total;
        for (auto i = tree.index->children[record]; i != none; i = tree.index->entries[i].next) {
            if ((++processed & 4095) == 0) check(stop);
            const auto& entry = tree.index->entries[i];
            const auto id = entry.record & recordMask;
            if (!entry.directory) total.add(tree.index->metadata[id].size);
            else if (!visited[id]) {
                if (!excluded.empty()) {
                    auto child = path;
                    appendName(child, entry.name);
                    if (excludedPath(child, excluded)) continue;
                }
                visited[id] = true;
                tree.nodes.push_back({i, node, depth});
            }
        }
        auto& parent = tree.nodes[node];
        parent.firstChild = first;
        parent.childCount = static_cast<uint32_t>(tree.nodes.size()) - first;
        parent.total = total;
    }
    for (size_t i = tree.nodes.size() - 1; i > 0; --i) {
        if ((i & 4095) == 0) check(stop);
        const auto& child = tree.nodes[i];
        tree.nodes[child.parent].total.merge(child.total);
    }
    return tree;
}

TreeOrder orderTree(std::shared_ptr<const FolderTree> tree, int column, bool descending,
                    std::stop_token stop, Filter filter) {
    TreeOrder order{std::move(tree), {}};
    const auto count = order.tree->nodes.size();
    if (!count) { order.filter = std::move(filter); return order; }
    order.children.resize(count);
    order.nextSibling.resize(count, none);
    order.firstVisibleChild.resize(count, none);
    order.filter = std::move(filter);
    const auto& query = order.filter.query;
    std::vector<uint8_t> included;
    if (order.filter.active()) {
        const bool pathQuery = query.find(L'\\') != std::wstring::npos;
        std::vector<uint8_t> pathMatches(query.empty() ? 0 : count);
        included.resize(count);
        order.searchExpanded.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            if ((i & 4095) == 0) check(stop);
            const auto& node = order.tree->nodes[i];
            if (!pathMatches.empty()) {
                pathMatches[i] = (i && pathMatches[node.parent]) ||
                    (pathQuery ? matches(order.tree->fullPath(i), query) : matches(order.tree->name(i), query));
                if (!pathMatches[i]) continue;
            }
            const auto record = i ? order.tree->index->entries[node.entry].record & recordMask : order.tree->rootRecord;
            included[i] = dateMatches(order.tree->index->metadata[record], order.filter) &&
                sizeMatches(node.total.totalBytes, order.filter) && !(node.total.sizeOverflow && order.filter.maxSize);
            order.matches += included[i];
        }
        for (size_t i = count - 1; i > 0; --i) {
            if (!included[i]) continue;
            const auto parent = order.tree->nodes[i].parent;
            included[parent] = 1;
            order.searchExpanded[parent] = 1;
        }
    } else order.matches = count;
    std::iota(order.children.begin(), order.children.end(), 0u);
    size_t operations = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto& node = order.tree->nodes[i];
        if ((++operations & 4095) == 0) check(stop);
        if (!node.childCount) continue;
        const auto first = order.children.begin() + node.firstChild;
        const auto end = first + node.childCount;
        const auto last = included.empty() ? end :
            std::remove_if(first, end, [&](uint32_t child) { return !included[child]; });
        std::sort(first, last, [&](uint32_t a, uint32_t b) {
            if ((++operations & 8191) == 0) check(stop);
            const auto& x = order.tree->nodes[a].total;
            const auto& y = order.tree->nodes[b].total;
            if (column == 1 && x.totalBytes != y.totalBytes)
                return descending ? x.totalBytes > y.totalBytes : x.totalBytes < y.totalBytes;
            const auto compared = compareName(order.tree->name(a), order.tree->name(b));
            if (compared == 0) return a < b;
            return column == 0 && descending ? compared > 0 : compared < 0;
        });
        if (first != last) {
            order.firstVisibleChild[i] = *first;
            for (auto child = first + 1; child != last; ++child) order.nextSibling[*(child - 1)] = *child;
        }
    }
    return order;
}

static std::wstring_view rowExtension(const Entry& entry) {
    return entry.directory ? std::wstring_view{} : extensionOf(entry.name);
}

static uint64_t numericSortKey(const Listing& listing, const Entry& entry, int column) {
    const auto& meta = listing.index->metadata[entry.record & recordMask];
    if (column == sizeColumn) return entry.directory ? UINT64_MAX : meta.size;
    return column == createdColumn ? meta.created : meta.modified;
}

static void sortExtensions(Listing& listing, bool descending, std::stop_token stop) {
    const auto less = [](std::wstring_view a, std::wstring_view b) {
        return a != b && compareName(a, b) < 0;
    };
    std::map<std::wstring_view, uint32_t, decltype(less)> groups(less);
    struct RankedRow { Row row; uint32_t group; };
    std::vector<RankedRow> ranked;
    ranked.reserve(listing.rows.size());
    size_t operations = 0;
    for (const auto& row : listing.rows) {
        if ((++operations & 4095) == 0) check(stop);
        const auto& entry = listing.index->entries[row.entry];
        const auto ext = rowExtension(entry);
        const auto group = groups.try_emplace(ext, static_cast<uint32_t>(groups.size())).first;
        ranked.push_back({row, group->second});
    }
    std::vector<uint32_t> ranks(groups.size());
    uint32_t rank = 0;
    for (const auto& group : groups) ranks[group.second] = rank++;
    std::sort(ranked.begin(), ranked.end(), [&](const RankedRow& a, const RankedRow& b) {
        if ((++operations & 8191) == 0) check(stop);
        const auto x = ranks[a.group], y = ranks[b.group];
        if (x != y) return descending ? x > y : x < y;
        return a.row.entry < b.row.entry;
    });
    for (size_t i = 0; i < ranked.size(); ++i) listing.rows[i] = ranked[i].row;
}

void sort(Listing& listing, int column, bool descending, std::stop_token stop) {
    check(stop);
    if (listing.rows.size() < 2) return;
    if (column == extensionColumn) { sortExtensions(listing, descending, stop); return; }
    size_t comparisons = 0;
    if (column != nameColumn && column != locationColumn && listing.rows.size() >= 4096) {
        struct KeyedRow { Row row; uint64_t key; };
        std::vector<KeyedRow> keyed;
        keyed.reserve(listing.rows.size());
        for (const auto row : listing.rows) {
            if ((keyed.size() & 4095) == 0) check(stop);
            keyed.push_back({row, numericSortKey(listing, listing.index->entries[row.entry], column)});
        }
        const bool unknownLast = column == sizeColumn;
        std::sort(keyed.begin(), keyed.end(), [&](const KeyedRow& a, const KeyedRow& b) {
            if ((++comparisons & 8191) == 0) check(stop);
            if (a.key == b.key) return a.row.entry < b.row.entry;
            if (unknownLast && (a.key == UINT64_MAX || b.key == UINT64_MAX)) return b.key == UINT64_MAX;
            return descending ? a.key > b.key : a.key < b.key;
        });
        for (size_t i = 0; i < keyed.size(); ++i) {
            if ((i & 4095) == 0) check(stop);
            listing.rows[i] = keyed[i].row;
        }
        return;
    }
    std::vector<uint32_t> ranks;
    const auto& locations = *listing.locations;
    if (column == locationColumn) {
        std::vector<uint32_t> ordered(locations.size());
        for (uint32_t i = 0; i < ordered.size(); ++i) ordered[i] = i;
        std::sort(ordered.begin(), ordered.end(), [&](uint32_t a, uint32_t b) {
            if ((++comparisons & 8191) == 0) check(stop);
            return compareName(locations[a], locations[b]) < 0;
        });
        ranks.resize(ordered.size());
        uint32_t rank = 0;
        for (size_t i = 0; i < ordered.size(); ++i) {
            if (i && compareName(locations[ordered[i - 1]], locations[ordered[i]]) != 0)
                ++rank;
            ranks[ordered[i]] = rank;
        }
    }
    std::sort(listing.rows.begin(), listing.rows.end(), [&](const Row& a, const Row& b) {
        if ((++comparisons & 8191) == 0) check(stop);
        const auto& left = listing.index->entries[a.entry];
        const auto& right = listing.index->entries[b.entry];
        int order = 0;
        if (column == nameColumn) order = compareName(left.name, right.name);
        else if (column == locationColumn)
            order = (ranks[a.location] > ranks[b.location]) - (ranks[a.location] < ranks[b.location]);
        else {
            const auto x = numericSortKey(listing, left, column);
            const auto y = numericSortKey(listing, right, column);
            if (column == sizeColumn && (x == UINT64_MAX || y == UINT64_MAX) && x != y) return y == UINT64_MAX;
            order = (x > y) - (x < y);
        }
        if (order) return descending ? order > 0 : order < 0;
        return a.entry < b.entry;
    });
}

static std::optional<std::wstring> parentPath(const Index& index, uint64_t directoryId,
                                               uint64_t root, std::wstring_view rootPath, bool recursive) {
    if (!recursive && (directoryId & recordMask) != root) return std::nullopt;
    std::vector<std::wstring_view> names;
    while ((directoryId & recordMask) != root) {
        const auto* folder = findRecord(index, directoryId);
        if (!folder || !(folder->flags & directory) || names.size() >= 1024) return std::nullopt;
        const auto entry = index.records[directoryId & recordMask];
        if (entry == none) return std::nullopt;
        names.push_back(index.entries[entry].name);
        directoryId = index.entries[entry].parent;
    }
    if (!findRecord(index, directoryId)) return std::nullopt;
    std::wstring path(rootPath);
    for (auto it = names.rbegin(); it != names.rend(); ++it) appendName(path, *it);
    return path;
}

static int compareRowKeys(const Listing& listing, Row a, Row b, int column) {
    if (column == locationColumn) return compareName((*listing.locations)[a.location], (*listing.locations)[b.location]);
    const auto& left = listing.index->entries[a.entry];
    const auto& right = listing.index->entries[b.entry];
    if (column == nameColumn) return compareName(left.name, right.name);
    if (column == extensionColumn) return compareName(rowExtension(left), rowExtension(right));
    const auto x = numericSortKey(listing, left, column), y = numericSortKey(listing, right, column);
    return (x > y) - (x < y);
}

static bool unknownSize(const Listing& listing, Row row) {
    return numericSortKey(listing, listing.index->entries[row.entry], sizeColumn) == UINT64_MAX;
}

void reverseSort(Listing& listing, int column, std::stop_token stop) {
    check(stop);
    auto& rows = listing.rows;
    // The unknown-size group stays at the end in both directions.
    const auto end = column == sizeColumn ? std::partition_point(rows.begin(), rows.end(),
        [&](Row row) { return !unknownSize(listing, row); }) : rows.end();
    // Reverse within each tie group first so its entry-ID order survives the full reversal.
    size_t operations = 0;
    const auto reverse = [&](auto first, auto last) {
        while (first != last && first != --last) {
            if ((++operations & 4095) == 0) check(stop);
            std::iter_swap(first++, last);
        }
    };
    for (auto first = rows.begin(); first != end;) {
        auto last = first + 1;
        while (last != end) {
            if ((++operations & 4095) == 0) check(stop);
            if (compareRowKeys(listing, *(last - 1), *last, column)) break;
            ++last;
        }
        if (first == rows.begin() && last == end) return;
        reverse(first, last);
        first = last;
    }
    reverse(rows.begin(), end);
}

static bool rowBefore(const Listing& listing, Row a, Row b, int column, bool descending) {
    const auto order = compareRowKeys(listing, a, b, column);
    if (column == sizeColumn && order) {
        const bool leftUnknown = unknownSize(listing, a), rightUnknown = unknownSize(listing, b);
        if (leftUnknown != rightUnknown) return rightUnknown;
    }
    if (order) return descending ? order > 0 : order < 0;
    return a.entry < b.entry;
}

Listing updateListing(const Listing& previous, const LiveUpdate& update, const Folder& folder, bool recursive,
                      const Filter& filter, int column, bool descending,
                      const std::vector<std::wstring>& excluded, std::stop_token stop) {
    const auto root = folderRecord(*update.index, folder);
    auto locations = std::make_shared<IndexBlocks<std::wstring>>(*previous.locations);
    Listing current{update.index, locations, {}};
    const auto& rootPath = (*previous.locations)[0];
    if (excludedPath(rootPath, excluded)) return current;
    std::unordered_set<uint64_t> changed(update.changed.begin(), update.changed.end());
    std::unordered_map<uint64_t, uint32_t> parentLocations;
    FileTotal removed;
    current.rows.reserve(previous.rows.size());
    for (size_t i = 0; i < previous.rows.size(); ++i) {
        if ((i & 8191) == 0) check(stop);
        const auto row = previous.rows[i];
        const auto& entry = previous.index->entries[row.entry];
        if (!changed.contains(entry.record & recordMask)) {
            current.rows.push_back(row);
            continue;
        }
        if (!update.topologyChanged) parentLocations.emplace(entry.parent, row.location);
        if (!entry.directory) removed.add(previous.index->metadata[entry.record & recordMask].size);
    }
    Listing additions{update.index, locations, {}};
    for (const auto record : update.changed) {
        check(stop);
        if (record >= update.index->records.size()) continue;
        for (auto slot = update.index->records[record]; slot != none; slot = update.index->entries[slot].sameRecord) {
            const auto& entry = update.index->entries[slot];
            auto where = parentLocations.find(entry.parent);
            if (where == parentLocations.end()) {
                auto path = parentPath(*update.index, entry.parent, root, rootPath, recursive);
                uint32_t location = none;
                if (path && !excludedPath(*path, excluded)) {
                    location = static_cast<uint32_t>(locations->size());
                    locations->push_back(std::move(*path));
                }
                where = parentLocations.emplace(entry.parent, location).first;
            }
            if (where->second == none) continue;
            if (entry.directory && !excluded.empty()) {
                auto path = (*locations)[where->second];
                appendName(path, entry.name);
                if (excludedPath(path, excluded)) continue;
            }
            additions.rows.push_back({slot, where->second});
            if (!entry.directory) additions.total.add(update.index->metadata[record].size);
        }
    }
    if (filter.active()) additions = filterListing(additions, filter, stop);
    const auto before = [&](Row a, Row b) { return rowBefore(current, a, b, column, descending); };
    std::sort(additions.rows.begin(), additions.rows.end(), before);
    if (!additions.rows.empty()) {
        std::vector<Row> merged;
        merged.reserve(current.rows.size() + additions.rows.size());
        auto start = current.rows.begin();
        for (const auto row : additions.rows) {
            const auto position = std::lower_bound(start, current.rows.end(), row, before);
            merged.insert(merged.end(), start, position);
            merged.push_back(row);
            start = position;
        }
        merged.insert(merged.end(), start, current.rows.end());
        current.rows = std::move(merged);
    }
    if (!previous.total.sizeOverflow) {
        current.total = {previous.total.totalBytes - removed.totalBytes,
                         previous.total.unknownFileSizes - removed.unknownFileSizes};
        current.total.merge(additions.total);
    } else {
        size_t rows = 0;
        for (const auto row : current.rows) {
            if ((rows++ & 8191) == 0) check(stop);
            const auto& entry = current.index->entries[row.entry];
            if (!entry.directory) current.total.add(current.index->metadata[entry.record & recordMask].size);
        }
    }
    return current;
}
}
