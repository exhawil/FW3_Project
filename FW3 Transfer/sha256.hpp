#pragma once

#include <windows.h>
#include <bcrypt.h>
#include <limits>

#include "transfer.hpp"

namespace fw3::transfer {

class Sha256 {
public:
    Sha256() {
        if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash_, nullptr, 0, nullptr, 0, 0) < 0)
            throw Error{L"SHA-256을 초기화할 수 없습니다."};
    }
    ~Sha256() { BCryptDestroyHash(hash_); }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    void add(std::span<const char> data) {
        if (data.empty()) return;
        if (data.size() > std::numeric_limits<ULONG>::max() ||
            BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
                           static_cast<ULONG>(data.size()), 0) < 0)
            throw Error{L"SHA-256 계산에 실패했습니다."};
    }

    std::array<char, 32> digest() {
        std::array<char, 32> result{};
        if (BCryptFinishHash(hash_, reinterpret_cast<PUCHAR>(result.data()), static_cast<ULONG>(result.size()), 0) < 0)
            throw Error{L"SHA-256 계산에 실패했습니다."};
        return result;
    }

    std::array<char, 32> digest_so_far() const {
        BCRYPT_HASH_HANDLE duplicate{};
        if (BCryptDuplicateHash(hash_, &duplicate, nullptr, 0, 0) < 0)
            throw Error{L"SHA-256 상태를 복제할 수 없습니다."};
        return Sha256(duplicate).digest();
    }

private:
    explicit Sha256(BCRYPT_HASH_HANDLE hash) : hash_(hash) {}
    BCRYPT_HASH_HANDLE hash_{};
};

} // namespace fw3::transfer
