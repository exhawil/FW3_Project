#include "gmail.hpp"
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <wincrypt.h>
#include "Fw3Data.hpp"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>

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
    auto parsed = json::parse(answer, nullptr, false);
    if (http < 200 || http >= 300 || !parsed.is_object()) {
        auto error = "Google request failed (HTTP " + std::to_string(http) + ")";
        if (parsed.is_object() && parsed.contains("error") && parsed["error"].is_string())
            error += ": " + parsed["error"].get<std::string>();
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
std::string access(std::string_view address, std::stop_token stop) {
    const auto secrets = json::parse(protect(read_file(account_path(address), 65536), false));
    return request(oauthHost, stop, fields({{"grant_type", "refresh_token"}, {"client_id", secrets.at("id").get_ref<const std::string&>()},
        {"client_secret", secrets.at("secret").get_ref<const std::string&>()},
        {"refresh_token", secrets.at("refresh").get_ref<const std::string&>()}})).at("access_token").get<std::string>();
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
void ready(SOCKET socket, bool write, Clock::time_point deadline, std::stop_token stop) {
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
    throw std::runtime_error("Network operation timed out");
}
std::string browser_code(const std::string& id, const std::string& verifier, std::string& redirect, std::stop_token stop) {
    initialize_network();
    Socket server(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    BOOL exclusive = TRUE;
    setsockopt(server.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
    sockaddr_in loopback{};
    loopback.sin_family = AF_INET;
    loopback.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(loopback);
    if (bind(server.get(), reinterpret_cast<sockaddr*>(&loopback), length) ||
        getsockname(server.get(), reinterpret_cast<sockaddr*>(&loopback), &length) || listen(server.get(), 4))
        throw std::runtime_error("Could not listen for Google sign-in");
    redirect = "http://127.0.0.1:" + std::to_string(ntohs(loopback.sin_port)) + "/oauth";
    const auto state = random_hex(32);
    const auto url = "https://accounts.google.com/o/oauth2/v2/auth?" +
        fields({{"client_id", id}, {"redirect_uri", redirect}, {"response_type", "code"}, {"access_type", "offline"},
               {"prompt", "consent select_account"}, {"scope", scope + " openid email"}, {"state", state},
               {"code_challenge_method", "S256"}, {"code_challenge", base64url(from_hex(sha256(verifier)))}});
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        throw std::runtime_error("Could not open the browser for Google sign-in");
    const auto deadline = Clock::now() + 3min;
    while (Clock::now() < deadline) {
        ready(server.get(), false, deadline, stop);
        Socket client(accept(server.get(), nullptr, nullptr));
        const DWORD ioTimeout = 1500;
        setsockopt(client.get(), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ioTimeout), sizeof(ioTimeout));
        setsockopt(client.get(), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ioTimeout), sizeof(ioTimeout));
        std::string requestLine;
        char buffer[2048];
        while (requestLine.size() < 8192 && requestLine.find('\n') == requestLine.npos) {
            const auto count = recv(client.get(), buffer, sizeof(buffer), 0);
            if (count <= 0) break;
            requestLine.append(buffer, count);
        }
        std::map<std::string, std::string> values;
        if (requestLine.starts_with("GET /oauth?")) {
            auto query = std::string_view(requestLine).substr(11);
            query = query.substr(0, query.find(' '));
            while (!query.empty()) {
                const auto amp = query.find('&');
                const auto pair = query.substr(0, amp);
                const auto equal = pair.find('=');
                if (equal != pair.npos) values.emplace(unpercent(pair.substr(0, equal)), unpercent(pair.substr(equal + 1)));
                if (amp == query.npos) break;
                query.remove_prefix(amp + 1);
            }
        }
        const bool valid = values["state"] == state;
        const auto content = valid ? "You can close this tab and return to FW3 MailClient." : "Invalid authorization request.";
        const auto response = std::string(valid ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n") +
            "Content-Type: text/plain; charset=UTF-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: " +
            std::to_string(strlen(content)) + "\r\n\r\n" + content;
        send(client.get(), response.data(), static_cast<int>(response.size()), 0);
        if (!valid) continue;
        if (values["code"].empty()) throw std::runtime_error("Google sign-in was declined");
        return values["code"];
    }
    throw std::runtime_error("Google sign-in timed out");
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
            if (Clock::now() >= deadline_) throw std::runtime_error("Mail operation timed out");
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
        if (!line().starts_with("* OK")) throw std::runtime_error("Invalid Gmail IMAP greeting");
        const auto auth = base64("user=" + std::string(account) + '\x01' + "auth=Bearer " + std::string(token) + "\x01\x01");
        command("AUTHENTICATE XOAUTH2 " + auth, true);
    }
    Imap(const ServerAccount& account, std::stop_token stop) : MailStream(incoming_url(account),stop,&account) {}
    std::vector<ImapResponse> command(std::string_view request, bool authentication = false) {
        set_deadline(90s);
        const auto tag = "FW" + std::to_string(++counter_);
        send_bytes(tag + ' ' + std::string(request) + "\r\n");
        std::vector<ImapResponse> responses;
        while (true) {
            auto text = line();
            if (text.starts_with(tag + ' ')) {
                if (!text.starts_with(tag + " OK"))
                    throw std::runtime_error(authentication ? "Gmail IMAP authentication failed" : "The server rejected the IMAP operation: " + text);
                return responses;
            }
            if (text.starts_with("* BYE")) throw std::runtime_error("The server closed the IMAP connection");
            if (text.starts_with('+') && authentication) { send_bytes("\r\n"); continue; }
            if (text.ends_with('}')) {
                const auto start = text.rfind('{');
                if (start == text.npos) throw std::runtime_error("Invalid IMAP literal");
                auto size = std::string_view(text).substr(start + 1, text.size() - start - 2);
                if (size.ends_with('+')) size.remove_suffix(1);
                size_t count{};
                const auto value = std::from_chars(size.data(), size.data() + size.size(), count);
                if (value.ec != std::errc{} || value.ptr != size.data() + size.size() || count > maxMessageBytes)
                    throw std::runtime_error("Invalid or oversized IMAP literal");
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
std::vector<std::string> ids(const std::vector<ImapResponse>& responses) {
    std::vector<std::string> out;
    for (const auto& response : responses) {
        if (response.line != "* SEARCH" && !response.line.starts_with("* SEARCH ")) continue;
        auto line = std::string_view(response.line).substr(8);
        while (!line.empty()) {
            auto id = imap_atom(line);
            if (!id.empty() && id.find_first_not_of("0123456789") == id.npos) out.push_back(std::move(id));
        }
    }
    return out;
}
std::string number_after(std::string_view text, std::string_view key) {
    const auto start = text.find(key);
    if (start == text.npos) return {};
    const auto value = text.substr(start + key.size());
    return std::string(value.substr(0, value.find_first_not_of("0123456789")));
}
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
OAuthClient configured_client() {
    DWORD bytes{};
    if (fw3::data::read(L"FW3 MailClient", oauthClientSetting, nullptr, bytes) && bytes && bytes <= credentialLimit) {
        std::string encrypted(bytes, '\0');
        if (fw3::data::read(L"FW3 MailClient", oauthClientSetting, encrypted.data(), bytes))
            return parse_client(protect(std::string_view(encrypted).substr(0, bytes), false), false);
    }
    const auto accounts = gmail_accounts();
    if (accounts.empty()) throw std::runtime_error("먼저 Google 데스크톱 OAuth 인증 정보를 가져오세요.");
    const auto sender = mail_default_sender();
    const auto& google = std::ranges::find(accounts, sender) != accounts.end() ? sender : accounts.front();
    return parse_client(protect(read_file(account_path(google), credentialLimit), false), false);
}
}

bool gmail_has_login_client() {
    DWORD bytes{};
    return (fw3::data::read(L"FW3 MailClient", oauthClientSetting, nullptr, bytes) && bytes && bytes <= credentialLimit) ||
        !gmail_accounts().empty();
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
}

std::vector<std::string> mail_accounts() {
    auto accounts = gmail_accounts();
    const auto folder = data_directory() / L"ServerAccounts";
    if (fs::is_directory(folder)) {
        for (const auto& entry : fs::directory_iterator(folder)) {
            if (entry.is_regular_file() && entry.path().extension() == L".bin")
                accounts.push_back(utf8(entry.path().stem().wstring()));
        }
    }
    std::ranges::sort(accounts);
    accounts.erase(std::unique(accounts.begin(), accounts.end()), accounts.end());
    return accounts;
}

void save_server_account(const ServerAccount& account, std::stop_token stop) {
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
    if (mail_default_sender().empty()) mail_set_default_sender(email);
}

void gmail_save_login_client(const fs::path& credentials) {
    auto client = parse_client(read_file(credentials, credentialLimit), true);
    const auto encrypted = protect(json{{"id", client.id}, {"secret", client.secret}}.dump(), true);
    if (encrypted.size() > credentialLimit || !fw3::data::write(L"FW3 MailClient", oauthClientSetting,
            encrypted.data(), static_cast<DWORD>(encrypted.size())))
        throw std::runtime_error("Google OAuth 인증 정보를 저장할 수 없습니다.");
}

std::string gmail_login(const fs::path& credentials, std::stop_token stop) {
    const auto [id, secret] = credentials.empty() ? configured_client()
        : parse_client(read_file(credentials, credentialLimit), true);
    const auto verifier = random_hex(32);
    std::string redirect;
    const auto code = browser_code(id, verifier, redirect, stop);
    const auto tokens = request(oauthHost, stop, fields({{"grant_type", "authorization_code"}, {"client_id", id},
        {"client_secret", secret}, {"code", code}, {"redirect_uri", redirect}, {"code_verifier", verifier}}));
    const auto token = tokens.at("access_token").get<std::string>();
    const auto profile = request("https://openidconnect.googleapis.com/v1/userinfo", stop, {}, token);
    if (!profile.value("email_verified", false)) throw std::runtime_error("Google email address is unverified");
    const auto address = lower(profile.at("email").get<std::string>());
    if (has_server(address)) throw std::runtime_error("이 주소는 서버 계정으로 이미 연결되어 있습니다.");
    const auto refresh = tokens.at("refresh_token").get<std::string>();
    Imap test(address, token, stop);
    const auto path = account_path(address);
    fs::create_directories(path.parent_path());
    write_file(path, protect(json{{"id", id}, {"secret", secret}, {"refresh", refresh}}.dump(), true), true);
    if (mail_default_sender().empty()) mail_set_default_sender(address);
    return address;
}
int gmail_sync(Store& store, std::string_view requested, std::string_view selected, int limit, std::stop_token stop) {
    if (limit < 0 || limit > 10000) throw std::runtime_error("Gmail sync limit must be 1–10000 or all");
    const auto account = choose_account(requested);
    Imap imap(account, access(account, stop), stop);
    const auto folders = imap_folders(imap);
    for (const auto& f : folders) store.create_folder(account + '/' + f.name);
    const auto target = std::ranges::find_if(folders, [&](const Folder& f) {
        return selected.empty() ? lower(f.wire) == "inbox" : selected == f.name || selected == f.wire;
    });
    if (target == folders.end()) throw std::runtime_error("Gmail folder does not exist");
    const auto local = account + '/' + target->name;
    imap.command("EXAMINE " + imap_quote(target->wire));
    auto uids = ids(imap.command("UID SEARCH ALL"));
    std::ranges::sort(uids, [](const auto& a, const auto& b) {
        return a.size() == b.size() ? a < b : a.size() < b.size();
    });
    const bool complete = !limit || uids.size() <= static_cast<size_t>(limit);
    if (!complete) uids.erase(uids.begin(), uids.end() - limit);
    std::vector<RemoteRow> snapshot;
    for (size_t start = 0; start < uids.size(); start += 100) {
        std::string set;
        for (size_t i = start; i < std::min(start + 100, uids.size()); ++i) {
            if (!set.empty()) set += ',';
            set += uids[i];
        }
        for (const auto& response : imap.command("UID FETCH " + set + " (UID X-GM-MSGID FLAGS)")) {
            const auto id = number_after(response.line, "X-GM-MSGID "), uid = number_after(response.line, "UID ");
            if (id.empty() || uid.empty()) continue;
            const auto flagStart = response.line.find("FLAGS (");
            if (flagStart == response.line.npos) continue;
            const auto flags = lower(std::string_view(response.line).substr(flagStart + 7,
                response.line.find(')', flagStart + 7) - flagStart - 7));
            RemoteRow item{id, {}, flags.find("\\seen") == flags.npos, flags.find("\\flagged") != flags.npos};
            if (!store.has_remote(account, id)) {
                for (auto& body : imap.command("UID FETCH " + uid + " (UID BODY.PEEK[])")) {
                    if (number_after(body.line, "UID ") == uid && !body.literal.empty()) {
                        item.raw = std::move(body.literal);
                        break;
                    }
                }
                if (item.raw.empty()) continue;
                std::vector<RemoteRow> one;
                one.push_back(std::move(item));
                store.sync(account, local, one, false);
                item = {id, {}, flags.find("\\seen") == flags.npos, flags.find("\\flagged") != flags.npos};
            }
            snapshot.push_back(std::move(item));
        }
    }
    store.sync(account, local, snapshot, complete);
    return static_cast<int>(snapshot.size());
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
    for (const auto& reply : imap.command(std::string(write ? "SELECT " : "EXAMINE ") + imap_quote(folder.wire)))
        if (auto validity = number_after(reply.line,"UIDVALIDITY "); !validity.empty()) return validity;
    throw std::runtime_error("IMAP UIDVALIDITY를 확인할 수 없습니다.");
}
std::string account_key(const ServerAccount& account) {
    return sha256(incoming_url(account) + '\n' + account.username);
}
std::string uid_prefix(const ServerAccount& account, const Folder& folder, const std::string& validity) {
    return "imap:" + sha256(account_key(account) + '\n' + folder.wire) + ':' + validity + ':';
}
bool uid_before(std::string_view a, std::string_view b) { return a.size() == b.size() ? a < b : a.size() < b.size(); }

int sync_imap(Store& store, const ServerAccount& account, std::string_view selected, int limit, std::stop_token stop) {
    Imap imap(account,stop);
    const auto folders = imap_folders(imap);
    for (const auto& folder : folders) store.create_folder(account.address + '/' + folder.name);
    const auto& folder = select_folder(folders,selected);
    const auto local = account.address + '/' + folder.name;
    const auto prefix = uid_prefix(account,folder,select_mailbox(imap,folder));
    auto uids = ids(imap.command("UID SEARCH ALL"));
    std::ranges::sort(uids,uid_before);
    const bool complete = !limit || uids.size() <= static_cast<size_t>(limit);
    if (!complete) uids.erase(uids.begin(),uids.end()-limit);
    std::vector<RemoteRow> snapshot;
    for (size_t start = 0; start < uids.size(); start += 100) {
        std::string set;
        for (size_t i = start; i < std::min(start+100,uids.size()); ++i) {
            if (!set.empty()) set += ',';
            set += uids[i];
        }
        for (const auto& response : imap.command("UID FETCH " + set + " (UID FLAGS)")) {
            const auto uid = number_after(response.line,"UID ");
            const auto flagStart = response.line.find("FLAGS (");
            if (uid.empty() || flagStart == response.line.npos) continue;
            const auto flags = lower(std::string_view(response.line).substr(flagStart+7,
                response.line.find(')',flagStart+7)-flagStart-7));
            if (flags.find("\\deleted") != flags.npos) continue;
            RemoteRow item{prefix+uid,{},flags.find("\\seen") == flags.npos,flags.find("\\flagged") != flags.npos};
            if (!store.has_remote(account.address,item.id)) {
                for (auto& body : imap.command("UID FETCH " + uid + " (UID BODY.PEEK[])")) {
                    if (number_after(body.line,"UID ") == uid && !body.literal.empty()) {
                        item.raw=std::move(body.literal);
                        break;
                    }
                }
                if (item.raw.empty()) continue;
                std::vector<RemoteRow> downloaded;
                downloaded.push_back(std::move(item));
                store.sync(account.address,local,downloaded,false);
                item = {std::move(downloaded.front().id),{},downloaded.front().unread,downloaded.front().flagged};
            }
            snapshot.push_back(std::move(item));
        }
    }
    store.sync(account.address,local,snapshot,complete);
    if (!complete) store.prune_remote_folder(account.address,local,prefix);
    return static_cast<int>(snapshot.size());
}

int sync_pop3(Store& store, const ServerAccount& account, std::string_view folder, int limit, std::stop_token stop) {
    if (!folder.empty() && lower(folder) != "inbox")
        throw std::runtime_error("POP3는 받은 편지함만 가져올 수 있습니다.");
    Pop3 pop(account,stop);
    const auto listing = pop.command("UIDL");
    std::vector<std::pair<std::string,std::string>> messages;
    std::string_view lines(listing);
    const auto prefix = "pop3:" + account_key(account) + ':';
    while (!lines.empty()) {
        const auto end = lines.find("\r\n");
        if (end == lines.npos) break;
        auto entry = lines.substr(0,end);
        lines.remove_prefix(end+2);
        const auto message = imap_atom(entry);
        const auto uid = imap_atom(entry);
        if (message.empty() || message.find_first_not_of("0123456789") != message.npos || uid.empty()) continue;
        messages.emplace_back(message,prefix+sha256(uid));
    }
    std::ranges::sort(messages,[](const auto& lhs,const auto& rhs){ return uid_before(rhs.first,lhs.first); });
    const auto local = account.address + "/INBOX";
    store.create_folder(local);
    int count = 0;
    for (const auto& [number,id] : messages) {
        if (limit && count >= limit) break;
        if (store.has_remote(account.address,id)) continue;
        std::vector<RemoteRow> downloaded;
        downloaded.push_back({id,pop.command("RETR "+number),true,false});
        store.sync(account.address,local,downloaded,false);
        ++count;
    }
    return count;
}

void change_server(Store& store, const Row& row, std::string_view operation, bool value, std::stop_token stop) {
    const auto account = read_server(row.account);
    if (row.remoteId.starts_with("pop3:")) {
        if (operation == "unread") store.mark(row.id,value);
        else if (operation == "flag") store.flag(row.id,value);
        else if (operation == "archive" || operation == "trash")
            store.relocate_remote(row.id,row.folder,operation == "archive" ? archive : trash,true);
        else throw std::runtime_error("Unknown message operation");
        return;
    }
    if (account.protocol != ReceiveProtocol::imap || !std::string_view(row.folder).starts_with(row.account+'/'))
        throw std::runtime_error("현재 계정 설정으로는 이 메일의 서버 상태를 변경할 수 없습니다.");
    Imap imap(account,stop);
    const auto folders = imap_folders(imap);
    const auto& folder = select_folder(folders,std::string_view(row.folder).substr(row.account.size()+1));
    const auto prefix = uid_prefix(account,folder,select_mailbox(imap,folder,true));
    const auto uid = std::string_view(row.remoteId).starts_with(prefix) ? row.remoteId.substr(prefix.size()) : std::string{};
    if (uid.empty() || uid.find_first_not_of("0123456789") != uid.npos)
        throw std::runtime_error("서버 메일 식별자가 변경되었습니다. 폴더를 다시 동기화하세요.");
    if (operation == "unread" || operation == "flag") {
        const bool set = operation == "flag" ? value : !value;
        imap.command("UID STORE " + uid + (set ? " +FLAGS.SILENT (" : " -FLAGS.SILENT (") +
                     (operation == "flag" ? "\\Flagged)" : "\\Seen)"));
        if (operation == "flag") store.flag(row.id,value); else store.mark(row.id,value);
    } else if (operation == "archive" || operation == "trash") {
        const auto flag = operation == "archive" ? "\\archive" : "\\trash";
        const auto target = std::ranges::find_if(folders,[&](const Folder& f){ return f.flags.find(flag) != f.flags.npos; });
        if (target == folders.end()) throw std::runtime_error("서버가 보관함 또는 휴지통을 제공하지 않습니다.");
        if (target->wire == folder.wire) return;
        imap.command("UID MOVE " + uid + ' ' + imap_quote(target->wire));
        store.relocate_remote(row.id,row.folder,{},false);
    } else throw std::runtime_error("Unknown message operation");
}
}

int mail_sync(Store& store, std::string_view requested, std::string_view folder, int limit, std::stop_token stop) {
    if (limit < 0 || limit > 10000) throw std::runtime_error("메일 동기화 한도는 1–10000 또는 전체입니다.");
    const auto account = choose_address(requested);
    if (!has_server(account)) return gmail_sync(store,account,folder,limit,stop);
    const auto server = read_server(account);
    return server.protocol == ReceiveProtocol::pop3 ? sync_pop3(store,server,folder,limit,stop)
        : sync_imap(store,server,folder,limit,stop);
}

void change_mail(Store& store, Id id, std::string_view operation, bool value, std::stop_token stop) {
    const auto row = store.row(id);
    if (row.account.empty()) {
        if (operation == "unread") store.mark(id, value);
        else if (operation == "flag") store.flag(id, value);
        else if (operation == "archive") store.move(id, archive);
        else if (operation == "trash") store.move(id, trash);
        else throw std::runtime_error("Unknown message operation");
        return;
    }
    if (has_server(row.account)) { change_server(store,row,operation,value,stop); return; }
    if (row.remoteId.empty() || row.remoteId.find_first_not_of("0123456789") != row.remoteId.npos)
        throw std::runtime_error("Invalid Gmail message ID");
    Imap imap(row.account, access(row.account, stop), stop);
    const auto folders = imap_folders(imap);
    const auto origin = std::ranges::find_if(folders, [&](const Folder& f) { return row.folder == row.account + '/' + f.name; });
    if (origin == folders.end()) throw std::runtime_error("Sync the Gmail folder again");
    imap.command("SELECT " + imap_quote(origin->wire));
    const auto found = ids(imap.command("UID SEARCH X-GM-MSGID " + row.remoteId));
    if (found.size() != 1) throw std::runtime_error("Message moved on the server. Sync the folder again.");
    const auto uid = found.front();
    if (operation == "unread" || operation == "flag") {
        const bool set = operation == "flag" ? value : !value;
        imap.command("UID STORE " + uid + (set ? " +FLAGS.SILENT (" : " -FLAGS.SILENT (") +
                     (operation == "flag" ? "\\Flagged)" : "\\Seen)"));
        if (operation == "flag") store.flag(id, value); else store.mark(id, value);
    } else if (operation == "archive" || operation == "trash") {
        const auto destination = std::ranges::find_if(folders, [&](const Folder& f) {
            return f.flags.find(operation == "trash" ? "\\trash" : "\\all") != f.flags.npos;
        });
        if (destination == folders.end()) throw std::runtime_error("Gmail destination folder is unavailable");
        if (operation == "archive")
            imap.command("UID STORE " + uid + " -X-GM-LABELS.SILENT (\\Inbox)");
        else if (destination->wire != origin->wire) imap.command("UID MOVE " + uid + ' ' + imap_quote(destination->wire));
        store.relocate_remote(id, row.account + '/' + (operation == "archive" ? "INBOX" : origin->name),
                              row.account + '/' + destination->name, operation == "trash");
    } else throw std::runtime_error("Unknown message operation");
}
void send_mail(Store& store, std::string_view requested, Id draft, std::stop_token stop,
                std::string_view expectedRevision) {
    store.claim_send(draft);
    std::string sentCopy;
    bool deliveryUnknown = false;
    bool accepted = false;
    try {
        const auto original = store.raw(draft);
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
        const auto account = requested.empty() ? mail_default_sender() : choose_address(requested);
        if (account.empty()) throw std::runtime_error("설정에서 기본 발신 계정을 지정하세요.");
        const auto generic = has_server(account);
        const auto server = generic ? std::optional(read_server(account)) : std::nullopt;
        const auto token = generic ? std::string{} : access(account, stop);
        auto curl = connection(server ? smtp_url(*server) : "smtps://smtp.gmail.com:465", &stop);
        msg.from = account;
        msg.date = now_date();
        if (msg.messageId.empty()) msg.messageId = "<" + random_hex(16) + "@fw3mail.local>";
        const auto raw = compose(msg);
        sentCopy = msg.bcc.empty() ? raw : compose(msg, true);
        std::string_view input = raw;
        curl_slist* list{};
        for (const auto& address : addresses) {
            auto* extended = curl_slist_append(list, ("<" + address + '>').c_str());
            if (!extended) { curl_slist_free_all(list); throw std::bad_alloc(); }
            list = extended;
        }
        const std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> envelope(list, curl_slist_free_all);
        if (server) password_options(curl.get(),*server);
        else {
            curl_easy_setopt(curl.get(), CURLOPT_USERNAME, account.c_str());
            curl_easy_setopt(curl.get(), CURLOPT_XOAUTH2_BEARER, token.c_str());
            curl_easy_setopt(curl.get(), CURLOPT_LOGIN_OPTIONS, "AUTH=XOAUTH2");
        }
        curl_easy_setopt(curl.get(), CURLOPT_MAIL_FROM, ("<" + account + '>').c_str());
        curl_easy_setopt(curl.get(), CURLOPT_MAIL_RCPT, envelope.get());
        curl_easy_setopt(curl.get(), CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_INFILESIZE_LARGE, static_cast<curl_off_t>(raw.size()));
        curl_easy_setopt(curl.get(), CURLOPT_READDATA, &input);
        curl_easy_setopt(curl.get(), CURLOPT_READFUNCTION,
            +[](char* data, size_t size, size_t count, void* user) -> size_t {
                auto& pending = *static_cast<std::string_view*>(user);
                const auto bytes = std::min(size * count, pending.size());
                memcpy(data, pending.data(), bytes);
                pending.remove_prefix(bytes);
                return bytes;
            });
        const auto result = curl_easy_perform(curl.get());
        if (result != CURLE_OK) {
            long response{};
            curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &response);
            deliveryUnknown = input.empty() && response < 400;
            if (deliveryUnknown) throw std::runtime_error("발송 결과를 확인할 수 없습니다. 다시 보내기 전에 서버의 보낸 편지함을 확인하세요.");
            cancelled(stop);
            throw std::runtime_error(curl_easy_strerror(result));
        }
        accepted = true;
        store.remember_accepted_send(draft,msg);
    } catch (...) {
        if (accepted)
            throw std::runtime_error("서버가 메일을 받았지만 발송 확인 정보를 저장하지 못했습니다. 서버의 보낸 편지함을 확인하세요.");
        if (!deliveryUnknown) store.release_send(draft);
        throw;
    }
    try {
        store.finish_send(draft, sentCopy);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("서버가 메일을 받았습니다. 메일 목록에서 초안 보내기를 다시 실행하면 보낸 편지함만 복구합니다. ") + error.what());
    }
}
}
