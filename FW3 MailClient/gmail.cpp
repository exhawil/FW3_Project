#include "gmail.hpp"
#include <set>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <wincrypt.h>
#include "Fw3Data.hpp"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <unordered_set>

namespace mail {
namespace {
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
const std::string oauthHost = "https://oauth2.googleapis.com/token";
const std::string scope = "https://mail.google.com/";

void cancelled(std::stop_token stop) {
    if (stop.stop_requested()) throw std::runtime_error("Operation cancelled");
}
std::string lower(std::string_view value) {
    std::string out(value);
    for (auto& c : out) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return out;
}

class GmailThrottled : public std::runtime_error {
public:
    GmailThrottled() : std::runtime_error("Gmail에서 일시적으로 요청 또는 연결을 제한했습니다.") {}
};

void check_gmail_throttle(std::string_view response) {
    const auto value = lower(response);
    for (const std::string_view marker : {"[limit]","[overquota]","too many", "rate limit", "bandwidth limit", "quota exceeded"})
        if (value.find(marker) != value.npos) throw GmailThrottled{};
}

// Keep a server snapshot and its local writes in order across the GUI and CLI.
class AccountSyncLock {
public:
    AccountSyncLock(std::string_view account,std::stop_token stop)
        : mutex_(CreateMutexW(nullptr,FALSE,(L"Local\\FW3MailAccountSync-" + wide(sha256(lower(account)))).c_str()),
                 CloseHandle) {
        if (!mutex_) throw std::runtime_error("메일 계정 동기화 잠금을 만들 수 없습니다.");
        for (;;) {
            cancelled(stop);
            const auto wait = WaitForSingleObject(mutex_.get(),100);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) break;
            if (wait != WAIT_TIMEOUT) throw std::runtime_error("메일 계정 동기화 잠금을 얻을 수 없습니다.");
        }
    }
    ~AccountSyncLock() { ReleaseMutex(mutex_.get()); }
    AccountSyncLock(const AccountSyncLock&) = delete;
    AccountSyncLock& operator=(const AccountSyncLock&) = delete;

private:
    std::unique_ptr<void,decltype(&CloseHandle)> mutex_;
};
std::string base64url(std::string_view bytes) {
    auto text = base64(bytes);
    for (char& c : text) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
    while (text.ends_with('=')) text.pop_back();
    return text;
}
std::string from_hex(std::string_view hex) {
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        unsigned code{};
        std::from_chars(hex.data() + i, hex.data() + i + 2, code, 16);
        out += static_cast<char>(code);
    }
    return out;
}
std::string percent(std::string_view value) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~') out += static_cast<char>(c);
        else { out += '%'; out += digits[c >> 4]; out += digits[c & 15]; }
    }
    return out;
}
std::string unpercent(std::string_view value) {
    std::string out;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            unsigned code{};
            const auto parsed = std::from_chars(value.data() + i + 1, value.data() + i + 3, code, 16);
            if (parsed.ec == std::errc{} && parsed.ptr == value.data() + i + 3) {
                out += static_cast<char>(code); i += 2; continue;
            }
        }
        out += value[i] == '+' ? ' ' : value[i];
    }
    return out;
}
std::string fields(std::initializer_list<std::pair<std::string_view, std::string_view>> values) {
    std::string out;
    for (auto [key, value] : values) {
        if (!out.empty()) out += '&';
        out += percent(key) + '=' + percent(value);
    }
    return out;
}

struct Network {
    Network() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT)) throw std::runtime_error("Could not initialize networking");
    }
    ~Network() { curl_global_cleanup(); }
};
void initialize_network() {
    static const Network network;
}
using Curl = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;
Curl connection(const std::string& url, std::stop_token* stop) {
    initialize_network();
    Curl curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) throw std::runtime_error("Could not create network connection");
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 90L);
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https,imap,imaps,pop3,pop3s,smtp,smtps");
    curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION,
        +[](void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int {
            return static_cast<std::stop_token*>(user)->stop_requested() ? 1 : 0;
        });
    curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, stop);
    return curl;
}
void perform(CURL* curl, std::stop_token stop) {
    const auto result = curl_easy_perform(curl);
    if (result == CURLE_OK) return;
    cancelled(stop);
    throw std::runtime_error(curl_easy_strerror(result));
}
json request(const std::string& url, std::stop_token stop, std::string_view body = {}, std::string_view token = {}) {
    auto curl = connection(url, &stop);
    std::string answer;
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &answer);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION,
        +[](char* data, size_t size, size_t count, void* user) -> size_t {
            auto& out = *static_cast<std::string*>(user);
            const auto bytes = size * count;
            if (bytes > 1024 * 1024 - out.size()) return 0;
            try { out.append(data, bytes); } catch (...) { return 0; }
            return bytes;
        });
    if (!body.empty()) {
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
    }
    if (!token.empty()) {
        curl_easy_setopt(curl.get(), CURLOPT_HTTPAUTH, CURLAUTH_BEARER);
        curl_easy_setopt(curl.get(), CURLOPT_XOAUTH2_BEARER, std::string(token).c_str());
    }
    perform(curl.get(), stop);
    long http{};
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &http);
    if (http == 429) throw GmailThrottled{};
    auto parsed = json::parse(answer, nullptr, false);
    if (http < 200 || http >= 300 || !parsed.is_object()) {
        auto error = "Google request failed (HTTP " + std::to_string(http) + ")";
        if (parsed.is_object() && parsed.contains("error") && parsed["error"].is_string()) {
            const auto code = parsed["error"].get<std::string>();
            if (code == "invalid_grant")
                throw std::runtime_error("Google 인증이 만료되었거나 취소되었습니다. 설정에서 Google로 다시 로그인하세요.");
            error += ": " + code;
        }
        throw std::runtime_error(error);
    }
    return parsed;
}
std::string protect(std::string_view bytes, bool encrypt) {
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data()))}, out{};
    const auto ok = encrypt ? CryptProtectData(&in, L"FW3 MailClient Google account", nullptr, nullptr, nullptr,
                                                CRYPTPROTECT_UI_FORBIDDEN, &out)
                            : CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok) throw std::runtime_error("Windows could not protect or read the Gmail credential");
    const std::unique_ptr<BYTE, decltype(&LocalFree)> holder(out.pbData, LocalFree);
    return {reinterpret_cast<const char*>(out.pbData), out.cbData};
}
fs::path account_path(std::string_view address) {
    const auto normalized = lower(address);
    const auto addresses = recipients(normalized);
    if (addresses.size() != 1 || addresses.front() != normalized ||
        normalized.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-._+%@") != normalized.npos)
        throw std::runtime_error("Invalid Gmail account address");
    return data_directory() / L"Accounts" / wide(normalized + ".bin");
}
struct GmailAccess {
    std::timed_mutex mutex;
    std::string credentials, token;
    Clock::time_point expires{};
};

std::shared_ptr<GmailAccess> gmail_access_cache(std::string_view address) {
    static std::mutex mutex;
    static std::map<std::string,std::shared_ptr<GmailAccess>> accounts;
    const auto key = lower(address);
    const std::lock_guard lock(mutex);
    auto& item = accounts[key];
    if (!item) item = std::make_shared<GmailAccess>();
    return item;
}

std::string access(std::string_view address,std::stop_token stop,Clock::time_point* expires = nullptr) {
    const auto item = gmail_access_cache(address);
    std::unique_lock lock(item->mutex,std::defer_lock);
    while (!lock.try_lock_for(100ms)) cancelled(stop);
    cancelled(stop);
    auto encrypted = read_file(account_path(address),65536);
    if (item->credentials != encrypted || item->token.empty() || item->expires <= Clock::now()+5min) {
        const auto secrets = json::parse(protect(encrypted,false));
        const auto started = Clock::now();
        const auto result = request(oauthHost,stop,fields({{"grant_type","refresh_token"},
            {"client_id",secrets.at("id").get_ref<const std::string&>()},
            {"client_secret",secrets.at("secret").get_ref<const std::string&>()},
            {"refresh_token",secrets.at("refresh").get_ref<const std::string&>()}}));
        item->token = result.at("access_token").get<std::string>();
        item->expires = started + std::chrono::seconds(std::clamp(result.value("expires_in",3600),1,3600));
        item->credentials = std::move(encrypted);
    }
    if (expires) *expires = item->expires;
    return item->token;
}

class GmailAccessRejected : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

void require_gmail_permission(const json& tokens) {
    const auto granted = " " + tokens.value("scope", std::string{}) + " ";
    if (granted.find(" " + scope + " ") == std::string::npos)
        throw std::runtime_error("Gmail 접근 권한이 허용되지 않았습니다. Google로 다시 로그인한 뒤 동의 화면에서 Gmail 메일 접근 항목을 선택하세요.");
}

class Socket {
public:
    explicit Socket(SOCKET value) : value_(value) {
        if (value == INVALID_SOCKET) throw std::runtime_error("Could not open OAuth loopback socket");
    }
    ~Socket() { closesocket(value_); }
    Socket(const Socket&) = delete;
    SOCKET get() const { return value_; }
private:
    SOCKET value_;
};
class NetworkTimeout : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
void ready(SOCKET socket,bool write,Clock::time_point deadline,std::stop_token stop,
           const char* timeoutMessage = "Network operation timed out") {
    while (Clock::now() < deadline) {
        cancelled(stop);
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socket, &set);
        timeval poll{0, 200000};
        const int result = select(0, write ? nullptr : &set, write ? &set : nullptr, nullptr, &poll);
        if (result > 0) return;
        if (result == SOCKET_ERROR) throw std::runtime_error("Socket connection failed");
    }
    cancelled(stop);
    throw NetworkTimeout(timeoutMessage);
}

const char* google_login_failure(std::string_view error) {
    if (error == "access_denied")
        return "Google에서 메일 접근을 허용하지 않았습니다. 로그인하려면 다시 시도해 Gmail 접근에 동의하세요.";
    if (error == "org_internal" || error == "admin_policy_enforced")
        return "이 Google 계정의 조직 정책에서 앱 연결을 허용하지 않습니다. 관리자에게 문의하거나 다른 계정을 선택하세요.";
    if (error == "server_error" || error == "temporarily_unavailable")
        return "Google 로그인 서비스에 일시적인 문제가 있습니다. 잠시 후 다시 시도하세요.";
    return "Google에서 로그인을 완료하지 못했습니다. 브라우저의 안내를 확인한 뒤 다시 시도하세요.";
}

