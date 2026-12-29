#pragma once
#include "image_protocol.h"

namespace image_stream {
using fw3::image_pipe::Status;
using fw3::image_pipe::send;
using fw3::image_pipe::receive;

class Extract final : public IArchiveExtractCallback, public ISequentialOutStream,
                      public ICryptoGetTextPassword {
    std::atomic<ULONG> refs{1};
    const UInt32 index;
    unsigned char* dest;
    size_t remaining;
    bool selected = false;
public:
    bool complete = false;
    bool locked = false;
    Extract(UInt32 entry, unsigned char* bytes, size_t size)
        : index(entry), dest(bytes), remaining(size) {}
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override {
        const auto count = --refs;
        if (!count) delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) noexcept override {
        *out = nullptr;
        if (id == IID_IUnknown || id == IID_IArchiveExtractCallback || id == IID_IProgress)
            *out = static_cast<IArchiveExtractCallback*>(this);
        else if (id == IID_ISequentialOutStream) *out = static_cast<ISequentialOutStream*>(this);
        else if (id == IID_ICryptoGetTextPassword) *out = static_cast<ICryptoGetTextPassword*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR* out) noexcept override {
        *out = nullptr;
        locked = true;
        return E_ABORT;
    }
    HRESULT STDMETHODCALLTYPE GetStream(UInt32 item, ISequentialOutStream** out, Int32 mode) noexcept override {
        *out = nullptr;
        selected = item == index && mode == NArchive::NExtract::NAskMode::kExtract;
        if (selected) {
            *out = static_cast<ISequentialOutStream*>(this);
            AddRef();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetTotal(UInt64) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PrepareOperation(Int32) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) noexcept override {
        if (selected) complete = result == NArchive::NExtract::NOperationResult::kOK && remaining == 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Write(const void* data, UInt32 size, UInt32* written) noexcept override {
        if (written) *written = 0;
        if (size > remaining) return E_FAIL;
        memcpy(dest, data, size);
        dest += size;
        remaining -= size;
        if (written) *written = size;
        return S_OK;
    }
};

class Session {
    unique_ptr<Mapping> mapping;
    unique_ptr<ZipReader> zip;
    unique_ptr<advanced::Reader> reader;
    unique_ptr<libdeflate_decompressor, decltype(&libdeflate_free_decompressor)>
        decoder{nullptr, libdeflate_free_decompressor};
public:
    explicit Session(const fs::path& path) {
        if (advanced::needed(path)) reader = make_unique<advanced::Reader>(path, false);
        else {
            mapping = make_unique<Mapping>(path);
            zip = make_unique<ZipReader>(*mapping);
        }
    }
    uint32_t count() const {
        return reader ? static_cast<uint32_t>(reader->rows.size()) : mz_zip_reader_get_num_files(zip.get());
    }
    const ListingRow& row(uint32_t index, ListingRow& scratch) const {
        if (reader) return reader->rows[index];
        mz_zip_archive_file_stat entry{};
        if (!mz_zip_reader_file_stat(zip.get(), index, &entry)) fail("Cannot read ZIP entry");
        scratch = {wide(zip_filename(*zip, index), (entry.m_bit_flag & 0x800) ? CP_UTF8 : 437),
                entry.m_uncomp_size, entry.m_is_directory != 0, 0, 0};
        return scratch;
    }
    bool write_entry(HANDLE output, uint32_t index) {
        if (index >= count()) return send(output, Status::invalid);
        mz_zip_archive_file_stat entry{};
        uint64_t length = 0;
        if (reader) {
            const auto& item = reader->rows[index];
            const auto mode = (reader->number(index, kpidPosixAttrib, 0) >> 12) & 15;
            if (item.directory || (mode && mode != 8) ||
                (reader->number(index, kpidAttrib, 0) & FILE_ATTRIBUTE_REPARSE_POINT) ||
                reader->prop(index, kpidSymLink).vt != VT_EMPTY || reader->prop(index, kpidHardLink).vt != VT_EMPTY)
                return send(output, Status::invalid);
            length = item.size;
        } else {
            if (!mz_zip_reader_file_stat(zip.get(), index, &entry) || entry.m_is_directory ||
                ((entry.m_version_made_by >> 8) == 3 && ((entry.m_external_attr >> 16) & 0170000) == 0120000))
                return send(output, Status::invalid);
            if (entry.m_is_encrypted) return send(output, Status::password);
            length = entry.m_uncomp_size;
        }
        if (!length) return send(output, Status::invalid);
        if (length > fw3::image_pipe::maxEntryBytes) return send(output, Status::tooLarge);
        const auto size = static_cast<size_t>(length);
        unique_ptr<unsigned char[]> buffer;
        const unsigned char* data = nullptr;
        if (reader) {
            buffer.reset(new unsigned char[size]);
            Microsoft::WRL::ComPtr<Extract> extract;
            extract.Attach(new Extract(index, buffer.get(), size));
            const auto result = reader->arc->Extract(&index, 1, 0, extract.Get());
            if (extract->locked) return send(output, Status::password);
            if (result != S_OK || !extract->complete) return send(output, Status::invalid);
            data = buffer.get();
        } else {
            data = mapping->data + zip_data_offset(*mapping, entry);
            if (entry.m_method == 0) {
                if (entry.m_comp_size != length) return send(output, Status::invalid);
            } else if (entry.m_method == 8) {
                if (!decoder) decoder.reset(libdeflate_alloc_decompressor());
                buffer.reset(new unsigned char[size]);
                size_t actual = 0;
                if (!decoder || libdeflate_deflate_decompress(decoder.get(), data, size_t(entry.m_comp_size),
                    buffer.get(), size, &actual) != LIBDEFLATE_SUCCESS || actual != size)
                    return send(output, Status::invalid);
                data = buffer.get();
            } else return send(output, Status::invalid);
            if (libdeflate_crc32(0, data, size) != entry.m_crc32) return send(output, Status::invalid);
        }
        return send(output, Status::ok) && send(output, length) && send(output, data, size);
    }
};

static int run(const fs::path& path) {
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!send(output, fw3::image_pipe::version)) return 1;
    unique_ptr<Session> session;
    try { session = make_unique<Session>(path); }
    catch (const advanced::UserCancelled&) { send(output, Status::password); return 1; }
    catch (...) { send(output, Status::invalid); return 1; }
    const auto count = session->count();
    if (count > fw3::image_pipe::maxEntries) { send(output, Status::tooLarge); return 1; }
    if (!send(output, Status::ok) || !send(output, count)) return 1;
    fw3::image_pipe::CatalogWriter catalog(output);
    ListingRow scratch{};
    for (uint32_t index = 0; index < count; ++index) {
        const auto& item = session->row(index, scratch);
        const auto length = static_cast<uint32_t>(item.name.size());
        const uint32_t directory = item.directory ? 1 : 0;
        if (length > 32767 || !catalog.put(length) || !catalog.put(item.name.data(), length * sizeof(wchar_t))
            || !catalog.put(item.size) || !catalog.put(directory)) return 1;
    }
    if (!catalog.flush()) return 1;
    uint32_t index = 0;
    while (receive(input, index)) {
        try { if (!session->write_entry(output, index)) return 1; }
        catch (...) { if (!send(output, Status::invalid)) return 1; }
    }
    return 0;
}
}
