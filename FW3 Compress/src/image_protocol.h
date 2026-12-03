#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <cstring>

namespace fw3::image_pipe {
inline constexpr uint32_t version = 0x31564946; // FIV1
inline constexpr uint64_t maxEntryBytes = 128ull * 1024 * 1024;
inline constexpr uint32_t maxEntries = 1000000;
enum class Status : uint32_t { ok, invalid, password, tooLarge };

inline bool transfer(HANDLE pipe, void* buffer, size_t size, bool write) {
    auto* bytes = static_cast<unsigned char*>(buffer);
    while (size) {
        const auto chunk = static_cast<DWORD>(size > 65536 ? 65536 : size);
        DWORD done = 0;
        const BOOL success = write ? WriteFile(pipe, bytes, chunk, &done, nullptr)
                                   : ReadFile(pipe, bytes, chunk, &done, nullptr);
        if (!success || !done) return false;
        bytes += done;
        size -= done;
    }
    return true;
}
inline bool send(HANDLE pipe, const void* bytes, size_t size) {
    return transfer(pipe, const_cast<void*>(bytes), size, true);
}
template<class T> bool send(HANDLE pipe, const T& value) {
    return send(pipe, &value, sizeof(value));
}
template<class T> bool receive(HANDLE pipe, T& value) {
    return transfer(pipe, &value, sizeof(value), false);
}

// Archive catalog rows are small. Batch them to avoid a pipe call for every field.
class CatalogWriter {
    HANDLE pipe;
    std::array<unsigned char, 65536> buffer;
    size_t used = 0;
public:
    explicit CatalogWriter(HANDLE handle) : pipe(handle) {}
    bool flush() {
        if (!send(pipe, buffer.data(), used)) return false;
        used = 0;
        return true;
    }
    bool put(const void* data, size_t size) {
        if (size > buffer.size() || (size > buffer.size() - used && !flush())) return false;
        std::memcpy(buffer.data() + used, data, size);
        used += size;
        return true;
    }
    template<class T> bool put(T value) { return put(&value, sizeof(value)); }
};

class CatalogReader {
    HANDLE pipe;
    std::array<unsigned char, 65536> buffer;
    size_t position = 0, used = 0;
public:
    explicit CatalogReader(HANDLE handle) : pipe(handle) {}
    bool get(void* data, size_t size) {
        auto* dest = static_cast<unsigned char*>(data);
        while (size) {
            if (position == used) {
                DWORD received = 0;
                if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), &received, nullptr) || !received)
                    return false;
                position = 0;
                used = received;
            }
            const auto available = used - position;
            const auto take = size < available ? size : available;
            std::memcpy(dest, buffer.data() + position, take);
            position += take;
            dest += take;
            size -= take;
        }
        return true;
    }
    template<class T> bool get(T& value) { return get(&value, sizeof(value)); }
};
}