std::string browser_code(const std::string& id,const std::string& verifier,std::string& redirect,std::stop_token stop,
                         const std::function<void(GmailLoginStage)>& progress) {
    initialize_network();
    std::optional<Socket> server;
    const auto serve = [&](auto& address,int family,const unsigned short& port,std::string_view host) {
        const auto candidate = socket(family,SOCK_STREAM,IPPROTO_TCP);
        if (candidate == INVALID_SOCKET) return false;
        server.emplace(candidate);
        BOOL exclusive = TRUE;
        int length = sizeof(address);
        if (setsockopt(candidate,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)) ||
            bind(candidate,reinterpret_cast<const sockaddr*>(&address),length) ||
            getsockname(candidate,reinterpret_cast<sockaddr*>(&address),&length) || listen(candidate,4)) {
            server.reset();
            return false;
        }
        redirect = "http://" + std::string(host) + ':' + std::to_string(ntohs(port)) + "/oauth";
        return true;
    };
    sockaddr_in6 ipv6{};
    ipv6.sin6_family = AF_INET6;
    ipv6.sin6_addr = IN6ADDR_LOOPBACK_INIT;
    if (!serve(ipv6,AF_INET6,ipv6.sin6_port,"[::1]")) {
        sockaddr_in ipv4{};
        ipv4.sin_family = AF_INET;
        ipv4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (!serve(ipv4,AF_INET,ipv4.sin_port,"127.0.0.1"))
            throw std::runtime_error("Google 로그인 응답을 받을 수 있는 로컬 연결을 열지 못했습니다.");
    }
    const auto state = random_hex(32);
    const auto url = "https://accounts.google.com/o/oauth2/v2/auth?" +
        fields({{"client_id", id}, {"redirect_uri", redirect}, {"response_type", "code"}, {"access_type", "offline"},
               {"prompt", "consent select_account"}, {"scope", scope + " openid email"}, {"state", state},
               {"code_challenge_method", "S256"}, {"code_challenge", base64url(from_hex(sha256(verifier)))}});
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        throw std::runtime_error("Could not open the browser for Google sign-in");
    if (progress) progress(GmailLoginStage::awaitingConsent);
    const auto deadline = Clock::now() + 3min;
    for (;;) {
        ready(server->get(),false,deadline,stop,
              "Google 로그인 대기 시간이 지났습니다. Google 계정 연결을 다시 열어 시도하세요.");
        Socket client(accept(server->get(),nullptr,nullptr));
        const DWORD ioTimeout = 1500;
        setsockopt(client.get(), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ioTimeout), sizeof(ioTimeout));
        setsockopt(client.get(), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ioTimeout), sizeof(ioTimeout));
        std::string request;
        char buffer[2048];
        const auto requestDeadline = std::min(deadline,Clock::now() + 1500ms);
        while (Clock::now() < requestDeadline && request.size() < 8192 && request.find("\r\n\r\n") == request.npos) {
            cancelled(stop);
            const auto count = recv(client.get(), buffer, sizeof(buffer), 0);
            if (count <= 0) break;
            request.append(buffer,count);
        }
        cancelled(stop);
        std::map<std::string, std::string> values;
        bool duplicate = false;
        const auto line = std::string_view(request).substr(0,request.find("\r\n"));
        constexpr std::string_view prefix = "GET /oauth?";
        constexpr std::string_view httpVersion = " HTTP/1.1";
        if (request.find("\r\n\r\n") < 8192 && line.starts_with(prefix) &&
            (line.ends_with(httpVersion) || line.ends_with(" HTTP/1.0"))) {
            auto query = line.substr(prefix.size(),line.size()-prefix.size()-httpVersion.size());
            while (!query.empty()) {
                const auto amp = query.find('&');
                const auto pair = query.substr(0, amp);
                const auto equal = pair.find('=');
                if (equal != pair.npos) {
                    auto name = unpercent(pair.substr(0,equal));
                    if (name == "state" || name == "code" || name == "error") {
                        const auto inserted = values.emplace(std::move(name),unpercent(pair.substr(equal+1))).second;
                        duplicate |= !inserted;
                    }
                }
                if (amp == query.npos) break;
                query.remove_prefix(amp + 1);
            }
        }
        const bool valid = !duplicate && values["state"] == state;
        const bool approved = valid && !values.contains("error") && !values["code"].empty();
        const std::string_view content = !valid ? "올바른 Google 로그인 응답이 아닙니다." : approved ?
            "Google에서 로그인 응답을 받았습니다. FW3 MailClient로 돌아가 연결 결과를 확인하세요." :
            google_login_failure(values["error"]);
        const auto response = std::string(valid ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n") +
            "Content-Type: text/plain; charset=UTF-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: " +
            std::to_string(content.size()) + "\r\n\r\n" + std::string(content);
        std::string_view remaining(response);
        while (!remaining.empty()) {
            const auto written = send(client.get(),remaining.data(),static_cast<int>(remaining.size()),0);
            if (written <= 0) break;
            remaining.remove_prefix(static_cast<size_t>(written));
        }
        shutdown(client.get(),SD_SEND);
        // Let the browser read the response and close its side of the connection.
        fd_set closing;
        FD_ZERO(&closing);
        FD_SET(client.get(),&closing);
        timeval grace{0,250'000};
        if (select(0,&closing,nullptr,nullptr,&grace) > 0)
            recv(client.get(),buffer,sizeof(buffer),0);
        if (!valid) continue;
        if (!approved) throw std::runtime_error(std::string(content));
        return std::move(values["code"]);
    }
}

