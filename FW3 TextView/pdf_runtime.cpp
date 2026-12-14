#include "Fw3Data.hpp"
#include "archive_reader.hpp"
#include <bcrypt.h>
#include <winhttp.h>
#include <array>
#include <vector>

namespace fw3::text {
namespace {
using Bytes = std::vector<unsigned char>;
bool verified(std::span<const unsigned char> bytes, std::string_view expected) {
    std::array<unsigned char,32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
                   static_cast<ULONG>(bytes.size()), digest.data(), 32) < 0) return false;
    constexpr char digits[] = "0123456789abcdef";
    size_t i = 0;
    for (auto byte : digest)
        if (digits[byte >> 4] != expected[i++] || digits[byte & 15] != expected[i++]) return false;
    return true;
}

using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
Bytes download() {
    Internet session(WinHttpOpen(L"FW3 Document Edit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        nullptr, nullptr, 0), WinHttpCloseHandle);
    if (!session) throw std::runtime_error("Cannot start PDF download.");
    WinHttpSetTimeouts(session.get(), 10000, 10000, 15000, 30000);
    Internet connection(WinHttpConnect(session.get(), L"files.pythonhosted.org", 443, 0), WinHttpCloseHandle);
    constexpr auto path = L"/packages/fe/7f/8aa446529fa14523e5c18f89e823afc95526689f76a75efe68a82a10d850/"
                          L"pypdfium2-5.15.2-py3-none-win_amd64.whl";
    Internet request(WinHttpOpenRequest(connection.get(), L"GET", path, nullptr, nullptr, nullptr,
                                       WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    DWORD status{}, size = sizeof(status);
    if (!request || !WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr) ||
        !WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &status, &size, nullptr) || status != 200)
        throw std::runtime_error("PDF engine download failed. Check the network and retry.");
    Bytes bytes;
    std::array<unsigned char, 65536> buffer;
    for (;;) {
        DWORD read{};
        if (!WinHttpReadData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read) ||
            bytes.size() + read > 16 * 1024 * 1024) throw std::runtime_error("Incomplete PDF engine download.");
        if (!read) break;
        bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + read);
    }
    if (!verified(bytes, "74d1bace34fb01c660d0b64344d5a4b7d276942b7c6623c88ab59ea21c5acfbd"))
        throw std::runtime_error("PDF package checksum mismatch.");
    return bytes;
}

HMODULE load_verified(const std::filesystem::path& path) {
    const auto file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    std::unique_ptr<void, decltype(&CloseHandle)> guard(file, CloseHandle);
    if (GetFileSize(file, nullptr) != 7835648) return nullptr;
    Bytes bytes(7835648);
    DWORD read{};
    if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size() ||
        !verified(bytes, "42d87f68957d745ce9377dfb1d8d63691e19082a7ec29ff421d22779d3142b29")) return nullptr;
    return LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}
}

HMODULE load_pdf_engine() {
    auto folder = data::directory(L"FW3 Document Edit");
    if (folder.empty()) throw std::runtime_error("Cannot locate Documents folder.");
    folder /= L"PDFium/5.15.2";
    const auto dll = folder / L"pdfium.dll";
    if (auto module = load_verified(dll)) return module;
    auto bytes = download();
    ArchiveReader package(bytes);
    const auto binary = package.read("pypdfium2_raw/pdfium.dll");
    std::string licenses;
    for (unsigned i = 0; i < package.count(); ++i) {
        const auto name = package.name(i);
        if (name.find("/licenses/") != std::string::npos && !name.ends_with('/'))
            licenses += name + "\n" + package.read(name) + "\n\n";
    }
    std::filesystem::create_directories(folder);
    if (!data::write_file_atomic(folder / L"LICENSES.txt", licenses.data(), static_cast<DWORD>(licenses.size())))
        throw std::runtime_error("Cannot save PDF licenses.");
    data::write_file_atomic(dll, binary.data(), static_cast<DWORD>(binary.size()));
    return load_verified(dll);
}
}
