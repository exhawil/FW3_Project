#include "file_state.hpp"
#include "Fw3Data.hpp"

#include <bcrypt.h>
#include <algorithm>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

namespace fw3::text {
namespace {

constexpr wchar_t storage[] = L"FW3 TextView\\Files";
constexpr DWORD colorCount = 4;
constexpr DWORD maxRecordBytes = 1024 * 1024;
constexpr DWORD pdfMarkKind = 2;
struct Header { DWORD version, line, color; };
static_assert(sizeof(Mark) == 32);

std::wstring record_name(const std::filesystem::path& path) {
    const auto& source = path.native();
    const auto length = static_cast<int>(source.size());
    const int count = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, source.data(), length,
                                    nullptr, 0, nullptr, nullptr, 0);
    if (!count) return {};
    std::wstring normalized(count, L'\0');
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, source.data(), length,
                      normalized.data(), count, nullptr, nullptr, 0)) return {};

    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    BYTE digest[32]{};
    const auto status = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(normalized.data()),
                                   static_cast<ULONG>(normalized.size() * sizeof(wchar_t)), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) return {};

    constexpr wchar_t hex[] = L"0123456789abcdef";
    std::wstring name;
    name.reserve(sizeof(digest) * 2);
    for (const auto byte : digest) {
        name.push_back(hex[byte >> 4]);
        name.push_back(hex[byte & 15]);
    }
    return name;
}

struct StateLock {
    HANDLE handle = CreateMutexW(nullptr, FALSE, L"Local\\FW3TextView.FileState");
    bool acquired{};
    StateLock() {
        if (!handle) return;
        const auto result = WaitForSingleObject(handle, 100);
        acquired = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~StateLock() {
        if (!handle) return;
        if (acquired) ReleaseMutex(handle);
        CloseHandle(handle);
    }
};

FileState read(const wchar_t* name) {
    FileState result;
    DWORD length{};
    if (!data::read(storage, name, nullptr, length) ||
        length < sizeof(Header) || length > maxRecordBytes || (length - sizeof(Header)) % sizeof(Mark)) return result;
    std::vector<unsigned char> bytes(length);
    if (!data::read(storage, name, bytes.data(), length) ||
        length < sizeof(Header) || (length - sizeof(Header)) % sizeof(Mark)) return result;
    Header header{};
    std::memcpy(&header, bytes.data(), sizeof(header));
    if (header.version != 1 || header.color >= colorCount) return result;
    result.line = header.line;
    result.color = header.color;
    result.marks.resize((length - sizeof(Header)) / sizeof(Mark));
    if (!result.marks.empty()) std::memcpy(result.marks.data(), bytes.data() + sizeof(Header), length - sizeof(Header));
    std::erase_if(result.marks, [](const Mark& mark) {
        return mark.color >= colorCount || mark.preview > pdfMarkKind || mark.range.first >= mark.range.last;
    });
    return result;
}

void write(const wchar_t* name, const FileState& state) {
    const auto size = sizeof(Header) + state.marks.size() * sizeof(Mark);
    if (size > maxRecordBytes) throw std::runtime_error("File highlight storage is full.");
    const Header header{1, state.line, state.color};
    std::vector<BYTE> bytes(size);
    std::memcpy(bytes.data(), &header, sizeof(header));
    if (!state.marks.empty()) std::memcpy(bytes.data() + sizeof(header), state.marks.data(), size - sizeof(header));
    if (!data::write(storage, name, bytes.data(), static_cast<DWORD>(size)))
        throw std::runtime_error("Could not save file state.");
}

} // namespace

FileState read_file_state(const std::filesystem::path& path) {
    const auto name = record_name(path);
    return name.empty() ? FileState{} : read(name.c_str());
}

void save_read_position(const std::filesystem::path& path, uint32_t line) {
    if (!line) return;
    StateLock lock;
    if (!lock.acquired) return;
    const auto name = record_name(path);
    if (name.empty()) return;
    auto state = read(name.c_str());
    if (state.line != line) {
        state.line = line;
        write(name.c_str(), state);
    }
}

