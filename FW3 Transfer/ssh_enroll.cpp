#include "ssh_enroll.hpp"
#include "remote_channel.hpp"

#include <array>
#include <cwchar>
#include <utility>

namespace fw3::transfer {
namespace {

struct Handle {
    HANDLE value{};
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

void console_write(std::wstring_view text) {
    DWORD written{};
    WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

std::string read_ssh_key(std::wstring_view address, std::wstring_view account, std::string_view viewerKey,
                         std::string_view advertisedKey) {
    std::array<wchar_t, MAX_PATH> path{};
    const auto written = GetSystemDirectoryW(path.data(), static_cast<UINT>(path.size()));
    if (!written || written >= path.size()) throw Error{L"Windows OpenSSH 설치 위치를 확인할 수 없습니다."};
    const auto ssh = fs::path(path.data()) / L"OpenSSH" / L"ssh.exe";
    if (!fs::exists(ssh)) throw Error{L"Windows 선택적 기능에서 OpenSSH 클라이언트를 설치하세요."};

    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    Handle reader, writer;
    if (!CreatePipe(&reader.value, &writer.value, &inheritable, 128) ||
        !SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0))
        throw Error{L"SSH 응답을 읽을 수 없습니다."};
    Handle input{CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &inheritable, OPEN_EXISTING, 0, nullptr)};
    Handle terminal{CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &inheritable, OPEN_EXISTING, 0, nullptr)};
    if (input.value == INVALID_HANDLE_VALUE || terminal.value == INVALID_HANDLE_VALUE)
        throw Error{L"SSH 등록에는 대화형 Windows 콘솔이 필요합니다."};

    auto command = L"\"" + ssh.wstring() + L"\" -T -a -x -F NUL"
        L" -o StrictHostKeyChecking=ask -o UpdateHostKeys=no -o ClearAllForwardings=yes"
        L" -o PreferredAuthentications=password,keyboard-interactive -o PubkeyAuthentication=no"
        L" -o NumberOfPasswordPrompts=1 -o ConnectTimeout=10 -o ServerAliveInterval=10 -o ServerAliveCountMax=2"
        L" -l " + std::wstring(account) + L" " + std::wstring(address) +
        L" /run/fw3-transfer-login/enroll remote-login-enroll " + wide(viewerKey) + L" " + wide(advertisedKey);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input.value;
    startup.hStdOutput = writer.value;
    startup.hStdError = terminal.value;
    PROCESS_INFORMATION created{};
    SetEnvironmentVariableW(L"SSH_ASKPASS_REQUIRE", L"never");
    if (!CreateProcessW(ssh.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &created))
        throw Error{L"Windows OpenSSH 클라이언트를 실행할 수 없습니다."};
    Handle process{created.hProcess}, thread{created.hThread};
    CloseHandle(std::exchange(writer.value, nullptr));
    std::string key;
    std::array<char, 67> bytes{};
    DWORD received{};
    while (ReadFile(reader.value, bytes.data(), static_cast<DWORD>(bytes.size()), &received, nullptr) && received) {
        key.append(bytes.data(), received);
        if (key.size() > 66) {
            TerminateProcess(process.value, 1);
            throw Error{L"서버가 올바른 호스트 키를 반환하지 않았습니다."};
        }
    }
    DWORD status{};
    if (WaitForSingleObject(process.value, 3000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(process.value, &status) || status)
        throw Error{L"SSH 로그인 또는 호스트 키 읽기에 실패했습니다."};
    while (!key.empty() && (key.back() == '\n' || key.back() == '\r')) key.pop_back();
    if (!valid_login_fingerprint(key)) throw Error{L"SSH에서 받은 호스트 키의 형식이 올바르지 않습니다."};
    return key;
}

}

int run_linux_ssh_enrollment(std::wstring_view address, std::string_view advertisedKey) {
    try {
        if (!remote_login_ipv4(address) || !valid_login_fingerprint(advertisedKey))
            throw Error{L"Linux 기기의 주소와 키를 다시 확인하세요."};
        SetConsoleTitleW(L"FW3 Transfer · Linux SSH 최초 등록");
        console_write(L"Linux SSH 계정 이름을 입력하세요.\nSSH 호스트 키를 확인한 뒤 비밀번호를 입력하세요.\n\nSSH 계정: ");
        std::array<wchar_t, 128> line{};
        DWORD count{};
        if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), line.data(), static_cast<DWORD>(line.size() - 1), &count, nullptr))
            throw Error{L"SSH 계정 이름을 읽을 수 없습니다."};
        std::wstring_view account(line.data(), count);
        while (!account.empty() && (account.back() == L'\r' || account.back() == L'\n')) account.remove_suffix(1);
        if (account.empty() || account.size() > 64 ||
            account.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") != account.npos)
            throw Error{L"SSH 계정 이름을 확인하세요."};
        const auto root = data_folder();
        const auto key = read_ssh_key(address, account, remote::device_id(root), advertisedKey);
        if (key != advertisedKey)
            throw Error{L"SSH에서 받은 키와 기기 광고의 키가 다릅니다. 기기를 새로 고침하세요."};
        fs::create_directories(root);
        write_durable_setting(linux_login_trust_file(root, key), key + "\n");
        if (const auto changed = RegisterWindowMessageW(linux_login_trust_changed))
            PostMessageW(HWND_BROADCAST, changed, 0, 0);
        open_remote_login(nullptr, address, wide(key));
        return 0;
    } catch (const Error& error) {
        console_write(L"\n" + error.message + L"\nEnter를 누르면 닫힙니다.\n");
        wchar_t ignored[128]{};
        DWORD count{};
        ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), ignored, ARRAYSIZE(ignored), &count, nullptr);
        return 1;
    }
}

}