std::string imap_quote(std::string_view value) {
    std::string out = "\"";
    for (const char c : value) {
        if (c == '\r' || c == '\n' || c == '\0') throw std::runtime_error("Invalid IMAP folder");
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + '"';
}
class MailStream {
public:
    MailStream(std::string url, std::stop_token stop, const ServerAccount* server = nullptr)
        : stop_(stop), curl_(connection(url, &stop_)) {
        curl_easy_setopt(curl_.get(), CURLOPT_CONNECT_ONLY, 1L);
        curl_easy_setopt(curl_.get(), CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(curl_.get(), CURLOPT_SSL_ENABLE_ALPN, 0L);
        if (server) {
            curl_easy_setopt(curl_.get(), CURLOPT_USERNAME, server->username.c_str());
            curl_easy_setopt(curl_.get(), CURLOPT_PASSWORD, server->password.c_str());
            curl_easy_setopt(curl_.get(), CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
        }
        perform(curl_.get(), stop_);
        curl_easy_getinfo(curl_.get(), CURLINFO_ACTIVESOCKET, &socket_);
        if (socket_ == CURL_SOCKET_BAD) throw std::runtime_error("Could not open the mail connection");
        set_deadline(30s);
    }
protected:
    void set_deadline(std::chrono::seconds timeout) { deadline_ = Clock::now() + timeout; }
    std::stop_token stop_;
    Curl curl_;
    curl_socket_t socket_{CURL_SOCKET_BAD};
    Clock::time_point deadline_;
    std::string pending_;
    size_t cursor_{};
    void send_bytes(std::string_view bytes) {
        while (!bytes.empty()) {
            cancelled(stop_);
            size_t written{};
            const auto code = curl_easy_send(curl_.get(), bytes.data(), bytes.size(), &written);
            if (code == CURLE_AGAIN) { ready(socket_, true, deadline_, stop_); continue; }
            if (code != CURLE_OK || !written) throw std::runtime_error("Could not send mail request");
            bytes.remove_prefix(written);
        }
    }
    void fill() {
        if (cursor_ && (cursor_ >= 65536 || cursor_ == pending_.size())) {
            pending_.erase(0, cursor_);
            cursor_ = 0;
        }
        char bytes[16384];
        while (true) {
            cancelled(stop_);
            if (Clock::now() >= deadline_) throw NetworkTimeout("Mail operation timed out");
            size_t count{};
            const auto code = curl_easy_recv(curl_.get(), bytes, sizeof(bytes), &count);
            if (code == CURLE_AGAIN) { ready(socket_, false, deadline_, stop_); continue; }
            if (code != CURLE_OK || !count) throw std::runtime_error("Mail connection closed");
            pending_.append(bytes, count);
            return;
        }
    }
    std::string line() {
        while (true) {
            const auto end = pending_.find("\r\n", cursor_);
            if (end != pending_.npos) {
                auto result = pending_.substr(cursor_, end - cursor_);
                cursor_ = end + 2;
                return result;
            }
            if (pending_.size() - cursor_ > 8 * 1024 * 1024) throw std::runtime_error("Mail response line exceeds limit");
            fill();
        }
    }
    std::string exact(size_t count) {
        std::string result;
        result.reserve(count);
        while (count) {
            if (pending_.size() == cursor_) fill();
            const auto n = std::min(count, pending_.size() - cursor_);
            result.append(pending_, cursor_, n);
            cursor_ += n; count -= n;
        }
        return result;
    }
};

struct ImapResponse { std::string line, literal; };
std::string incoming_url(const ServerAccount& account) {
    const char* scheme = account.protocol == ReceiveProtocol::imap
        ? (account.incomingStartTls ? "imap" : "imaps") : (account.incomingStartTls ? "pop3" : "pop3s");
    return std::string(scheme) + "://" + account.incomingHost + ':' + std::to_string(account.incomingPort);
}
class Imap : private MailStream {
public:
    Imap(std::string_view account, std::string_view token, std::stop_token stop)
        : MailStream("https://imap.gmail.com:993", stop) {
        const auto greeting = line();
        if (!greeting.starts_with("* OK")) {
            check_gmail_throttle(greeting);
            throw std::runtime_error("Invalid Gmail IMAP greeting");
        }
        const auto auth = base64("user=" + std::string(account) + '\x01' + "auth=Bearer " + std::string(token) + "\x01\x01");
        try { command("AUTHENTICATE XOAUTH2 " + auth,true); }
        catch (const GmailAccessRejected&) {
            const auto item = gmail_access_cache(account);
            const std::lock_guard lock(item->mutex);
            if (item->token == token) item->token.clear();
            throw;
        }
    }
    Imap(const ServerAccount& account, std::stop_token stop) : MailStream(incoming_url(account),stop,&account) {}
    bool supports_idle() {
        return std::ranges::any_of(command("CAPABILITY"),[](const ImapResponse& response) {
            return response.line.starts_with("* CAPABILITY ") &&
                (" " + response.line + " ").find(" IDLE ") != std::string::npos;
        });
    }
    bool idle_inbox(std::chrono::seconds time) {
        const auto tag = "FW" + std::to_string(++counter_);
        set_deadline(15s);
        send_bytes(tag + " IDLE\r\n");
        bool changed = false;
        const auto update = [&](const std::string& reply) {
            if (reply.starts_with("* BYE")) {
                check_gmail_throttle(reply);
                throw std::runtime_error("The server closed the IMAP connection");
            }
            if (reply.starts_with("* ") && reply.ends_with(" EXISTS")) changed = true;
        };
        for (;;) {
            const auto reply = line();
            if (reply.starts_with('+')) break;
            if (reply.starts_with(tag + ' ')) { check_gmail_throttle(reply); return false; }
            update(reply);
        }
        if (!changed) {
            // Periodically recheck the receive cursor even if a notification was missed.
            set_deadline(time);
            try {
                while (!changed) {
                    const auto reply = line();
                    if (reply.starts_with(tag + ' ')) { check_gmail_throttle(reply); return false; }
                    update(reply);
                }
            }
            catch (const NetworkTimeout&) {}
        }
        set_deadline(15s);
        send_bytes("DONE\r\n");
        for (;;) {
            const auto reply = line();
            if (reply.starts_with(tag + " OK")) return true;
            if (reply.starts_with(tag + ' ')) {
                check_gmail_throttle(reply);
                throw std::runtime_error("Could not finish Gmail IDLE");
            }
            update(reply);
        }
    }
    std::vector<ImapResponse> command(std::string_view request, bool authentication = false,
                                      bool includeCompletion = false) {
        set_deadline(90s);
        const auto tag = "FW" + std::to_string(++counter_);
        send_bytes(tag + ' ' + std::string(request) + "\r\n");
        std::vector<ImapResponse> responses;
        size_t remainingLiteralBytes = maxMessageBytes;
        std::string authStatus;
        while (true) {
            auto text = line();
            if (text.starts_with(tag + ' ')) {
                if (!text.starts_with(tag + " OK")) {
                    check_gmail_throttle(text);
                    if (authentication && authStatus == "401")
                        throw GmailAccessRejected("Gmail에서 현재 인증을 거부했습니다. 다시 연결합니다.");
                    if (authentication)
                        throw std::runtime_error("Google 로그인은 완료됐지만 Gmail 서버에서 IMAP 연결을 거부했습니다" +
                            (authStatus.empty() ? std::string{} : " (Gmail 상태 " + authStatus + ")") + ".");
                    throw std::runtime_error("The server rejected the IMAP operation: " + text);
                }
                if (includeCompletion) responses.push_back({std::move(text),{}});
                return responses;
            }
            if (text.starts_with("* BYE")) {
                check_gmail_throttle(text);
                throw std::runtime_error("The server closed the IMAP connection");
            }
            if (text.starts_with('+') && authentication) {
                if (text.starts_with("+ ") && text.size() <= 2048) {
                    try {
                        const auto details = json::parse(unbase64(std::string_view(text).substr(2)), nullptr, false);
                        if (details.is_object()) {
                            const auto status = details.value("status", std::string{});
                            if (status.size() == 3 && status.find_first_not_of("0123456789") == std::string::npos)
                                authStatus = status;
                        }
                    } catch (const std::exception&) {
                        // Gmail still expects the empty SASL response when details are unreadable.
                    }
                }
                send_bytes("\r\n");
                continue;
            }
            if (text.ends_with('}')) {
                const auto start = text.rfind('{');
                if (start == text.npos) throw std::runtime_error("Invalid IMAP literal");
                auto size = std::string_view(text).substr(start + 1, text.size() - start - 2);
                if (size.ends_with('+')) size.remove_suffix(1);
                size_t count{};
                const auto value = std::from_chars(size.data(), size.data() + size.size(), count);
                if (value.ec != std::errc{} || value.ptr != size.data() + size.size() || count > remainingLiteralBytes)
                    throw std::runtime_error("Invalid or oversized IMAP literal");
                remainingLiteralBytes -= count;
                auto literal = exact(count);
                text += " " + line();
                responses.push_back({std::move(text), std::move(literal)});
            } else responses.push_back({std::move(text), {}});
        }
    }
private:
    size_t counter_{};
};

class Pop3 : private MailStream {
public:
    Pop3(const ServerAccount& account, std::stop_token stop) : MailStream(incoming_url(account),stop,&account) {}
    void check_inbox() {
        send_bytes("STAT\r\n");
        if (!line().starts_with("+OK ")) throw std::runtime_error("POP3 STAT failed");
    }
    std::string command(std::string_view request) {
        set_deadline(90s);
        send_bytes(std::string(request) + "\r\n");
        if (!line().starts_with("+OK")) throw std::runtime_error("The POP3 server rejected the request");
        std::string response;
        while (true) {
            auto text = line();
            if (text == ".") return response;
            if (text.starts_with("..")) text.erase(0,1);
            if (text.size() + 2 > maxMessageBytes - response.size())
                throw std::runtime_error("POP3 response exceeds the size limit");
            response += text;
            response += "\r\n";
        }
    }
};


std::string imap_name(std::string_view value) {
    std::string out;
    while (!value.empty()) {
        const auto next = value.find('&');
        out += value.substr(0, next);
        if (next == value.npos) break;
        value.remove_prefix(next + 1);
        const auto close = value.find('-');
        if (close == value.npos) { out += '&'; out += value; break; }
        if (!close) out += '&';
        else {
            try {
                std::string encoded(value.substr(0, close));
                std::replace(encoded.begin(), encoded.end(), ',', '/');
                while (encoded.size() % 4) encoded += '=';
                const auto bytes = unbase64(encoded);
                std::wstring chars;
                for (size_t i = 0; i + 1 < bytes.size(); i += 2)
                    chars += static_cast<wchar_t>((static_cast<unsigned char>(bytes[i]) << 8) |
                                                 static_cast<unsigned char>(bytes[i + 1]));
                out += utf8(chars);
            } catch (const std::runtime_error&) { out += value.substr(0, close); }
        }
        value.remove_prefix(close + 1);
    }
    return out;
}
std::string imap_atom(std::string_view& v) {
    const auto first = v.find_first_not_of(' ');
    if (first == v.npos) { v = {}; return {}; }
    v.remove_prefix(first);
    if (v[0] != '"') {
        const auto end = v.find(' ');
        auto out = std::string(v.substr(0, end));
        v.remove_prefix(end == v.npos ? v.size() : end);
        return out;
    }
    std::string out;
    for (size_t i = 1; i < v.size(); ++i) {
        if (v[i] == '"') { v.remove_prefix(i + 1); return out; }
        if (v[i] == '\\' && i + 1 < v.size()) ++i;
        out += v[i];
    }
    return {};
}
struct Folder { std::string wire, name, flags; };
const Folder& gmail_folder(const std::vector<Folder>& folders,std::string_view selected) {
    const auto target = std::ranges::find_if(folders,[&](const auto& folder) {
        if (selected.empty() || lower(selected) == "inbox") return lower(folder.wire) == "inbox";
        return selected == folder.name || selected == folder.wire;
    });
    if (target == folders.end()) throw std::runtime_error("Gmail folder does not exist");
    return *target;
}

std::vector<Folder> imap_folders(Imap& imap) {
    std::vector<Folder> result;
    for (const auto& response : imap.command("LIST \"\" \"*\"")) {
        if (!response.line.starts_with("* LIST (")) continue;
        auto line = std::string_view(response.line).substr(8);
        const auto end = line.find(')');
        if (end == line.npos) continue;
        auto flags = lower(line.substr(0, end));
        if (flags.find("\\noselect") != flags.npos) continue;
        line.remove_prefix(end + 1);
        imap_atom(line);
        auto name = response.literal.empty() ? imap_atom(line) : response.literal;
        if (!name.empty()) result.push_back({name, lower(name) == "inbox" ? "INBOX" : imap_name(name), std::move(flags)});
    }
    if (result.empty()) throw std::runtime_error("Gmail returned no selectable folders");
    return result;
}
std::vector<std::string> ids(const std::vector<ImapResponse>& responses,bool requireSnapshot = false) {
    std::vector<std::string> out;
    bool found = false;
    for (const auto& response : responses) {
        if (response.line != "* SEARCH" && !response.line.starts_with("* SEARCH ")) continue;
        found = true;
        auto line = std::string_view(response.line).substr(8);
        while (!line.empty()) {
            auto id = imap_atom(line);
            if (!id.empty() && id.front() != '0' && id.find_first_not_of("0123456789") == id.npos)
                out.push_back(std::move(id));
            else if (requireSnapshot && !id.empty()) throw std::runtime_error("서버의 메일 목록 응답이 올바르지 않습니다.");
        }
    }
    if (requireSnapshot && !found) throw std::runtime_error("서버에서 메일 목록 응답을 받지 못했습니다.");
    return out;
}
std::string number_after(std::string_view text, std::string_view key) {
    const auto start = text.find(key);
    if (start == text.npos) return {};
    const auto value = text.substr(start + key.size());
    return std::string(value.substr(0, value.find_first_not_of("0123456789")));
}

bool uid_before(std::string_view a,std::string_view b) {
    return a.size() == b.size() ? a < b : a.size() < b.size();
}

struct SyncUids {
    std::vector<std::string> values;
    bool entireFolder{};
    std::optional<Id> checkpoint;
};

SyncUids folder_sync_uids(const std::vector<ImapResponse>& replies,int limit) {
    auto uids = ids(replies,true);
    std::ranges::sort(uids,uid_before);
    uids.erase(std::unique(uids.begin(),uids.end()),uids.end());
    const bool entire = !limit || uids.size() <= static_cast<size_t>(limit);
    if (!entire) uids.erase(uids.begin(),uids.end()-limit);
    return {std::move(uids),entire};
}

constexpr int initialReceiveLimit = 100, receiveBatchLimit = 250;

Id numeric_uid(std::string_view value) {
    unsigned long uid{};
    const auto result = std::from_chars(value.data(),value.data()+value.size(),uid);
    if (result.ec != std::errc{} || result.ptr != value.data()+value.size() || !uid)
        throw std::runtime_error("서버의 메일 식별자가 올바르지 않습니다.");
    return uid;
}

std::string mailbox_validity(const std::vector<ImapResponse>& replies) {
    for (const auto& reply : replies)
        if (auto validity = number_after(reply.line,"UIDVALIDITY "); !validity.empty()) return validity;
    throw std::runtime_error("IMAP UIDVALIDITY를 확인할 수 없습니다.");
}

template<class Client>
SyncUids select_sync_uids(Store& store,Client& imap,std::string_view account,
                         std::string_view generation,int limit) {
    if (generation.empty()) return folder_sync_uids(imap.command("UID SEARCH ALL"),limit);
    const auto cursor = store.receive_cursor(account,generation);
    if (!cursor) {
        auto result = folder_sync_uids(imap.command("UID SEARCH ALL"),initialReceiveLimit);
        result.entireFolder = false;
        result.checkpoint = result.values.empty() ? 0 : numeric_uid(result.values.back());
        return result;
    }
    if (*cursor >= MAXDWORD) return {};
    auto result = folder_sync_uids(imap.command("UID SEARCH UID " + std::to_string(*cursor + 1) + ":*"),0);
    // IMAP ranges run in either direction when '*' is below the requested lower bound.
    std::erase_if(result.values,[&](const auto& uid) { return numeric_uid(uid) <= *cursor; });
    if (result.values.size() > receiveBatchLimit) result.values.resize(receiveBatchLimit);
    result.entireFolder = false;
    if (!result.values.empty()) result.checkpoint = numeric_uid(result.values.back());
    return result;
}

void finish_folder_sync(Store& store,std::string_view account,std::string_view folder,
    std::string_view generation,const SyncUids& uids,const std::vector<RemoteRow>& snapshot,bool missing,
    std::stop_token stop,int* newMessages) {
    cancelled(stop);
    if (!snapshot.empty() || uids.entireFolder) {
        store.sync(account,folder,snapshot,uids.entireFolder && !missing,stop,newMessages);
    }
    if (missing) throw std::runtime_error("서버에서 일부 메일 응답을 받지 못했습니다. 기존 메일을 유지했습니다.");
    if (uids.checkpoint) {
        cancelled(stop);
        store.save_receive_cursor(account,generation,*uids.checkpoint);
    }
}

struct UidBatch {
    std::string commandSet;
    std::set<std::string_view,std::less<>> remaining;
    explicit UidBatch(std::span<const std::string> uids) {
        for (const auto& uid : uids) {
            if (!commandSet.empty()) commandSet += ',';
            commandSet += uid;
            remaining.insert(uid);
        }
    }
    bool answered(std::string_view uid) {
        const auto item = remaining.find(uid);
        if (item == remaining.end()) return false;
        remaining.erase(item);
        return true;
    }
};
std::string choose_account(std::string_view requested) {
    if (!requested.empty()) return lower(requested);
    const auto accounts = gmail_accounts();
    if (accounts.empty()) throw std::runtime_error("Connect a Gmail account first");
    if (accounts.size() != 1) throw std::runtime_error("Select a Gmail account");
    return accounts.front();
}
}

std::vector<std::string> gmail_accounts() {
    const auto root = data_directory() / L"Accounts";
    std::vector<std::string> accounts;
    if (!fs::is_directory(root)) return accounts;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (entry.is_regular_file() && entry.path().extension() == L".bin")
            accounts.push_back(utf8(entry.path().stem().wstring()));
    }
    std::ranges::sort(accounts);
    return accounts;
}
namespace { bool has_server(std::string_view account); }
std::string mail_default_sender() {
    wchar_t value[321]{};
    DWORD bytes = sizeof(value);
    if (!fw3::data::read(L"FW3 MailClient", L"DefaultSender", value, bytes) ||
        bytes < sizeof(wchar_t) || bytes % sizeof(wchar_t) || value[bytes / sizeof(wchar_t) - 1] != L'\0')
        return {};
    const auto account = utf8(value);
    return !account.empty() && (fs::is_regular_file(account_path(account)) || has_server(account)) ? account : std::string{};
}
void mail_set_default_sender(std::string_view requested) {
    const auto account = lower(requested);
    if (!fs::is_regular_file(account_path(account)) && !has_server(account))
        throw std::runtime_error("이 메일 계정을 먼저 연결하세요.");
    const auto value = wide(account);
    const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    if (!fw3::data::write(L"FW3 MailClient", L"DefaultSender", value.c_str(), bytes))
        throw std::runtime_error("Could not save the default sender");
}
namespace {
constexpr size_t credentialLimit = 128 * 1024;
constexpr wchar_t oauthClientSetting[] = L"GoogleOAuthClient";

std::string_view packaged_client_document() {
    const auto module = GetModuleHandleW(nullptr);
    const auto info = FindResourceW(module,L"FW3_GOOGLE_DESKTOP_OAUTH",RT_RCDATA);
    if (!info) return {};
    const auto bytes = SizeofResource(module,info);
    if (!bytes || bytes > credentialLimit) return {};
    const auto resource = LoadResource(module,info);
    const auto* data = resource ? static_cast<const char*>(LockResource(resource)) : nullptr;
    return data ? std::string_view(data,bytes) : std::string_view{};
}

struct OAuthClient {
    std::string id, secret;
};

OAuthClient parse_client(std::string_view document, bool downloaded) {
    try {
        const auto parsed = json::parse(document, nullptr, false);
        const auto& client = downloaded ? parsed.at("installed") : parsed;
        auto id = client.at(downloaded ? "client_id" : "id").get<std::string>();
        auto secret = client.at(downloaded ? "client_secret" : "secret").get<std::string>();
        if (!id.empty() && !secret.empty()) return {std::move(id), std::move(secret)};
    } catch (const json::exception&) {}
    throw std::runtime_error(downloaded
        ? "Google Cloud에서 받은 데스크톱 앱 OAuth JSON을 선택하세요."
        : "저장된 Google OAuth 인증 정보를 읽을 수 없습니다. 설정에서 인증 정보를 변경하세요.");
}
struct ConfiguredClient { OAuthClient client; GmailLoginClientSource source; };

ConfiguredClient configured_client() {
    constexpr auto unavailable = "저장된 Google OAuth 인증 정보를 읽을 수 없습니다. 설정에서 인증 정보를 다시 가져오세요.";
    const auto packaged = packaged_client_document();
    DWORD bytes{};
    if (fw3::data::read(L"FW3 MailClient",oauthClientSetting,nullptr,bytes) && bytes) {
        if (bytes <= credentialLimit) {
            std::string encrypted(bytes, '\0');
            if (fw3::data::read(L"FW3 MailClient",oauthClientSetting,encrypted.data(),bytes) && bytes) {
                try {
                    return {parse_client(protect(std::string_view(encrypted).substr(0,bytes),false),false),
                            GmailLoginClientSource::custom};
                } catch (const std::runtime_error&) {
                    if (packaged.empty()) throw;
                }
            }
        }
        if (packaged.empty()) throw std::runtime_error(unavailable);
    }
    if (!packaged.empty()) return {parse_client(packaged,true),GmailLoginClientSource::packaged};
    const auto accounts = gmail_accounts();
    if (accounts.empty()) throw std::runtime_error("먼저 Google 데스크톱 OAuth 인증 정보를 가져오세요.");
    const auto sender = mail_default_sender();
    const auto& google = std::ranges::find(accounts, sender) != accounts.end() ? sender : accounts.front();
    return {parse_client(protect(read_file(account_path(google),credentialLimit),false),false),
            GmailLoginClientSource::connectedAccount};
}
}

GmailLoginClientSource gmail_login_client_source() {
    try { return configured_client().source; }
    catch (const std::exception&) { return GmailLoginClientSource::unavailable; }
}

bool gmail_has_login_client() {
    return gmail_login_client_source() != GmailLoginClientSource::unavailable;
}

bool gmail_can_restore_login_client() {
    DWORD bytes{};
    return !packaged_client_document().empty() &&
        fw3::data::read(L"FW3 MailClient",oauthClientSetting,nullptr,bytes) && bytes != 0;
}

void gmail_restore_login_client() {
    const auto packaged = packaged_client_document();
    if (packaged.empty()) throw std::runtime_error("이 설치본에는 Google 로그인 설정이 포함되어 있지 않습니다.");
    (void)parse_client(packaged,true);
    if (!gmail_can_restore_login_client()) return;
    if (!fw3::data::write(L"FW3 MailClient",oauthClientSetting,"",0))
        throw std::runtime_error("설치본 기본 Google 인증 설정으로 복원하지 못했습니다.");
}

namespace {
fs::path server_path(std::string_view address) {
    return data_directory() / L"ServerAccounts" / account_path(address).filename();
}
bool has_server(std::string_view account) {
    return fs::is_regular_file(server_path(account));
}
void validate_server(const ServerAccount& account) {
    (void)server_path(account.address);
    const auto validHost = [](const auto& host) {
        return !host.empty() && host.size() <= 253 &&
            host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == host.npos;
    };
    if (!validHost(account.incomingHost) || !validHost(account.smtpHost) || !account.incomingPort ||
        !account.smtpPort || account.incomingPort > 65535 || account.smtpPort > 65535)
        throw std::invalid_argument("메일 서버 주소와 포트를 확인하세요.");
    if (account.username.empty() || account.password.empty() || account.username.size() > 512 ||
        account.password.size() > 4096 || account.username.find_first_of("\r\n") != account.username.npos ||
        account.password.find_first_of("\r\n") != account.password.npos ||
        account.username.find('\0') != account.username.npos || account.password.find('\0') != account.password.npos)
        throw std::invalid_argument("메일 로그인 이름과 비밀번호를 확인하세요.");
}
ServerAccount read_server(const std::string& address) {
    const auto setting = json::parse(protect(read_file(server_path(address), credentialLimit), false));
    ServerAccount out;
    out.address = address;
    out.username = setting.at("username").get<std::string>();
    out.password = setting.at("password").get<std::string>();
    out.incomingHost = setting.at("incomingHost").get<std::string>();
    out.smtpHost = setting.at("smtpHost").get<std::string>();
    out.protocol = setting.at("protocol") == "pop3" ? ReceiveProtocol::pop3 : ReceiveProtocol::imap;
    out.incomingPort = setting.at("incomingPort").get<unsigned>();
    out.smtpPort = setting.at("smtpPort").get<unsigned>();
    out.incomingStartTls = setting.at("incomingStartTls").get<bool>();
    out.smtpStartTls = setting.at("smtpStartTls").get<bool>();
    validate_server(out);
    return out;
}
std::string smtp_url(const ServerAccount& account) {
    return std::string(account.smtpStartTls ? "smtp://" : "smtps://") + account.smtpHost + ':' + std::to_string(account.smtpPort);
}
void password_options(CURL* curl, const ServerAccount& account) {
    curl_easy_setopt(curl, CURLOPT_USERNAME, account.username.c_str());
    curl_easy_setopt(curl, CURLOPT_PASSWORD, account.password.c_str());
    curl_easy_setopt(curl, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
}
std::string choose_address(std::string_view requested) {
    if (!requested.empty()) return lower(requested);
    const auto accounts = mail_accounts();
    if (accounts.size() == 1) return accounts.front();
    throw std::runtime_error(accounts.empty() ? "메일 계정을 먼저 연결하세요." : "메일 계정을 선택하세요.");
}

std::string sending_account(std::string_view requested) {
    auto account = requested.empty() ? mail_default_sender() : choose_address(requested);
    if (account.empty()) throw std::runtime_error("설정에서 기본 발신 계정을 지정하세요.");
    return account;
}

Curl smtp_connection(const std::string& account,std::stop_token& stop) {
    if (has_server(account)) {
        const auto server = read_server(account);
        auto curl = connection(smtp_url(server),&stop);
        password_options(curl.get(),server);
        return curl;
    }
    const auto token = access(account,stop);
    auto curl = connection("smtps://smtp.gmail.com:465",&stop);
    curl_easy_setopt(curl.get(), CURLOPT_USERNAME, account.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_XOAUTH2_BEARER, token.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_LOGIN_OPTIONS, "AUTH=XOAUTH2");
    return curl;
}
}

std::vector<FileHistoryMailbox> file_history_mailboxes(std::span<const fs::path> extra,bool includeConnected,
                                       const std::function<void(std::string_view)>& reportError) {
    std::vector<FileHistoryMailbox> result;
    const auto append = [&](const fs::path& path) {
        if (std::ranges::none_of(result,[&](const auto& mailbox) { return same_store_path(path,mailbox.path); })) {
            auto label = read_mailbox_label(path);
            result.push_back({path,label.empty() ? path.stem().wstring() : std::move(label),{}});
        }
    };
    for (const auto& path : extra) append(path);
    if (includeConnected) {
        append(default_store_path());
        for (const auto& path : connected_store_paths()) append(path);
    }
    for (const auto& account : gmail_accounts()) {
        const auto online = google_store_path(account);
        std::error_code error;
        if (includeConnected && fs::is_regular_file(online,error)) append(online);
        const auto current = std::ranges::find_if(result,[&](const auto& mailbox) { return same_store_path(mailbox.path,online); });
        if (current == result.end()) continue;
        current->label = wide(account);
        try {
            const auto sources = Store(online,true,250,Store::CacheUse::metadata,Store::OpenMode::readOnly).google_mailbox_sources();
            for (auto& mailbox : result)
                if (std::ranges::any_of(sources,[&](const auto& path) { return same_store_path(path,mailbox.path); }))
                    mailbox.excludedAccounts.push_back(account);
        } catch (const std::exception& error) {
            if (reportError) reportError(error.what());
            else throw;
        }
    }
    return result;
}

std::vector<std::string> server_accounts() {
    std::vector<std::string> accounts;
    const auto folder = data_directory() / L"ServerAccounts";
    if (fs::is_directory(folder)) {
        for (const auto& entry : fs::directory_iterator(folder)) {
            if (entry.is_regular_file() && entry.path().extension() == L".bin")
                accounts.push_back(utf8(entry.path().stem().wstring()));
        }
    }
    std::ranges::sort(accounts);
    return accounts;
}

std::vector<std::string> mail_accounts() {
    auto accounts = gmail_accounts();
    auto servers = server_accounts();
    accounts.insert(accounts.end(),std::make_move_iterator(servers.begin()),std::make_move_iterator(servers.end()));
    std::ranges::sort(accounts);
    accounts.erase(std::unique(accounts.begin(), accounts.end()), accounts.end());
    return accounts;
}

static void persist_server_account(const ServerAccount& account,std::stop_token stop,bool assignDefault) {
    validate_server(account);
    const auto email = lower(account.address);
    if (fs::is_regular_file(account_path(email)))
        throw std::runtime_error("이 주소는 Google 로그인으로 이미 연결되어 있습니다.");
    if (account.protocol == ReceiveProtocol::imap) {
        Imap imap(account,stop);
        (void)imap_folders(imap);
    } else {
        Pop3 pop(account,stop);
        (void)pop.command("UIDL");
    }
    auto smtp = connection(smtp_url(account),&stop);
    password_options(smtp.get(),account);
    curl_easy_setopt(smtp.get(),CURLOPT_CONNECT_ONLY,1L);
    perform(smtp.get(),stop);
    cancelled(stop);
    const auto saved = json{{"username",account.username},{"password",account.password},
        {"incomingHost",account.incomingHost},{"smtpHost",account.smtpHost},
        {"protocol",account.protocol == ReceiveProtocol::pop3 ? "pop3" : "imap"},
        {"incomingPort",account.incomingPort},{"smtpPort",account.smtpPort},
        {"incomingStartTls",account.incomingStartTls},{"smtpStartTls",account.smtpStartTls}}.dump();
    const auto path = server_path(email);
    fs::create_directories(path.parent_path());
    write_file(path,protect(saved,true),true);
    if (assignDefault && mail_default_sender().empty()) mail_set_default_sender(email);
}

void save_server_account(const ServerAccount& account,std::stop_token stop) {
    persist_server_account(account,stop,true);
}

ServerAccount server_account_settings(std::string_view address) {
    auto account = read_server(lower(address));
    account.password.clear();
    return account;
}

void update_server_account(ServerAccount account,std::stop_token stop) {
    const auto existing = read_server(lower(account.address));
    if (account.password.empty()) account.password = existing.password;
    persist_server_account(account,stop,false);
}

void gmail_save_login_client(const fs::path& credentials) {
    auto client = parse_client(read_file(credentials, credentialLimit), true);
    const auto encrypted = protect(json{{"id", client.id}, {"secret", client.secret}}.dump(), true);
    if (encrypted.size() > credentialLimit || !fw3::data::write(L"FW3 MailClient", oauthClientSetting,
            encrypted.data(), static_cast<DWORD>(encrypted.size())))
        throw std::runtime_error("Google OAuth 인증 정보를 저장할 수 없습니다.");
}

std::string gmail_login(const fs::path& credentials,std::stop_token stop,
                        const std::function<void(GmailLoginStage)>& progress,std::string_view expectedAccount) {
    const auto [id, secret] = credentials.empty() ? configured_client().client
        : parse_client(read_file(credentials, credentialLimit), true);
    const auto verifier = random_hex(32);
    std::string redirect;
    const auto code = browser_code(id,verifier,redirect,stop,progress);
    if (progress) progress(GmailLoginStage::checkingAccount);
    const auto tokens = request(oauthHost, stop, fields({{"grant_type", "authorization_code"}, {"client_id", id},
        {"client_secret", secret}, {"code", code}, {"redirect_uri", redirect}, {"code_verifier", verifier}}));
    require_gmail_permission(tokens);
    const auto token = tokens.at("access_token").get<std::string>();
    const auto profile = request("https://openidconnect.googleapis.com/v1/userinfo", stop, {}, token);
    if (!profile.value("email_verified", false)) throw std::runtime_error("Google email address is unverified");
    const auto address = lower(profile.at("email").get<std::string>());
    if (!expectedAccount.empty() && address != lower(expectedAccount))
        throw std::runtime_error("선택한 Google 계정이 다릅니다. 연결 상태 창에서 확인한 계정으로 다시 로그인하세요.");
    if (has_server(address)) throw std::runtime_error("이 주소는 서버 계정으로 이미 연결되어 있습니다.");
    const auto refresh = tokens.at("refresh_token").get<std::string>();
    Imap test(address, token, stop);
    const auto path = account_path(address);
    fs::create_directories(path.parent_path());
    write_file(path, protect(json{{"id", id}, {"secret", secret}, {"refresh", refresh}}.dump(), true), true);
    if (mail_default_sender().empty()) mail_set_default_sender(address);
    return address;
}
namespace {
template<class Client>
int sync_uid_messages(Store& store,Client& imap,std::string_view account,const Folder& target,
                      std::string_view sourcePrefix,std::string_view generation,int limit,
                      std::stop_token stop,const MailSyncProgress& progress,int* newMessages = nullptr,bool incremental = true) {
    const auto local = std::string(account) + '/' + target.name;
    const bool gmail = sourcePrefix.empty();
    auto notifyAfter = newMessages && !generation.empty()
        ? store.receive_cursor(account,generation) : std::nullopt;
    const auto manualGeneration = !incremental && newMessages && !generation.empty()
        ? "manual:" + std::string(generation) : std::string{};
    if (!manualGeneration.empty()) {
        // A bounded manual sync can skip UIDs that automatic reception still needs to check.
        const auto manualCursor = store.receive_cursor(account,manualGeneration);
        if (manualCursor > notifyAfter) notifyAfter = manualCursor;
    }
    const auto planned = select_sync_uids(store,imap,account,incremental ? generation : std::string_view{},limit);
    const auto& uids = planned.values;
    bool missing = false;
    if (progress) progress(target.name,0,uids.size());
    std::vector<RemoteRow> snapshot;
    snapshot.reserve(uids.size());
    struct Download { std::string uid; RemoteRow row; };
    struct Candidate { Download mail; size_t bytes; };
    constexpr size_t batchBytes = 8 * 1024 * 1024;
    std::vector<Download> pending;
    size_t pendingBytes{}, processed{};
    const auto flush = [&] {
        if (pending.empty()) return;
        cancelled(stop);
        std::string set;
        for (const auto& item : pending) {
            if (!set.empty()) set += ',';
            set += item.uid;
        }
        for (auto& body : imap.command("UID FETCH " + set + " (UID BODY.PEEK[])")) {
            if (body.literal.empty()) continue;
            const auto id = number_after(body.line,"UID ");
            const auto item = std::ranges::find(pending,id,&Download::uid);
            if (item != pending.end() && item->row.raw.empty()) item->row.raw = std::move(body.literal);
        }
        cancelled(stop);
        std::vector<RemoteRow> rows;
        rows.reserve(pending.size());
        for (auto& item : pending) {
            if (item.row.raw.empty()) { missing = true; continue; }
            snapshot.push_back({item.row.id,{},item.row.unread,item.row.flagged,item.row.notifyArrival});
            rows.push_back(std::move(item.row));
        }
        if (!rows.empty()) store.sync(account,local,rows,false,stop,newMessages);
        processed += rows.size();
        if (progress) progress(target.name,processed,uids.size());
        pending.clear();
        pendingBytes = 0;
    };
    for (size_t start = 0; start < uids.size(); start += 100) {
        cancelled(stop);
        UidBatch batch(std::span(uids).subspan(start,std::min(size_t{100},uids.size()-start)));
        const auto fields = gmail ? " (UID X-GM-MSGID FLAGS RFC822.SIZE)" : " (UID FLAGS RFC822.SIZE)";
        std::vector<Candidate> candidates;
        for (const auto& response : imap.command("UID FETCH " + batch.commandSet + fields)) {
            auto uid = number_after(response.line,"UID ");
            auto id = gmail ? number_after(response.line,"X-GM-MSGID ") : std::string(sourcePrefix) + uid;
            const auto flagStart = response.line.find("FLAGS (");
            if (flagStart == response.line.npos) continue;
            const auto flagEnd = response.line.find(')',flagStart + 7);
            if (id.empty() || flagEnd == response.line.npos || !batch.answered(uid)) continue;
            const auto flags = lower(std::string_view(response.line).substr(flagStart + 7,
                flagEnd - flagStart - 7));
            if (flags.find("\\deleted") != flags.npos) { ++processed; continue; }
            const auto announced = number_after(response.line,"RFC822.SIZE ");
            size_t bytes{};
            const auto parsed = std::from_chars(announced.data(),announced.data()+announced.size(),bytes);
            bytes = parsed.ec == std::errc{} ? std::min(bytes,batchBytes) : batchBytes;
            const bool arrival = notifyAfter && numeric_uid(uid) > *notifyAfter;
            candidates.push_back({{std::move(uid),{std::move(id),{},flags.find("\\seen") == flags.npos,
                flags.find("\\flagged") != flags.npos,arrival}},bytes});
        }
        if (!candidates.empty()) {
            std::vector<std::string_view> sources;
            sources.reserve(candidates.size());
            for (const auto& candidate : candidates) sources.push_back(candidate.mail.row.id);
            const auto present = store.remote_presence(account,sources);
            for (size_t i = 0; i < candidates.size(); ++i) {
                auto& candidate = candidates[i];
                if (present[i]) {
                    snapshot.push_back(std::move(candidate.mail.row));
                    ++processed;
                    continue;
                }
                if (candidate.bytes > batchBytes - pendingBytes) flush();
                pendingBytes += candidate.bytes;
                pending.push_back(std::move(candidate.mail));
                if (pendingBytes >= batchBytes || pending.size() >= 32) flush();
            }
        }
        missing |= !batch.remaining.empty();
        flush();
        if (progress) progress(target.name,processed,uids.size());
    }
    finish_folder_sync(store,account,local,generation,planned,snapshot,missing,stop,newMessages);
    if (!manualGeneration.empty())
        store.save_receive_cursor(account,manualGeneration,uids.empty() ? 0 : numeric_uid(uids.back()));
    return static_cast<int>(snapshot.size());
}

template<class Client>
int sync_gmail_folder(Store& store,Client& imap,const std::string& account,const Folder& target,int limit,
                     std::stop_token stop,const MailSyncProgress& progress,bool receiving = false,
                     int* newMessages = nullptr) {
    if (progress) progress(target.name,0,std::nullopt);
    const auto selected = imap.command("EXAMINE " + imap_quote(target.wire));
    const auto generation = receiving || (newMessages && lower(target.wire) == "inbox")
        ? "gmail:" + mailbox_validity(selected) : std::string{};
    return sync_uid_messages(store,imap,account,target,{},generation,limit,stop,progress,newMessages,receiving);
}
}

static GmailCheck check_gmail(std::string_view requested,std::string_view selected,std::stop_token stop,bool sample) {
    const auto account = choose_account(requested);
    Imap imap(account,access(account,stop),stop);
    const auto folders = imap_folders(imap);
    const auto& folder = gmail_folder(folders,selected);
    GmailCheck result;
    result.folders = folders.size();
    bool receivedCount = false;
    for (const auto& reply : imap.command("EXAMINE " + imap_quote(folder.wire))) {
        const std::string_view line = reply.line;
        if (!line.starts_with("* ") || !line.ends_with(" EXISTS")) continue;
        const auto count = line.substr(2,line.size()-9);
        const auto value = std::from_chars(count.data(),count.data()+count.size(),result.messages);
        receivedCount = value.ec == std::errc{} && value.ptr == count.data()+count.size();
        if (receivedCount) break;
    }
    if (!receivedCount) throw std::runtime_error("Gmail did not return the mailbox message count");
    if (!sample || !result.messages) return result;
    for (const auto& reply : imap.command("UID FETCH * (UID BODY.PEEK[])")) {
        if (reply.literal.empty() || number_after(reply.line,"UID ").empty()) continue;
        const auto message = parse_attachment_metadata(reply.literal);
        result.sampleBytes = reply.literal.size();
        result.hasBody = !message.body.empty() || !message.html.empty();
        result.attachments = message.attachments.size();
        return result;
    }
    throw std::runtime_error("Gmail did not return the requested sample message");
}

GmailCheck gmail_check(std::string_view requested,std::string_view selected,std::stop_token stop) {
    return check_gmail(requested,selected,stop,true);
}

GmailCheck gmail_check_connection(std::string_view requested,std::stop_token stop) {
    return check_gmail(requested,{},stop,false);
}

GmailIdleCheck gmail_idle_check(std::string_view requested,std::stop_token stop) {
    const auto account = choose_account(requested);
    const auto elapsed = [](Clock::time_point from) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-from).count();
    };
    GmailIdleCheck result;
    {
        const auto started = Clock::now();
        Imap imap(account,access(account,stop),stop);
        result.advertised = imap.supports_idle();
        imap.command("EXAMINE INBOX");
        result.connectionMs = elapsed(started);
        if (result.advertised) {
            const auto waiting = Clock::now();
            result.acknowledged = imap.idle_inbox(3s);
            result.idleMs = elapsed(waiting);
        }
    }
    cancelled(stop);
    const auto reconnecting = Clock::now();
    Imap reconnected(account,access(account,stop),stop);
    reconnected.command("EXAMINE INBOX");
    result.reconnectMs = elapsed(reconnecting);
    return result;
}