FileState save_highlights(const std::filesystem::path& path, uint32_t color,
                          const TextRange* selection, bool preview, bool erase) {
    StateLock lock;
    if (!lock.acquired) throw std::runtime_error("Could not save highlights.");
    const auto name = record_name(path);
    if (name.empty()) throw std::runtime_error("Could not identify the document.");
    auto state = read(name.c_str());
    state.color = color;
    if (selection) {
        std::vector<Mark> kept;
        kept.reserve(state.marks.size() + 1);
        for (const auto& mark : state.marks) {
            if (mark.preview != static_cast<uint32_t>(preview) || mark.range.last <= selection->first ||
                mark.range.first >= selection->last) {
                kept.push_back(mark);
                continue;
            }
            if (mark.range.first < selection->first)
                kept.push_back({{mark.range.first, selection->first}, mark.color, mark.preview});
            if (mark.range.last > selection->last)
                kept.push_back({{selection->last, mark.range.last}, mark.color, mark.preview});
        }
        if (!erase) kept.push_back({*selection, color, static_cast<uint32_t>(preview)});
        state.marks = std::move(kept);
    }
    write(name.c_str(), state);
    return state;
}

namespace {
PdfMark pdf_mark(const Mark& record) {
    const auto& a = record.range.first;
    const auto& b = record.range.last;
    return {a.row, record.color, {static_cast<int>(a.cell), static_cast<int>(a.offset),
                                  static_cast<int>(b.cell), static_cast<int>(b.offset)}};
}
void add_pdf_mark(std::vector<Mark>& records, PdfMark mark) {
    const auto box = mark.box;
    if (!box.visible()) return;
    records.push_back({{{mark.page, static_cast<uint32_t>(box.left), static_cast<uint32_t>(box.top)},
                         {mark.page, static_cast<uint32_t>(box.right), static_cast<uint32_t>(box.bottom)}},
                       mark.color, pdfMarkKind});
}
}

std::vector<PdfMark> pdf_highlights(const FileState& state) {
    std::vector<PdfMark> marks;
    for (const auto& record : state.marks) {
        if (record.preview != pdfMarkKind || record.range.first.row != record.range.last.row) continue;
        const auto mark = pdf_mark(record);
        if (mark.box.visible() && mark.box.left >= 0 && mark.box.top >= 0 &&
            mark.box.right <= pdf_text_extent && mark.box.bottom <= pdf_text_extent) marks.push_back(mark);
    }
    std::stable_sort(marks.begin(), marks.end(), [](const auto& a, const auto& b) { return a.page < b.page; });
    return marks;
}

FileState save_pdf_highlights(const std::filesystem::path& path, uint32_t color,
                              std::span<const PdfMark> selection, bool erase) {
    StateLock lock;
    if (!lock.acquired) throw std::runtime_error("Could not save highlights.");
    const auto name = record_name(path);
    if (name.empty()) throw std::runtime_error("Could not identify the document.");
    auto state = read(name.c_str());
    state.color = color;
    for (const auto cut : selection) {
        std::vector<Mark> kept;
        kept.reserve(state.marks.size() + 1);
        for (const auto& record : state.marks) {
            if (record.preview != pdfMarkKind || record.range.first.row != cut.page) {
                kept.push_back(record);
                continue;
            }
            const auto old = pdf_mark(record);
            const auto box = old.box;
            const PdfTextBox overlap{std::max(box.left, cut.box.left), std::max(box.top, cut.box.top),
                                     std::min(box.right, cut.box.right), std::min(box.bottom, cut.box.bottom)};
            if (!overlap.visible()) { kept.push_back(record); continue; }
            add_pdf_mark(kept, {old.page, old.color, {box.left, box.top, box.right, overlap.top}});
            add_pdf_mark(kept, {old.page, old.color, {box.left, overlap.bottom, box.right, box.bottom}});
            add_pdf_mark(kept, {old.page, old.color, {box.left, overlap.top, overlap.left, overlap.bottom}});
            add_pdf_mark(kept, {old.page, old.color, {overlap.right, overlap.top, box.right, overlap.bottom}});
        }
        if (!erase) add_pdf_mark(kept, {cut.page, color, cut.box});
        state.marks = std::move(kept);
    }
    write(name.c_str(), state);
    return state;
}

} // namespace fw3::text
