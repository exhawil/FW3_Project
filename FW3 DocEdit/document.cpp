#include "docedit.hpp"
#include "handle.hpp"
#include "Fw3Save.hpp"

#include <objidl.h>
#include <algorithm>
#include <charconv>

namespace docedit {
namespace {

FileStamp stamp(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        throw Error(L"파일 정보를 읽을 수 없습니다.");
    return {info.dwVolumeSerialNumber, info.nFileIndexHigh, info.nFileIndexLow,
            info.nFileSizeHigh, info.nFileSizeLow, info.ftLastWriteTime.dwHighDateTime,
            info.ftLastWriteTime.dwLowDateTime};
}

std::string_view signature(UINT page) {
    using namespace std::string_view_literals;
    switch (page) {
    case CP_UTF8: return "\xef\xbb\xbf"sv;
    case 1200: return "\xff\xfe"sv;
    case 1201: return "\xfe\xff"sv;
    case 12000: return "\xff\xfe\0\0"sv;
    case 12001: return "\0\0\xfe\xff"sv;
    default: return {};
    }
}

// TextView info emits fixed JSON keys and unescaped format and encoding names.
std::string_view field(std::string_view json, std::string_view name) {
    const std::string key = "\"" + std::string(name) + "\":\"";
    const auto start = json.find(key);
    if (start == json.npos) throw Error(L"TextView에서 파일 형식 정보를 받지 못했습니다.");
    const auto content = json.substr(start + key.size());
    const auto end = content.find('"');
    if (end == content.npos) throw Error(L"TextView에서 받은 파일 형식 정보가 올바르지 않습니다.");
    return content.substr(0, end);
}

UINT code_page(std::string_view name) {
    if (name == "UTF-8") return CP_UTF8;
    if (name == "UTF-16 LE") return 1200;
    if (name == "UTF-16 BE") return 1201;
    if (name == "UTF-32 LE") return 12000;
    if (name == "UTF-32 BE") return 12001;
    UINT page{};
    if (name.starts_with("CP")) {
        name.remove_prefix(2);
        const auto result = std::from_chars(name.data(), name.data() + name.size(), page);
        if (result.ec == std::errc{} && result.ptr == name.data() + name.size() && IsValidCodePage(page))
            return page;
    }
    throw Error(L"TextView에서 받은 인코딩을 저장할 수 없습니다.");
}

std::string encode(std::string_view text, Encoding encoding) {
    if (text.size() > maxTextBytes) throw Error(L"파일이 편집 가능한 크기를 초과합니다.");
    if (text.find('\0') != text.npos) throw Error(L"널 문자가 들어 있는 텍스트는 저장할 수 없습니다.");
    std::string out;
    if (encoding.bom) out = signature(encoding.codePage);
    if (encoding.codePage == CP_UTF8) {
        if (!text.empty() && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                                  static_cast<int>(text.size()), nullptr, 0))
            throw Error(L"올바른 UTF-8 텍스트가 아닙니다.");
        out += text;
        return out;
    }
    const auto wide = from_utf8(text);
    if (encoding.codePage == 1200 || encoding.codePage == 1201 ||
        encoding.codePage == 12000 || encoding.codePage == 12001) {
        const size_t stride = encoding.codePage >= 12000 ? 4 : 2;
        const bool bigEndian = encoding.codePage == 1201 || encoding.codePage == 12001;
        out.reserve(out.size() + stride * wide.size());
        for (size_t i = 0; i < wide.size(); ++i) {
            unsigned value = wide[i];
            if (stride == 4 && value >= 0xd800 && value <= 0xdbff)
                value = 0x10000 + ((value - 0xd800) << 10) + (wide[++i] - 0xdc00);
            for (size_t byte = 0; byte < stride; ++byte) {
                const auto shift = 8 * (bigEndian ? stride - 1 - byte : byte);
                out.push_back(static_cast<char>((value >> shift) & 0xff));
            }
        }
        return out;
    }

    if (wide.empty()) return out;
    BOOL substituted{};
    const auto count = static_cast<int>(wide.size());
    const int bytes = WideCharToMultiByte(encoding.codePage, WC_NO_BEST_FIT_CHARS, wide.data(), count,
                                          nullptr, 0, nullptr, &substituted);
    if (bytes <= 0 || substituted)
        throw Error(L"원본 인코딩으로 저장할 수 없는 문자가 있습니다. 다른 이름으로 저장하면 UTF-8을 사용할 수 있습니다.");
    out.resize(bytes);
    if (!WideCharToMultiByte(encoding.codePage, WC_NO_BEST_FIT_CHARS, wide.data(), count, out.data(),
                             bytes, nullptr, &substituted) || substituted)
        throw Error(L"원본 인코딩으로 변환할 수 없습니다.");
    return out;
}

bool matches(HANDLE file, std::string_view encoded, const FileStamp& original) {
    const auto size = (static_cast<ULONGLONG>(original.sizeHigh) << 32) | original.sizeLow;
    if (size != encoded.size()) return false;
    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(file, zero, nullptr, FILE_BEGIN)) return false;
    char buffer[65536];
    while (!encoded.empty()) {
        DWORD received{};
        const auto count = static_cast<DWORD>(std::min<size_t>(sizeof(buffer), encoded.size()));
        if (!ReadFile(file, buffer, count, &received, nullptr) || received != count ||
            encoded.substr(0, count) != std::string_view(buffer, count)) return false;
        encoded.remove_prefix(count);
    }
    return true;
}

