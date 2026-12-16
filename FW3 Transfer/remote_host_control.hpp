#pragma once

#include <windows.h>

#include <array>
#include <functional>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace fw3::transfer::remote {

class Channel;

struct HostControl {
    enum Event { stop, disconnect, active, changed, driverMissing, ready, start, mixed, count };
    std::wstring name;
    std::array<std::shared_ptr<void>, count> events;
    std::shared_ptr<void> sessionMutex;

    static HostControl create();
    static HostControl open(std::wstring name);
    [[nodiscard]] HANDLE operator[](Event event) const { return events[event].get(); }
    [[nodiscard]] explicit operator bool() const;
};

inline constexpr std::wstring_view missingDriverNotice =
    L"원격 접속을 시도하고 있습니다. 옵션에서 원격 제어 가상 모니터 드라이버를 설치하세요.";

int run_managed_host(DWORD parent, std::wstring name, std::span<wchar_t* const> allowed);
HANDLE request_managed_host(std::wstring_view event, const std::set<std::string>& allowed);
bool managed_host_peer_approved(std::string_view peer);
bool set_managed_host_peer(std::string_view peer, bool approve);
void run_approved_peer_session(Channel& channel, std::string_view peer,
                               const std::function<void()>& session, HANDLE disconnect = nullptr);

} // namespace fw3::transfer::remote
