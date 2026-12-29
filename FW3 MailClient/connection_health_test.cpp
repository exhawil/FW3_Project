#include "connection_health.hpp"
#include <cstdio>
#include <utility>

int main() {
    using namespace mail;
    using enum ConnectionIssue;
    const std::pair<const char*,ConnectionIssue> cases[]{
        {"",none},{"Google 인증이 만료되었거나 취소되었습니다.",auth},
        {"Gmail 접근 권한이 허용되지 않았습니다.",auth},{"Login denied",auth},
        {"Login was denied",auth},{"Windows could not protect or read the Gmail credential",credentials},
        {"[json.exception.parse_error.101]",credentials},{"Google request failed (HTTP 429)",limited},
        {"Gmail에서 일시적으로 요청 또는 연결을 제한했습니다.",limited},
        {"SSL connect error",tls},{"SSL peer certificate or SSH remote key was not OK",tls},
        {"Could not resolve hostname",network},{"Timeout was reached",network},
        {"Mail connection closed",network},{"database is locked",storage},
        {"The POP3 server rejected the request",server}
    };
    for (const auto& [message,expected] : cases) {
        const auto result = connection_issue(message);
        if (result != expected || !*issue_code(result) || !*issue_label(result)) {
            std::fprintf(stderr,"Unexpected classification for %s\n",message);
            return 1;
        }
        if (result != none && !*connection_advice(result,false,false)) return 1;
    }
    if (std::wstring_view(connection_advice(auth,true,false)).find(L"Google") == std::wstring_view::npos ||
        std::wstring_view(connection_advice(auth,false,true)).find(L"애플리케이션 비밀번호") == std::wstring_view::npos) return 1;
    ConnectionCheck partial;
    partial.incoming = none;
    partial.outgoing = tls;
    if (partial.issue() != tls) return 1;
    partial.incoming = auth;
    partial.outgoing = skipped;
    if (partial.issue() != auth) return 1;
    AccountReport report{partial,"",300000};
    if (report.issue() != auth) return 1;
    report.synced(none);
    if (!report.recovered || report.issue() != none || report.retryAt) return 1;
    report = {{none,tls},"",5000};
    report.synced(none);
    if (report.recovered || report.issue() != tls || report.retryAt != 5000) return 1;
    report.synced(auth);
    if (report.issue() != auth) return 1;
    report.synced(none);
    if (report.issue() != tls) return 1;
    report = {{none,none},"",0};
    report.synced(storage);
    if (report.issue() != none) return 1;
    report.synced(credentials);
    if (report.issue() != credentials) return 1;
    report.synced(none);
    if (report.issue() != none) return 1;
    std::puts("Connection diagnostics and recovery passed");
}