class SaveLock {
public:
    explicit SaveLock(const FileStamp* original) {
        if (!original) return;
        // Serialize two DocEdit saves based on the same on-disk revision.
        const auto name = L"Local\\FW3DocEdit.Save." + std::to_wstring(original->volume) + L"." +
            std::to_wstring(original->indexHigh) + L"." + std::to_wstring(original->indexLow);
        mutex_.reset(CreateMutexW(nullptr, FALSE, name.c_str()));
        if (!mutex_) throw Error(L"파일 저장을 준비할 수 없습니다.");
        const auto result = WaitForSingleObject(mutex_.get(), 5000);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED)
            throw Error(L"다른 작업에서 이 파일을 저장 중입니다.");
    }
    ~SaveLock() { if (mutex_) ReleaseMutex(mutex_.get()); }
private:
    Handle mutex_;
};

struct SaveRequest {
    std::string_view bytes;
    const fs::path& path;
    const FileStamp* expected;
    bool changed = false;
};

HRESULT write(IStream* stream, void* context) {
    auto& request = *static_cast<SaveRequest*>(context);
    auto bytes = request.bytes;
    while (!bytes.empty()) {
        ULONG written{};
        const auto count = static_cast<ULONG>(std::min<size_t>(bytes.size(), 1024 * 1024));
        const auto status = stream->Write(bytes.data(), count, &written);
        if (FAILED(status)) return status;
        if (written != count) return STG_E_WRITEFAULT;
        bytes.remove_prefix(written);
    }
    if (!request.expected) return S_OK;
    Handle file(CreateFileW(request.path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, 0, nullptr));
    try {
        if (file && stamp(file.get()) == *request.expected) return S_OK;
    } catch (const Error&) {
    }
    request.changed = true;
    return STG_E_REVERTED;
}

bool extension_is(const fs::path& path, const wchar_t* extension) {
    return _wcsicmp(path.extension().c_str(), extension) == 0;
}

} // namespace

bool is_read_only_format(const fs::path& path) {
    return extension_is(path, L".pdf") || extension_is(path, L".epub");
}

void require_text_path(const fs::path& path) {
    if (is_read_only_format(path)) throw Error(L"PDF와 EPUB은 읽기 전용입니다.");
    for (const auto extension : {L".doc", L".docx", L".docm", L".dot", L".dotx", L".dotm",
                                 L".xls", L".xlsx", L".xlsm", L".xlsb", L".xlt", L".xltx", L".xltm"})
        if (extension_is(path, extension)) throw Error(L"Word 및 Excel 문서 편집은 후속 버전에서 지원할 예정입니다.");
    if (path.filename().native().find(L':') != std::wstring::npos)
        throw Error(L"파일 이름이 올바르지 않습니다.");
}

Document load(const fs::path& cli, const fs::path& path, unsigned requestedEncoding) {
    require_text_path(path);
    std::error_code error;
    auto source = fs::canonical(path, error);
    if (error) throw Error(L"파일을 열 수 없습니다.");
    require_text_path(source);
    Handle file(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file || GetFileType(file.get()) != FILE_TYPE_DISK) throw Error(L"파일을 열 수 없습니다.");
    auto original = stamp(file.get());
    if (original.sizeHigh || original.sizeLow > maxTextBytes)
        throw Error(L"파일이 편집 가능한 크기를 초과합니다.");

    const auto encodingArg = requestedEncoding == 1 ? L"ansi" : requestedEncoding ? std::to_wstring(requestedEncoding) : L"auto";
    const std::wstring infoArgs[]{L"info", L"--encoding", encodingArg, L"--", source.native()};
    const auto info = textview_output(cli, infoArgs, 4096);
    const auto encodingName = field(info, "encoding");
    const auto page = code_page(encodingName);
    char header[4]{};
    DWORD read{};
    if (!ReadFile(file.get(), header, sizeof(header), &read, nullptr)) throw Error(L"파일을 읽을 수 없습니다.");
    const auto bom = signature(page);
    const Encoding encoding{page, !bom.empty() && std::string_view(header, read).starts_with(bom)};
    const std::wstring catArgs[]{L"cat", L"--encoding", encodingArg, L"--", source.native()};
    auto text = textview_output(cli, catArgs, maxTextBytes);
    bool exact = true;
    if (page != CP_UTF8) {
        try {
            exact = matches(file.get(), encode(text, encoding), original);
        } catch (const Error&) {
            exact = false;
        }
    }
    return {std::move(source), std::move(text), from_utf8(field(info, "format")) + L"  ·  " +
            from_utf8(encodingName), encoding, original, exact};
}

FileStamp save(const fs::path& path, std::string_view text, Encoding encoding, bool replace,
               const FileStamp* expected) {
    require_text_path(path);
    const auto bytes = encode(text, encoding);
    const SaveLock lock(expected);
    SaveRequest request{bytes, path, expected};
    fw3::ui::SaveSelection selection;
    selection.path = path;
    selection.replace = replace;
    const auto result = fw3::ui::write_save_file(selection, write, &request);
    if (request.changed)
        throw Error(L"다른 프로그램에서 원본 파일을 변경했습니다. 변경 내용을 다른 이름으로 저장하세요.");
    if (FAILED(result)) throw Error(L"파일을 저장할 수 없습니다. 경로와 쓰기 권한을 확인하세요.");
    Handle saved(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, 0, nullptr));
    if (!saved) return {};
    return stamp(saved.get());
}

} // namespace docedit
