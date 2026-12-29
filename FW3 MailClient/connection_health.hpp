#pragma once
#include <string>
#include <string_view>

namespace mail {
enum class ConnectionIssue { none, skipped, auth, credentials, limited, tls, network, storage, server };

inline ConnectionIssue connection_issue(std::string_view reason) {
    using enum ConnectionIssue;
    if (reason.empty()) return none;
    std::string text(reason);
    for (auto& c : text) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    const auto has = [&](std::string_view part) { return text.find(part) != text.npos; };
    if (has("제한했") || has("http 429") || has("too many") || has("rate limit") || has("quota")) return limited;
    if (has("credential") || has("인증 정보를 읽") || has("json.exception")) return credentials;
    if (has("certificate") || has("ssl") || has("tls") || has("schannel")) return tls;
    if (has("인증") || has("로그인") || has("접근 권한") || has("login denied") || has("login was denied") ||
        has("authentication") || has("invalid_grant") || has("http 401") || has("password") || has("비밀번호")) return auth;
    if (has("resolve") || has("connect") || has("timed out") || has("timeout") || has("시간 초과") ||
        has("socket") || has("network") || has("reach the server")) return network;
    if (has("database") || has("disk") || has("sqlite") || has("디스크")) return storage;
    return server;
}

inline const char* issue_code(ConnectionIssue issue) {
    using enum ConnectionIssue;
    switch (issue) {
    case none: return "ok";
    case skipped: return "skipped";
    case auth: return "authentication";
    case credentials: return "credentials";
    case limited: return "limited";
    case tls: return "tls";
    case network: return "network";
    case storage: return "storage";
    default: return "server";
    }
}

inline const wchar_t* issue_label(ConnectionIssue issue) {
    using enum ConnectionIssue;
    switch (issue) {
    case none: return L"정상";
    case skipped: return L"확인 안 함";
    case auth: return L"인증 실패";
    case credentials: return L"저장된 인증 정보 오류";
    case limited: return L"서버 이용 제한";
    case tls: return L"보안 연결 실패";
    case network: return L"네트워크 연결 실패";
    case storage: return L"저장소 오류";
    default: return L"서버 응답 확인 필요";
    }
}

inline const wchar_t* connection_advice(ConnectionIssue issue,bool google,bool naver) {
    using enum ConnectionIssue;
    switch (issue) {
    case auth: case credentials:
        if (google) return L"같은 Google 계정으로 다시 로그인하고 Gmail 메일 접근 권한을 허용하세요.";
        if (naver) return L"네이버 메일에서 IMAP 또는 POP3 사용을 켜세요. 2단계 인증 후 발급한 애플리케이션 비밀번호를 계정 설정에 입력하세요.";
        return L"계정 설정에서 로그인 이름과 비밀번호를 확인하세요. 서비스에서 요구하는 경우 앱 비밀번호를 사용하세요.";
    case limited: return L"반복 연결을 멈추고 서버의 이용 한도와 저장 공간을 확인한 뒤 나중에 다시 시도하세요.";
    case tls: return L"PC 날짜와 시간, 서버 주소와 보안 포트를 확인하세요. 인증서 오류가 계속되면 네트워크 관리자에게 문의하세요.";
    case network: return L"인터넷 연결과 VPN, 방화벽 설정을 확인한 뒤 다시 검사하세요.";
    case storage: return L"사서함이 있는 드라이브의 여유 공간과 쓰기 권한을 확인하고 다른 작업이 끝나면 다시 동기화하세요.";
    case server: return L"웹 메일에서 서비스 상태와 계정 제한을 확인한 뒤 다시 시도하세요.";
    default: return L"";
    }
}

struct ConnectionCheck {
    ConnectionIssue incoming{ConnectionIssue::skipped}, outgoing{ConnectionIssue::skipped};
    bool google{}, naver{};
    unsigned long long elapsedMs{};
    ConnectionIssue issue() const { return incoming == ConnectionIssue::none ? outgoing : incoming; }
};

// A successful receive supersedes an earlier inbox failure, but says
// nothing about SMTP. Preserve an independently observed send failure.
struct AccountReport {
    ConnectionCheck result;
    std::string date;
    unsigned long long retryAt{};
    bool recovered{};
    ConnectionIssue newerFailure{};

    ConnectionIssue issue() const {
        if (newerFailure != ConnectionIssue::none) return newerFailure;
        return recovered ? ConnectionIssue::none : result.issue();
    }
    void synced(ConnectionIssue status) {
        // A later rejected login takes precedence over an earlier successful check.
        // Folder and local disk errors do not change the authentication result.
        if (status == ConnectionIssue::auth || status == ConnectionIssue::credentials) {
            newerFailure = status;
            recovered = false;
        } else if (status == ConnectionIssue::none) {
            recovered = result.incoming != ConnectionIssue::none;
            newerFailure = ConnectionIssue::none;
            if (recovered) retryAt = 0;
        }
    }
};

}