int gmail_sync(Store& store, std::string_view requested, std::string_view selected, int limit, std::stop_token stop,
               const MailSyncProgress& progress,int* newMessages) {
    if (limit < 0 || limit > 10000) throw std::runtime_error("Gmail sync limit must be 1–10000 or all");
    const auto account = choose_account(requested);
    const AccountSyncLock accountLock(account,stop);
    Imap imap(account, access(account, stop), stop);
    if (progress) progress({},0,std::nullopt);
    const auto folders = imap_folders(imap);
    for (const auto& f : folders) store.create_folder(account + '/' + f.name);
    return sync_gmail_folder(store,imap,account,gmail_folder(folders,selected),limit,stop,progress,false,newMessages);
}

GmailSyncResult gmail_sync_all(Store& store,std::string_view requested,std::stop_token stop,
                              const std::function<void(size_t,size_t)>& folderProgress,
                              const MailSyncProgress& mailProgress,int* newMessages) {
    const auto account = choose_account(requested);
    const AccountSyncLock accountLock(account,stop);
    auto imap = std::make_unique<Imap>(account,access(account,stop),stop);
    if (mailProgress) mailProgress({},0,std::nullopt);
    auto folders = imap_folders(*imap);
    const auto priority = [](const Folder& folder) {
        if (folder.name == "INBOX") return 0;
        if (folder.flags.find("\\sent") != std::string::npos || folder.flags.find("\\trash") != std::string::npos) return 1;
        if (folder.flags.find("\\all") != std::string::npos) return 3;
        return 2;
    };
    std::ranges::stable_sort(folders,{},priority);
    for (const auto& folder : folders) store.create_folder(account + '/' + folder.name);
    GmailSyncResult result;
    if (folderProgress) folderProgress(0,folders.size());
    for (const auto& folder : folders) {
        cancelled(stop);
        try {
            result.mailLocations += sync_gmail_folder(store,*imap,account,folder,0,stop,mailProgress,false,newMessages);
            ++result.folders;
        } catch (const std::exception& error) {
            cancelled(stop);
            ++result.failed;
            if (result.firstError.empty()) result.firstError = folder.name + ": " + error.what();
            if (dynamic_cast<const GmailThrottled*>(&error)) {
                result.failed = folders.size() - result.folders;
                break;
            }
            if (result.folders + result.failed < folders.size()) {
                imap.reset();
                try { imap = std::make_unique<Imap>(account,access(account,stop),stop); }
                catch (const std::exception&) {
                    cancelled(stop);
                    result.failed = folders.size() - result.folders;
                    break;
                }
            }
        }
        if (folderProgress) folderProgress(result.folders + result.failed,folders.size());
    }
    return result;
}
namespace {
const Folder& select_folder(const std::vector<Folder>& folders, std::string_view requested) {
    const auto found = std::ranges::find_if(folders, [&](const Folder& folder) {
        return requested.empty() || lower(requested) == "inbox" ? lower(folder.wire) == "inbox"
            : folder.name == requested || folder.wire == requested;
    });
    if (found == folders.end()) throw std::runtime_error("메일 서버에 해당 폴더가 없습니다.");
    return *found;
}
std::string select_mailbox(Imap& imap, const Folder& folder, bool write = false) {
    return mailbox_validity(imap.command(std::string(write ? "SELECT " : "EXAMINE ") + imap_quote(folder.wire)));
}

template<class Client>
std::string mark_imap_folder_read(Client& imap,const Folder& folder) {
    const auto replies = imap.command("SELECT " + imap_quote(folder.wire));
    const auto validity = mailbox_validity(replies);
    if (std::ranges::none_of(replies,[](const ImapResponse& response) { return response.line == "* 0 EXISTS"; }))
        imap.command("UID STORE 1:* +FLAGS.SILENT (\\Seen)");
    return validity;
}
std::string account_key(const ServerAccount& account) {
    return sha256(incoming_url(account) + '\n' + account.username);
}
std::string uid_prefix(const ServerAccount& account, const Folder& folder, const std::string& validity) {
    return "imap:" + sha256(account_key(account) + '\n' + folder.wire) + ':' + validity + ':';
}
template<class Client>
int sync_imap_folder(Store& store,Client& imap,std::string_view address,const Folder& folder,
                     const std::string& prefix,int limit,std::stop_token stop,const MailSyncProgress& progress,
                     int* newMessages) {
    const auto generation = newMessages && lower(folder.wire) == "inbox" ? std::string_view(prefix) : std::string_view{};
    return sync_uid_messages(store,imap,address,folder,prefix,generation,limit,stop,progress,newMessages,false);
}

int sync_imap(Store& store,const ServerAccount& account,std::string_view selected,int limit,std::stop_token stop,
              const MailSyncProgress& progress,int* newMessages) {
    Imap imap(account,stop);
    if (progress) progress({},0,std::nullopt);
    const auto folders = imap_folders(imap);
    for (const auto& folder : folders) store.create_folder(account.address + '/' + folder.name);
    const auto& folder = select_folder(folders,selected);
    if (progress) progress(folder.name,0,std::nullopt);
    const auto prefix = uid_prefix(account,folder,select_mailbox(imap,folder));
    return sync_imap_folder(store,imap,account.address,folder,prefix,limit,stop,progress,newMessages);
}

int sync_pop3(Store& store, const ServerAccount& account, std::string_view folder, int limit, std::stop_token stop,
              const MailSyncProgress& progress) {
    if (!folder.empty() && lower(folder) != "inbox")
        throw std::runtime_error("POP3는 받은 편지함만 가져올 수 있습니다.");
    Pop3 pop(account,stop);
    if (progress) progress("INBOX",0,std::nullopt);
    const auto listing = pop.command("UIDL");
    std::vector<std::pair<std::string,std::string>> messages;
    std::string_view lines(listing);
    const auto prefix = "pop3:" + account_key(account) + ':';
    while (!lines.empty()) {
        cancelled(stop);
        const auto end = lines.find("\r\n");
        if (end == lines.npos) break;
        auto entry = lines.substr(0,end);
        lines.remove_prefix(end+2);
        auto message = imap_atom(entry);
        auto uid = imap_atom(entry);
        if (message.empty() || message.find_first_not_of("0123456789") != message.npos || uid.empty()) continue;
        messages.emplace_back(std::move(message),std::move(uid));
    }
    std::ranges::sort(messages,[](const auto& lhs,const auto& rhs){ return uid_before(rhs.first,lhs.first); });
    const auto local = account.address + "/INBOX";
    store.create_folder(local);
    struct Download { std::string_view number; std::string source; };
    std::vector<Download> pending;
    std::unordered_set<std::string_view> queued;
    constexpr size_t batchSize = 256;
    std::vector<Download> candidates;
    std::vector<std::string_view> sources;
    candidates.reserve(batchSize);
    sources.reserve(batchSize);
    const auto all = std::span(messages);
    const auto needsMore = [&] { return !limit || pending.size() < static_cast<size_t>(limit); };
    for (size_t start = 0; start < all.size() && needsMore(); start += batchSize) {
        cancelled(stop);
        candidates.clear();
        sources.clear();
        for (const auto& [number,uid] : all.subspan(start,std::min(batchSize,all.size()-start))) {
            if (queued.insert(uid).second) candidates.push_back({number,prefix+sha256(uid)});
        }
        if (candidates.empty()) continue;
        for (const auto& candidate : candidates) sources.push_back(candidate.source);
        const auto present = store.remote_presence(account.address,sources,true);
        for (size_t i = 0; i < candidates.size() && needsMore(); ++i)
            if (!present[i]) pending.push_back(std::move(candidates[i]));
    }
    if (progress) progress("INBOX",0,pending.size());
    int count = 0;
    for (auto& [number,id] : pending) {
        std::vector<RemoteRow> downloaded;
        downloaded.push_back({std::move(id),pop.command(std::string("RETR ").append(number)),true,false});
        store.sync(account.address,local,downloaded,false,stop);
        ++count;
        if (progress) progress("INBOX",count,pending.size());
    }
    return count;
}

struct ImapActionSession {
    std::string account;
    std::stop_token stop;
    AccountSyncLock accountLock;
    std::optional<ServerAccount> settings;
    std::unique_ptr<Imap> connection;
    std::vector<Folder> folders;
    std::string wire, validity;

