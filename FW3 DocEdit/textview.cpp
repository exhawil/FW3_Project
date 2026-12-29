#include "docedit.hpp"
#include "handle.hpp"
#include "Fw3Cli.hpp"

#include <shellapi.h>
#include <algorithm>
#include <array>
#include <thread>

namespace docedit {
namespace {

void make_pipe(Handle& read, Handle& write, bool parentReads = true) {
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
    HANDLE input{}, output{};
    if (!CreatePipe(&input, &output, &attributes, 0))
        throw Error(L"앱과 연결할 파이프를 만들 수 없습니다.");
    read.reset(input);
    write.reset(output);
    if (!SetHandleInformation(parentReads ? input : output, HANDLE_FLAG_INHERIT, 0))
        throw Error(L"앱 파이프를 설정할 수 없습니다.");
}

} // namespace

Error::Error(std::wstring value) : std::runtime_error("FW3 Document Edit"), message(std::move(value)) {}

std::wstring from_utf8(std::string_view text) {
    if (text.empty()) return {};
    const auto bytes = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, nullptr, 0);
    if (!count) throw Error(L"올바른 UTF-8 텍스트가 아닙니다.");
    std::wstring result(count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, result.data(), count))
        throw Error(L"UTF-8 텍스트를 읽을 수 없습니다.");
    return result;
}

std::string to_utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const auto units = static_cast<int>(text.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units, nullptr, 0, nullptr, nullptr);
    if (!bytes) throw Error(L"올바른 유니코드 텍스트가 아닙니다.");
    std::string result(bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), units, result.data(), bytes, nullptr, nullptr))
        throw Error(L"UTF-8로 변환할 수 없습니다.");
    return result;
}

void write_output(DWORD stream, std::string_view utf8) {
    HANDLE handle = GetStdHandle(stream);
    DWORD mode{};
    if (GetConsoleMode(handle, &mode)) {
        auto text = from_utf8(utf8);
        size_t offset = 0;
        while (offset < text.size()) {
            DWORD written{};
            const auto count = static_cast<DWORD>(std::min<size_t>(text.size() - offset, 8192));
            if (!WriteConsoleW(handle, text.data() + offset, count, &written, nullptr) || !written)
                throw Error(L"콘솔에 쓸 수 없습니다.");
            offset += written;
        }
        return;
    }
    while (!utf8.empty()) {
        DWORD written{};
        const auto count = static_cast<DWORD>(std::min<size_t>(utf8.size(), 65536));
        if (!WriteFile(handle, utf8.data(), count, &written, nullptr) || !written)
            throw Error(L"출력 스트림에 쓸 수 없습니다.");
        utf8.remove_prefix(written);
    }
}

fs::path find_textview() {
    return fw3::cli::companion(fw3::cli::textView);
}

void launch_editor(const fs::path& executable, const fs::path& file) {
    const auto args = file.empty() ? std::wstring{} : L"--edit " + fw3::app::quote(fs::absolute(file).native());
    const auto result = ShellExecuteW(nullptr, L"open", executable.c_str(),
                                     args.empty() ? nullptr : args.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) throw Error(L"편집기 창을 열 수 없습니다.");
}

int run_command(const fs::path& cli, std::span<const std::wstring> args, const Sink& output,
                 std::string& diagnostics, std::string_view contents) {
    Handle outRead, outWrite, errRead, errWrite, input, inWrite;
    make_pipe(outRead, outWrite);
    make_pipe(errRead, errWrite);
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    if (contents.empty())
        input.reset(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &inherit, OPEN_EXISTING, 0, nullptr));
    else make_pipe(input, inWrite, false);
    if (!input) throw Error(L"앱 입력 스트림을 준비할 수 없습니다.");

    HANDLE child{};
    if (!fw3::app::launch_cli(cli,args,input.get(),outWrite.get(),errWrite.get(),child))
        throw Error(L"연동 앱을 실행할 수 없습니다.");
    Handle process(child);
    outWrite.reset();
    errWrite.reset();
    input.reset();
    bool sent = contents.empty();
    std::jthread transmit;
    if (inWrite) {
        transmit = std::jthread([&inWrite, contents, &sent] {
            auto pending = contents;
            while (!pending.empty()) {
                DWORD count{};
                if (!WriteFile(inWrite.get(), pending.data(), static_cast<DWORD>(std::min<size_t>(pending.size(), 65536)),
                               &count, nullptr) || !count) break;
                pending.remove_prefix(count);
            }
            sent = pending.empty();
            inWrite.reset();
        });
    }
    diagnostics.clear();
    std::array<char, 16384> errors{};
    size_t errorSize = 0;
    std::jthread receiveErrors([&] {
        std::array<char, 4096> buffer{};
        DWORD size{};
        while (ReadFile(errRead.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr) && size) {
            const size_t keep = std::min<size_t>(size, errors.size() - errorSize);
            std::copy_n(buffer.data(), keep, errors.data() + errorSize);
            errorSize += keep;
        }
    });
    std::array<char, 65536> buffer{};
    DWORD size{};
    try {
        for (;;) {
            if (!ReadFile(outRead.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr)) {
                if (GetLastError() != ERROR_BROKEN_PIPE)
                    throw Error(L"앱 출력을 읽을 수 없습니다.");
                break;
            }
            if (!size) break;
            if (output) output({buffer.data(), size});
        }
    } catch (...) {
        outRead.reset();
        throw;
    }
    if (transmit.joinable()) transmit.join();
    receiveErrors.join();
    diagnostics.assign(errors.data(), errorSize);
    DWORD exitCode{};
    if (WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.get(), &exitCode)) throw Error(L"연동 앱이 응답하지 않습니다.");
    if (!exitCode && !sent) throw Error(L"연동 앱에 문서 전체를 전달하지 못했습니다.");
    return static_cast<int>(exitCode);
}

std::string textview_output(const fs::path& cli, std::span<const std::wstring> args, size_t limit) {
    std::string out, diagnostics;
    const int result = run_command(cli, args, [&](std::string_view chunk) {
        if (chunk.size() > limit - out.size()) throw Error(L"파일이 편집 가능한 크기를 초과합니다.");
        out.append(chunk);
    }, diagnostics);
    if (result) throw Error(diagnostics.empty() ? L"TextView에서 파일을 읽을 수 없습니다." : from_utf8(diagnostics));
    return out;
}

} // namespace docedit