    ImapActionSession(std::string name,std::stop_token token)
        : account(std::move(name)),stop(token),accountLock(account,stop) {
        if (has_server(account)) settings = read_server(account);
    }
    Imap& open() {
        if (!connection) {
            connection = settings ? std::make_unique<Imap>(*settings,stop) :
                std::make_unique<Imap>(account,access(account,stop),stop);
            folders = imap_folders(*connection);
        }
        return *connection;
    }
    void select(const Folder& folder) {
        if (wire == folder.wire) return;
        if (settings) validity = select_mailbox(*connection,folder,true);
        else connection->command("SELECT " + imap_quote(folder.wire));
        wire = folder.wire;
    }
};

std::string moved_imap_source(const std::vector<ImapResponse>& responses,std::string_view sourceUid,
                              const ServerAccount& account,const Folder& destination) {
    const auto number = [](std::string_view value) {
        std::uint32_t out{};
        const auto parsed = std::from_chars(value.data(),value.data()+value.size(),out);
        return parsed.ec == std::errc{} && parsed.ptr == value.data()+value.size() ? out : 0;
    };
    const auto singleton = [&](std::string_view value) {
        const auto colon = value.find(':');
        const auto uid = number(value.substr(0,colon));
        return colon == value.npos || number(value.substr(colon+1)) == uid ? uid : 0;
    };
    for (const auto& response : responses) {
        std::string_view text = response.line;
        imap_atom(text); // Untagged marker or the command tag.
        if (lower(imap_atom(text)) != "ok") continue;
        const auto start = text.find_first_not_of(' ');
        if (start == text.npos) continue;
        text.remove_prefix(start);
        if (lower(text.substr(0,9)) != "[copyuid ") continue;
        const auto end = text.find(']');
        if (end == text.npos) continue;
        text = text.substr(9,end-9);
        const auto validity = number(imap_atom(text));
        const auto source = singleton(imap_atom(text));
        const auto uid = singleton(imap_atom(text));
        if (validity && source && source == number(sourceUid) && uid && imap_atom(text).empty())
            return uid_prefix(account,destination,std::to_string(validity)) + std::to_string(uid);
    }
    return {};
}

void change_server(Store& store,const Row& row,std::string_view operation,bool value,ImapActionSession& session,
                   std::string_view destination = {}) {
    const auto& account = *session.settings;
    if (account.protocol != ReceiveProtocol::imap || !std::string_view(row.folder).starts_with(row.account+'/'))
        throw std::runtime_error("현재 계정 설정으로는 이 메일의 서버 상태를 변경할 수 없습니다.");
    auto& imap = session.open();
    const auto& folders = session.folders;
    const auto& folder = select_folder(folders,std::string_view(row.folder).substr(row.account.size()+1));
    session.select(folder);
    const auto prefix = uid_prefix(account,folder,session.validity);
    const auto uid = std::string_view(row.remoteId).starts_with(prefix) ? row.remoteId.substr(prefix.size()) : std::string{};
    if (uid.empty() || uid.find_first_not_of("0123456789") != uid.npos)
        throw std::runtime_error("서버 메일 식별자가 변경되었습니다. 폴더를 다시 동기화하세요.");
    if (operation == "unread" || operation == "flag") {
        const bool set = operation == "flag" ? value : !value;
        imap.command("UID STORE " + uid + (set ? " +FLAGS.SILENT (" : " -FLAGS.SILENT (") +
                     (operation == "flag" ? "\\Flagged)" : "\\Seen)"));
        if (operation == "flag") store.flag(row.id,value); else store.mark(row.id,value);
    } else if (operation == "archive" || operation == "trash" || operation == "restore-inbox" || operation == "move") {
        if (operation == "restore-inbox" && folder.flags.find("\\trash") == folder.flags.npos)
            throw std::runtime_error("서버의 휴지통에서 복원할 메일을 선택하세요.");
        const auto flag = operation == "archive" ? "\\archive" : "\\trash";
        const auto target = std::ranges::find_if(folders,[&](const Folder& f) {
            if (operation == "move") return destination == account.address + '/' + f.name;
            return operation == "restore-inbox" ? lower(f.wire) == "inbox" : f.flags.find(flag) != f.flags.npos;
        });
        if (target == folders.end()) throw std::runtime_error("메일 서버에 대상 폴더가 없습니다.");
        if (target->wire == folder.wire) return;
        const auto replies = imap.command("UID MOVE " + uid + ' ' + imap_quote(target->wire),false,true);
        const auto source = moved_imap_source(replies,uid,account,*target);
        store.relocate_remote(row.id,row.folder,source.empty() ? std::string{} : account.address + '/' + target->name,
                              false,source);
    } else throw std::runtime_error("Unknown message operation");
}
}

int mail_sync(Store& store, std::string_view requested, std::string_view folder, int limit, std::stop_token stop,
              const MailSyncProgress& progress,int* newMessages) {
    if (limit < 0 || limit > 10000) throw std::runtime_error("메일 동기화 한도는 1–10000 또는 전체입니다.");
    const auto account = choose_address(requested);
    if (!has_server(account)) return gmail_sync(store,account,folder,limit,stop,progress,newMessages);
    const AccountSyncLock accountLock(account,stop);
    const auto server = read_server(account);
    if (server.protocol == ReceiveProtocol::imap) return sync_imap(store,server,folder,limit,stop,progress,newMessages);
    const auto count = sync_pop3(store,server,folder,limit,stop,progress);
    if (newMessages) *newMessages += count;
    return count;
}

int mail_receive(Store& store,std::string_view requested,std::stop_token stop,const MailSyncProgress& progress,int* newMessages) {
    const auto account = choose_address(requested);
    const AccountSyncLock accountLock(account,stop);
    const Folder inboxFolder{"INBOX","INBOX",{}};
    if (!has_server(account)) {
        Imap imap(account,access(account,stop),stop);
        const auto count = sync_gmail_folder(store,imap,account,inboxFolder,0,stop,progress,true,newMessages);
        if (!count) store.create_folder(account + "/INBOX");
        return count;
    }
    const auto server = read_server(account);
    if (server.protocol == ReceiveProtocol::pop3) {
        const auto count = sync_pop3(store,server,{},initialReceiveLimit,stop,progress);
        if (newMessages) *newMessages += count;
        return count;
    }
    Imap imap(server,stop);
    if (progress) progress(inboxFolder.name,0,std::nullopt);
    const auto prefix = uid_prefix(server,inboxFolder,select_mailbox(imap,inboxFolder));
    const auto count = sync_uid_messages(store,imap,account,inboxFolder,prefix,prefix,0,stop,progress,newMessages);
    if (!count) store.create_folder(account + "/INBOX");
    return count;
}

void watch_gmail_inbox(const fs::path& database,std::string_view requested,std::stop_token stop,
                      const GmailInboxNotice& notice,const MailSyncProgress& progress) {
    const auto account = lower(requested);
    const auto mutexName = L"Local\\FW3MailGmailInbox-" + wide(sha256(account));
    const std::unique_ptr<void,decltype(&CloseHandle)> owner(CreateMutexW(nullptr,FALSE,mutexName.c_str()),CloseHandle);
    if (!owner) throw std::runtime_error("Gmail 수신 잠금을 만들 수 없습니다.");
    for (;;) {
        if (stop.stop_requested()) return;
        const auto wait = WaitForSingleObject(owner.get(),200);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) break;
        if (wait != WAIT_TIMEOUT) throw std::runtime_error("Gmail 수신 잠금을 얻을 수 없습니다.");
    }
    struct Release { HANDLE mutex; ~Release() { ReleaseMutex(mutex); } } release{owner.get()};
    const auto wait = [&](std::chrono::seconds interval) {
        std::mutex mutex;
        std::unique_lock lock(mutex);
        std::condition_variable_any timeout;
        timeout.wait_for(lock,stop,interval,[] { return false; });
    };
    const Folder inboxFolder{"INBOX","INBOX",{}};
    constexpr auto retryStart = 30s, retryLimit = 900s, throttlePause = 300s, fallbackPoll = 60s;
    std::mt19937 jitter(std::random_device{}());
    auto retry = retryStart;
    while (!stop.stop_requested()) {
        int received = 0;
        try {
            Clock::time_point expires;
            Imap imap(account,access(account,stop,&expires),stop);
            bool idle = imap.supports_idle();
            const auto now = Clock::now();
            const auto renew = std::clamp(expires-5min,now+30s,now+50min);
            do {
                received = 0;
                int count = 0;
                bool created = false;
                {
                    AccountSyncLock lock(account,stop);
                    Store store(database,false,250);
                    count = sync_gmail_folder(store,imap,account,inboxFolder,0,stop,progress,true,&received);
                    const auto folder = account + "/INBOX";
                    if (!count && !store.has_folder(folder)) {
                        store.create_folder(folder);
                        created = true;
                    }
                }
                if (notice && !stop.stop_requested()) notice(received,count || created,{});
                received = 0;
                retry = retryStart;
                if (count >= receiveBatchLimit) continue;
                const auto remaining = std::chrono::duration_cast<std::chrono::seconds>(renew-Clock::now());
                if (remaining <= 0s) break;
                idle = idle && imap.idle_inbox(std::min(1500s,remaining));
                if (!idle) wait(std::min(fallbackPoll,remaining));
            } while (!stop.stop_requested() && Clock::now() < renew);
        } catch (const std::exception& error) {
            if (stop.stop_requested()) return;
            if (notice) notice(received,received>0,error.what());
            const auto issue = connection_issue(error.what());
            if (issue == ConnectionIssue::auth || issue == ConnectionIssue::credentials) retry = retryLimit;
            if (dynamic_cast<const GmailThrottled*>(&error)) retry = std::max(retry,throttlePause);
            const auto stagger = std::uniform_int_distribution<int>(0,static_cast<int>(retry.count()/5))(jitter);
            wait(std::min(retry+std::chrono::seconds(stagger),retryLimit));
            retry = std::min(retry*2,retryLimit);
        }
    }
}

namespace {
void change_remote(Store& store,const Row& row,std::string_view operation,bool value,ImapActionSession& session,
                   std::string_view target = {}) {
    if (session.settings) { change_server(store,row,operation,value,session,target); return; }
    if (row.remoteId.empty() || row.remoteId.find_first_not_of("0123456789") != row.remoteId.npos)
        throw std::runtime_error("Invalid Gmail message ID");
    auto& imap = session.open();
    const auto& folders = session.folders;
    const auto origin = std::ranges::find_if(folders, [&](const Folder& f) { return row.folder == row.account + '/' + f.name; });
    if (origin == folders.end()) throw std::runtime_error("Sync the Gmail folder again");
    const bool inTrash = origin->flags.find("\\trash") != origin->flags.npos;
    if (operation == "restore-inbox" && !inTrash)
        throw std::runtime_error("서버의 휴지통에서 복원할 메일을 선택하세요.");
    if (inTrash && operation == "archive")
        throw std::runtime_error("휴지통 메일은 받은 편지함으로 복원할 수 있습니다.");
    if (inTrash && operation == "trash") return;
    session.select(*origin);
    const auto found = ids(imap.command("UID SEARCH X-GM-MSGID " + row.remoteId));
    if (found.size() != 1) throw std::runtime_error("Message moved on the server. Sync the folder again.");
    const auto uid = found.front();
    if (operation == "unread" || operation == "flag") {
        const bool set = operation == "flag" ? value : !value;
        imap.command("UID STORE " + uid + (set ? " +FLAGS.SILENT (" : " -FLAGS.SILENT (") +
                     (operation == "flag" ? "\\Flagged)" : "\\Seen)"));
        if (operation == "flag") store.flag(row.id,value); else store.mark(row.id,value);
    } else if (operation == "archive" || operation == "trash" || operation == "restore-inbox" || operation == "move") {
        const auto destination = std::ranges::find_if(folders, [&](const Folder& f) {
            if (operation == "move") return target == row.account + '/' + f.name;
            if (operation == "restore-inbox") return lower(f.wire) == "inbox";
            return f.flags.find(operation == "trash" ? "\\trash" : "\\all") != f.flags.npos;
        });
        if (destination == folders.end()) throw std::runtime_error("Gmail destination folder is unavailable");
        if (origin == destination) return;
        if (operation == "archive")
            imap.command("UID STORE " + uid + " -X-GM-LABELS.SILENT (\\Inbox)");
        else imap.command("UID MOVE " + uid + ' ' + imap_quote(destination->wire));
        store.relocate_remote(row.id,row.account + '/' + (operation == "archive" ? "INBOX" : origin->name),
                              row.account + '/' + destination->name, operation == "trash");
    } else throw std::runtime_error("Unknown message operation");
}
}

void change_mail(Store& store,Id id,std::string_view operation,bool value,std::stop_token stop,std::string_view folder) {
    cancelled(stop);
    if (store.is_read_only()) throw std::runtime_error("읽기 전용 사서함은 변경할 수 없습니다.");
    const auto row = store.row(id,folder);
    if (!row.local_mail_state()) {
        ImapActionSession session(row.account,stop);
        const auto current = store.row(id,row.folder);
        if (current.account != session.account) throw std::runtime_error("서버 메일의 계정이 변경되었습니다.");
        change_remote(store,current,operation,value,session);
    } else if (operation == "unread") store.mark(id,value);
    else if (operation == "flag") store.flag(id,value);
    else if (operation == "archive") store.move(id,archive,folder);
    else if (operation == "trash") store.move(id,trash,folder);
    else if (operation == "restore-inbox") throw std::runtime_error("서버의 휴지통에서 복원할 메일을 선택하세요.");
    else throw std::runtime_error("Unknown message operation");
}

MailBatchResult change_mail_batch(Store& store,std::span<const Id> ids,MailChange change,
                                 std::string_view folder,bool wholeMailbox,std::optional<Id> expectedRevision,
                                 std::stop_token stop,const std::function<void(size_t,size_t)>& progress,
                                 std::string_view destination,bool captureUndo) {
    if (ids.empty()) return {};
    if (change == MailChange::move) {
        if (wholeMailbox || !is_mailbox_folder(folder) || !is_mailbox_folder(destination))
            throw std::invalid_argument("Select a source and destination in the local mailbox");
        if (folder == trash) throw std::invalid_argument("Use restore to move messages out of Trash");
        if (folder == destination) return {};
    }
    const bool movingRemote = change == MailChange::moveRemote;
    if (movingRemote && (wholeMailbox || folder == destination || folder.find('/') == folder.npos ||
        destination.find('/') == destination.npos ||
        folder.substr(0,folder.find('/')) != destination.substr(0,destination.find('/'))))
        throw std::invalid_argument("같은 서버 계정의 대상 폴더를 선택하세요.");
    const bool marking = change == MailChange::read || change == MailChange::unread;
    const bool unread = change == MailChange::unread;
    const bool restoreInbox = change == MailChange::restoreInbox;
    const auto operation = movingRemote ? "move" : marking ? "unread" : restoreInbox ? "restore-inbox" :
        change == MailChange::archive ? "archive" : "trash";
    const auto target = change == MailChange::archive ? archive : trash;
    const auto skip = [&](const Row& row) {
        return marking ? row.unread == unread : !restoreInbox && (row.folder == target || row.folder == trash);
    };
    MailBatchResult result;
    struct ServerTarget { Id id; std::string folder, account; };
    std::vector<ServerTarget> remote;
    store.begin();
    try {
        if (expectedRevision && *expectedRevision != store.view_revision())
            throw std::runtime_error("메일 목록이 바뀌었습니다. 목록을 새로 고친 뒤 다시 선택하세요.");
        for (const auto id : ids) {
            cancelled(stop);
            if (change == MailChange::move) {
                store.move_between_folders(id,folder,destination);
                ++result.changed;
                continue;
            }
            if (change == MailChange::restore) {
                store.restore(id,destination);
                ++result.changed;
                continue;
            }
            const auto row = store.row(id,folder,wholeMailbox);
            if (movingRemote && row.local_mail_state()) throw std::runtime_error("IMAP 메일만 서버 폴더로 이동할 수 있습니다.");
            if (skip(row)) continue;
            if (!row.local_mail_state()) remote.push_back({id,row.folder,row.account});
            else {
                if (restoreInbox) throw std::runtime_error("서버의 휴지통에서 복원할 메일을 선택하세요.");
                if (marking) store.mark(id,unread);
                else store.move(id,target,row.folder);
                if (change == MailChange::trash && (captureUndo || expectedRevision)) result.localTrash.push_back(id);
                ++result.changed;
            }
        }
        if (remote.empty() && !result.localTrash.empty()) result.trashRevision = store.view_revision();
        cancelled(stop);
        store.commit();
    } catch (...) {
        store.rollback();
        if (stop.stop_requested()) return {0,true};
        throw;
    }
    std::ranges::sort(remote,[](const auto& a,const auto& b) {
        return std::tie(a.account,a.folder) < std::tie(b.account,b.folder);
    });
    if (progress && !remote.empty()) progress(0,remote.size());
    size_t complete = 0;
    std::optional<ImapActionSession> session;
    for (const auto& [id,origin,account] : remote) {
        if (stop.stop_requested()) { result.cancelled = true; break; }
        try {
            if (!session || session->account != account) session.emplace(account,stop);
            const auto row = store.row(id,origin);
            if (row.account != account) throw std::runtime_error("서버 메일의 계정이 변경되었습니다.");
            if (!skip(row)) {
                change_remote(store,row,operation,unread,*session,destination);
                ++result.changed;
            }
        } catch (const std::exception& error) {
            result.cancelled = stop.stop_requested();
            if (!result.cancelled) result.error = error.what();
            break;
        }
        if (progress) progress(++complete,remote.size());
    }
    return result;
}

MailBatchResult move_to_mailbox(Store& source,Store& target,std::span<const Id> ids,std::string_view folder,
                               std::string_view destination,bool wholeMailbox,std::optional<Id> revision,
                               std::stop_token stop,const std::function<void(size_t,size_t)>& progress) {
    if (source.is_read_only() || target.is_read_only())
        throw std::runtime_error("읽기 전용 사서함은 변경할 수 없습니다.");
    if (!revision) {
        if (!source.try_enable_view_revision())
            throw std::runtime_error("사서함의 변경 상태를 확인할 수 없습니다. 잠시 후 다시 시도하세요.");
        revision = source.view_revision();
    }
    for (const auto id : ids) {
        cancelled(stop);
        const auto row = source.row(id,folder,wholeMailbox);
        if (row.folder == trash || (row.folder == drafts && source.pending_send(id)))
            throw std::runtime_error("휴지통에 있거나 발송 처리 중인 메일은 이동할 수 없습니다.");
    }
    target.copy_from_mailbox(source,ids,destination,revision,stop,progress,true);
    try {
        return change_mail_batch(source,ids,MailChange::trash,folder,wholeMailbox,revision,stop);
    } catch (const std::exception& error) {
        return {0,stop.stop_requested(),error.what()};
    }
}

Id mark_mail_folder_read(Store& store,std::string_view path,std::stop_token stop) {
    if (store.is_read_only()) throw std::runtime_error("읽기 전용 사서함은 변경할 수 없습니다.");
    if (!store.has_folder(path)) throw std::runtime_error("메일 폴더를 찾을 수 없습니다.");
    cancelled(stop);
    const auto slash = path.find('/');
    const auto root = path.substr(0,slash);
    if (root.find('@') == root.npos) return store.mark_folder_read(path,{},{},stop);
    if (slash == path.npos || slash + 1 == path.size())
        throw std::runtime_error("계정에서 메일 폴더를 선택하세요.");
    const std::string account(root);
    const AccountSyncLock accountLock(account,stop);
    const auto name = path.substr(slash+1);
    if (has_server(account)) {
        const auto settings = read_server(account);
        if (settings.protocol == ReceiveProtocol::pop3) return store.mark_folder_read(path,account,{},stop);
        Imap imap(settings,stop);
        const auto folders = imap_folders(imap);
        const auto& folder = select_folder(folders,name);
        const auto validity = mark_imap_folder_read(imap,folder);
        return store.mark_folder_read(path,account,uid_prefix(settings,folder,validity));
    }
    Imap imap(account,access(account,stop),stop);
    const auto folders = imap_folders(imap);
    mark_imap_folder_read(imap,gmail_folder(folders,name));
    return store.mark_folder_read(path,account);
}

namespace {
struct MailUpload {
    std::string_view beforeBcc, afterBcc;

    bool empty() const noexcept { return beforeBcc.empty() && afterBcc.empty(); }

    static size_t read(char* data,size_t size,size_t count,void* user) {
        auto& upload = *static_cast<MailUpload*>(user);
        size_t written{};
        for (auto* chunk : {&upload.beforeBcc,&upload.afterBcc}) {
            const auto bytes = std::min(size*count-written,chunk->size());
            if (!bytes) continue;
            memcpy(data+written,chunk->data(),bytes);
            chunk->remove_prefix(bytes);
            written += bytes;
        }
        return written;
    }
};

class MailSendLock {
public:
    MailSendLock(const Store& store,Id id) : mutex_(CreateMutexW(nullptr,FALSE,store.send_mutex_name(id).c_str()),CloseHandle) {
        if (!mutex_) throw std::runtime_error("메일 발송 잠금을 초기화할 수 없습니다.");
        const auto wait = WaitForSingleObject(mutex_.get(),0);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
            throw std::runtime_error("다른 창에서 이 초안의 발송을 처리하고 있습니다.");
    }
    ~MailSendLock() { ReleaseMutex(mutex_.get()); }
private:
    std::unique_ptr<void,decltype(&CloseHandle)> mutex_;
};
}

void resolve_send(Store& store,Id draft,bool confirmedSent,std::string_view attemptToken) {
    const MailSendLock lock(store,draft);
    if (store.has_accepted_send(draft)) {
        if (!confirmedSent) throw std::runtime_error("이미 서버 접수가 확인된 메일입니다.");
    } else {
        const auto attempt = store.pending_send(draft);
        if (!attempt) throw std::runtime_error("확인할 발송 시도가 없습니다.");
        if (attempt->token != attemptToken) throw std::runtime_error("발송 기록이 변경되었습니다. 내용을 다시 확인하세요.");
        if (!confirmedSent) {
            store.release_send(draft);
            return;
        }
        if (attempt->messageId.empty())
            throw std::runtime_error("이전 발송 기록에 메시지 ID가 없습니다. 서버에서 원본 메일을 가져오세요.");
        Message receipt;
        receipt.from = attempt->sender;
        receipt.date = attempt->date;
        receipt.messageId = attempt->messageId;
        store.remember_accepted_send(draft,receipt);
    }
    if (!store.recover_accepted_send(draft) && store.row(draft).folder != sent)
        throw std::runtime_error("보낸 편지함에서 메일을 복구하지 못했습니다.");
}

SendVerification verify_send(Store& store,Id draft,std::stop_token stop) {
    if (store.has_accepted_send(draft)) {
        resolve_send(store,draft,true,{});
        return SendVerification::recovered;
    }
    const auto attempt = store.pending_send(draft);
    if (!attempt) throw std::runtime_error("확인할 발송 시도가 없습니다.");
    if (attempt->sender.empty() || attempt->messageId.empty()) return SendVerification::unavailable;
    const auto account = lower(attempt->sender);
    std::optional<Imap> imap;
    if (has_server(account)) {
        const auto settings = read_server(account);
        if (settings.protocol != ReceiveProtocol::imap) return SendVerification::unavailable;
        imap.emplace(settings,stop);
    } else {
        const auto connected = gmail_accounts();
        if (std::ranges::find(connected,account) == connected.end()) return SendVerification::unavailable;
        imap.emplace(account,access(account,stop),stop);
    }
    const auto folders = imap_folders(*imap);
    const auto designated = [](const Folder& folder) {
        return (" " + folder.flags + ' ').find(" \\sent ") != std::string::npos;
    };
    const bool hasDesignated = std::ranges::any_of(folders,designated);
    const auto verifyFolder = [&](const Folder& folder) {
        cancelled(stop);
        imap->command("EXAMINE " + imap_quote(folder.wire));
        const auto matches = ids(imap->command("UID SEARCH HEADER Message-ID " + imap_quote(attempt->messageId)),true);
        // SEARCH HEADER is a substring search. Check the actual ID and sender before closing a draft.
        std::string uids;
        for (size_t i = 0; i < std::min<size_t>(matches.size(),16); ++i) {
            if (i) uids += ',';
            uids += matches[i];
        }
        if (uids.empty()) return false;
        const auto headers = imap->command("UID FETCH " + uids + " (UID BODY.PEEK[HEADER.FIELDS (MESSAGE-ID FROM)]<0.8192>)");
        for (const auto& response : headers) {
            if (response.literal.empty()) continue;
            const auto message = parse(response.literal,false);
            const auto senders = recipients(message.from);
            if (message.messageId != attempt->messageId || senders.size() != 1 || lower(senders.front()) != account)
                continue;
            cancelled(stop);
            resolve_send(store,draft,true,attempt->token);
            return true;
        }
        return false;
    };
    size_t checked = 0;
    for (const auto& folder : folders) {
        const auto slash = folder.name.rfind('/');
        const auto leaf = lower(std::string_view(folder.name).substr(slash == folder.name.npos ? 0 : slash + 1));
        if (hasDesignated ? !designated(folder) :
            leaf != "sent" && leaf != "sent mail" && leaf != "sent items" && leaf != "sent messages" &&
            leaf != "보낸 편지함" && leaf != "보낸편지함" && leaf != "보낸메일함") continue;
        if (checked == 4) break;
        ++checked;
        if (verifyFolder(folder)) return SendVerification::recovered;
    }
    const auto inboxFolder = std::ranges::find_if(folders,[](const Folder& folder) { return lower(folder.wire) == "inbox"; });
    if (inboxFolder != folders.end()) {
        const auto draftAddresses = parse_mail_addresses(store.raw(draft));
        for (const auto* field : {&draftAddresses.to,&draftAddresses.cc,&draftAddresses.bcc}) {
            if (std::ranges::none_of(recipients(*field),[&](const auto& address) { return lower(address) == account; })) continue;
            ++checked;
            if (verifyFolder(*inboxFolder)) return SendVerification::recovered;
            break;
        }
    }
    return checked ? SendVerification::notFound : SendVerification::unavailable;
}

ConnectionCheck check_mail_connection(std::string_view requested,std::stop_token stop) {
    const auto started = Clock::now();
    const auto account = lower(requested);
    ConnectionCheck check;
    check.google = fs::is_regular_file(account_path(account));
    check.naver = !check.google && account.ends_with("@naver.com");
    try {
        if (check.google) {
            (void)gmail_check_connection(account,stop);
        } else {
            const auto server = read_server(account);
            const auto host = lower(server.incomingHost);
            check.naver = host == "imap.naver.com" || host == "pop.naver.com";
            if (server.protocol == ReceiveProtocol::imap) {
                Imap imap(server,stop);
                (void)imap.command("EXAMINE INBOX");
            } else {
                Pop3 pop(server,stop);
                pop.check_inbox();
            }
        }
        check.incoming = ConnectionIssue::none;
        cancelled(stop);
        smtp_check(account,stop);
        check.outgoing = ConnectionIssue::none;
    } catch (const std::exception& error) {
        cancelled(stop);
        // Do not repeat a rejected login against SMTP or expose raw server replies.
        auto& failed = check.incoming == ConnectionIssue::none ? check.outgoing : check.incoming;
        failed = connection_issue(error.what());
        if (failed == ConnectionIssue::none) failed = ConnectionIssue::server;
    }
    check.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-started).count();
    return check;
}

void smtp_check(std::string_view requested,std::stop_token stop) {
    auto smtp = smtp_connection(sending_account(requested),stop);
    curl_easy_setopt(smtp.get(),CURLOPT_CONNECT_ONLY,1L);
    perform(smtp.get(),stop);
}

void send_mail(Store& store, std::string_view requested, Id draft, std::stop_token stop,
                std::string_view expectedRevision) {
    if (store.is_read_only()) throw std::runtime_error("읽기 전용 사서함에서는 초안을 보낼 수 없습니다.");
    const MailSendLock lock(store,draft);
    if (store.has_accepted_send(draft)) {
        if (store.recover_accepted_send(draft) || store.row(draft).folder == sent) return;
    }
    const auto target = store.row(draft);
    if (!target.account.empty() || target.folder != drafts) throw std::runtime_error("Send requires a local draft");
    if (store.pending_send(draft))
        throw std::runtime_error("발송이 진행 중이거나 결과를 확인하지 못했습니다. 서버의 보낸 편지함을 확인하세요.");
    std::string sentCopy;
    bool claimed = false;
    bool deliveryUnknown = false;
    bool accepted = false;
    try {
        const auto sourceDataVersion = store.data_version();
        auto original = store.raw(draft);
        if (!expectedRevision.empty() && sha256(original) != expectedRevision)
            throw std::runtime_error("The draft changed after confirmation. Review it before sending.");
        auto msg = parse(original);
        std::vector<std::string> addresses;
        for (const auto* field : {&msg.to, &msg.cc, &msg.bcc}) {
            for (auto& address : recipients(*field)) {
                if (std::ranges::none_of(addresses, [&](const auto& x) { return lower(x) == lower(address); }))
                    addresses.push_back(std::move(address));
            }
        }
        if (addresses.empty()) throw std::runtime_error("Enter at least one recipient");
        const auto account = sending_account(requested);
        auto curl = smtp_connection(account,stop);
        msg.from = account;
        msg.date = now_date();
        // Imported or duplicated drafts can carry a Message-ID already present in Sent.
        // Use this attempt's ID for both the SMTP payload and delivery recovery.
        msg.messageId = "<" + random_hex(16) + "@fw3mail.local>";
        BccHeaderRange bcc;
        sentCopy = compose(msg,true,&bcc);
        const std::string_view message(sentCopy);
        MailUpload input{message.substr(0,bcc.offset),message.substr(bcc.offset+bcc.bytes)};
        curl_slist* list{};
        for (const auto& address : addresses) {
            auto* extended = curl_slist_append(list, ("<" + address + '>').c_str());
            if (!extended) { curl_slist_free_all(list); throw std::bad_alloc(); }
            list = extended;
        }
        const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> envelope(list, curl_slist_free_all);
        curl_easy_setopt(curl.get(), CURLOPT_MAIL_FROM, ("<" + account + '>').c_str());
        curl_easy_setopt(curl.get(), CURLOPT_MAIL_RCPT, envelope.get());
        curl_easy_setopt(curl.get(), CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(message.size()-bcc.bytes));
        curl_easy_setopt(curl.get(), CURLOPT_READDATA, &input);
        curl_easy_setopt(curl.get(), CURLOPT_READFUNCTION, &MailUpload::read);
        cancelled(stop);
        store.claim_send(draft,msg,original,sourceDataVersion);
        claimed = true;
        // The draft MIME and decoded body are no longer needed after claiming the send.
        std::string{}.swap(original);
        Message receipt;
        receipt.from = std::move(msg.from);
        receipt.date = std::move(msg.date);
        receipt.messageId = std::move(msg.messageId);
        msg = {};
        cancelled(stop);
        const auto result = curl_easy_perform(curl.get());
        if (result != CURLE_OK) {
            long response{};
            curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &response);
            const bool rejected = response >= 400 && response < 600;
            if (input.empty() && response == 552) {
                // Preserve the exact attempt when the rejection arrives after the full upload.
                // The sender's server copy can confirm an otherwise conflicting delivery result.
                deliveryUnknown = true;
                try {
                    if (!stop.stop_requested() && verify_send(store,draft,stop) == SendVerification::recovered) return;
                } catch (const std::exception&) {
                    // Keep the attempt locked for a later verification when IMAP is unavailable.
                }
                throw std::runtime_error("SMTP 552 · 서버가 거절 응답을 보냈지만 발송 여부를 확인하지 못했습니다. 다시 보내기 전에 서버에서 확인하세요.");
            }
            deliveryUnknown = input.empty() && !rejected;
            if (deliveryUnknown) throw std::runtime_error("발송 결과를 확인할 수 없습니다. 다시 보내기 전에 서버의 보낸 편지함을 확인하세요.");
            cancelled(stop);
            if (rejected) {
                const auto reason = result == CURLE_LOGIN_DENIED ? "메일 서버가 발신 계정 인증을 거절했습니다." :
                    response < 500 ? "메일 서버가 발송을 일시적으로 거절했습니다." : "메일 서버가 발송을 거절했습니다.";
                throw std::runtime_error("SMTP " + std::to_string(response) + " · " + reason);
            }
            throw std::runtime_error(curl_easy_strerror(result));
        }
        accepted = true;
        store.remember_accepted_send(draft,receipt);
    } catch (...) {
        if (accepted)
            throw std::runtime_error("서버가 메일을 받았지만 발송 확인 정보를 저장하지 못했습니다. 서버의 보낸 편지함을 확인하세요.");
        if (claimed && !deliveryUnknown) store.release_send(draft);
        throw;
    }
    try {
        store.finish_send(draft, sentCopy);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("서버가 메일을 받았습니다. 메일 목록에서 초안 보내기를 다시 실행하면 보낸 편지함만 복구합니다. ") + error.what());
    }
}
}
