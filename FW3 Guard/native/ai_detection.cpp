#include "ai_detection.hpp"
#include "proxy_journal.hpp"
#include "protection.hpp"
#include "host_name.hpp"
#include "../ai/features.hpp"
#include <atomic>
#include <memory>
#include <fstream>
#include <filesystem>
#include <charconv>
#include <bcrypt.h>
#include <map>
#include <cstring>

namespace fw3::guard::detection {
namespace {
namespace fs = std::filesystem;
using Choices = std::map<std::string, Choice>;
struct Session {
    Link link{true};
    std::atomic<std::shared_ptr<const Choices>> choices;
    HANDLE process{};
    ~Session() {
        if (process) CloseHandle(process);
    }
};
std::atomic<std::shared_ptr<Session>> current;
std::atomic_bool active = false;
void notify() {
    const auto event = OpenEventW(EVENT_MODIFY_STATE, FALSE, (Link::prefix() + L".changed").c_str());
    if (event) {
        SetEvent(event);
        CloseHandle(event);
    } else
        notify_filter_cache();
}
fs::path module() {
    wchar_t path[32768];
    const auto n = GetModuleFileNameW(nullptr, path, std::size(path));
    if (!n || n >= std::size(path)) return {};
    return fs::path(path).parent_path() / L"AI" / L"FW3GuardAI.exe";
}
fs::path setting(const wchar_t* filename) {
    auto dir = guard_data_path();
    return dir.empty() ? dir : dir / filename;
}
Choices read_choices() {
    Choices result;
    std::ifstream file(setting(L"ai-feedback.txt"));
    std::string key;
    int action;
    while (result.size() < 512 && file >> key >> action)
        if (key.size() == 64 && (action == 1 || action == 2)) result[key] = Choice(action);
    return result;
}
std::string hex(const Key& key) {
    constexpr char digits[] = "0123456789abcdef";
    std::string s;
    s.reserve(64);
    for (auto c : key) {
        s += digits[c >> 4];
        s += digits[c & 15];
    }
    return s;
}
Key digest(std::string_view site, std::string_view host, std::string_view target) {
    // Never persist or expose query strings. Different queries still get distinct user decisions.
    std::string bytes(site);
    bytes.append("\n").append(host).append("\n").append(target);
    Key k{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(bytes.data()),
                   static_cast<ULONG>(bytes.size()), k.data(), static_cast<ULONG>(k.size())))
        return {};
    return k;
}
template <size_t N> void copy_label(char (&out)[N], std::string_view value) {
    for (size_t i = 0; i < std::min(N - 1, value.size()); ++i)
        out[i] = value[i] >= 33 && value[i] <= 126 ? value[i] : '_';
}
void submit(std::string_view site, std::string_view host, std::string_view target, unsigned w, unsigned h, bool html,
            std::string_view link = {}, std::string_view alt = {}, std::string_view classes = {},
            std::string_view aria = {}, std::string_view title = {}, std::string_view id = {}) {
    const auto session = current.load();
    if (!session || !eligible(site, host, target) || (w && w < 8) || (h && h < 8)) return;
    Sample s{};
    s.key = digest(site, host, target);
    if (s.key == Key{}) return;
    auto path = target.substr(0, target.find_first_of("?#"));
    auto name = path.substr(path.rfind('/') + 1);
    copy_label(s.site, site);
    copy_label(s.host, host);
    copy_label(s.file, name.size() > 60 ? "[image]" : name);
    s.width = w;
    s.height = h;
    s.html = html;
    ai::geometry(s.features, w, h, site != host);
    ai::words(s.features, host, 0, 12);
    ai::words(s.features, ascii_lower(path), 0, 12);
    ai::words(s.features, classes, 0, 12);
    ai::words(s.features, link.substr(0, link.find_first_of("?#")), 12, 16);
    ai::words(s.features, id, 0, 12);
    for (auto label : {alt,aria,title}) ai::image_label(s.features,label);
    auto& linkState = session->link;
    Lock lock(linkState.mutex);
    if (!lock) return;
    auto& channel = *linkState.data;
    if (channel.status != Status::ready && channel.status != Status::starting) return;
    auto same = [&](const Sample& other) { return other.key == s.key && (other.html || !html); };
    for (const auto& result : channel.results)
        if (same(result.sample)) {
            ++channel.hits;
            return;
        }
    if (channel.count >= std::size(channel.pending)) return;
    for (unsigned i = 0; i < channel.count; ++i)
        if (same(channel.pending[i])) {
            ++channel.hits;
            return;
        }
    channel.pending[channel.count++] = s;
    SetEvent(linkState.wake);
}

bool sensitive(std::string_view value) {
    for (auto term :
         {"login",   "signin",    "sign-in", "auth",      "account", "bank",   "wallet",    "checkout",   "payment",
          "billing", "password",  "passwd",  "private",   "secure",  "oauth",  "identity",  "creditcard", "card.",
          "finance", "insurance", "myshop",  "pay.",      "pay/",    "mail.",  "webmail",   "hospital",   "health",
          "patient", "medical",   "/user/",  "profile",   "/cart",   "/order", "/register", "/signup",    "/session",
          "/token",  "/admin",    "/inbox",  "/settings", "/form"})
        if (value.find(term) != value.npos) return true;
    return false;
}
} // namespace
Learning parse_learning(std::string_view data) {
    Learning result;
    const auto take = [&](std::string_view prefix) {
        if (!data.starts_with(prefix)) return false;
        data.remove_prefix(prefix.size());
        return true;
    };
    const auto number = [&](std::string_view prefix, unsigned& out) {
        if (!take(prefix)) return false;
        auto [end, error] = std::from_chars(data.data(), data.data()+data.size(), out);
        if (error != std::errc{}) return false;
        data.remove_prefix(end-data.data());
        return true;
    };
    unsigned personal{}, version{};
    if (!number(R"({"ok":true,"pending":)",result.pending) || !number(R"(,"version":)",version) ||
        !number(R"(,"personal":)",personal) || personal>1 || !number(R"(,"total":)",result.total) ||
        !number(R"(,"ads":)",result.ads) || result.ads>result.total || !take(R"(,"last":")")) return {};
    const auto end=data.find('"');
    if (end>32 || !data.substr(end).starts_with("\"}") ||
        data.substr(end+2).find_first_not_of("\r\n")!=data.npos) return {};
    result.last=data.substr(0,end);
    result.valid=true;
    result.personal=personal!=0;
    return result;
}

// Use the add-on's own model, validation and database access, outside the UI thread.
Learning learning(bool train) {
    auto exe=module();
    if (exe.empty()) return {};
    auto command=L"\""+exe.native()+(train?L"\" --train":L"\" --browser-status");
    struct Handle {
        HANDLE value{};
        ~Handle() { if (value) CloseHandle(value); }
    } reader, writer;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    if (!CreatePipe(&reader.value,&writer.value,&sa,4096)) return {};
    STARTUPINFOEXW start{};
    start.StartupInfo.cb=sizeof(start);
    start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    start.StartupInfo.hStdOutput=writer.value;
    SIZE_T size{};
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<unsigned char> storage(size);
    start.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList,1,0,&size)) return {};
    PROCESS_INFORMATION process{};
    const bool launched=UpdateProcThreadAttribute(start.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        &writer.value,sizeof(HANDLE),nullptr,nullptr) &&
        CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
                       nullptr,nullptr,&start.StartupInfo,&process);
    DeleteProcThreadAttributeList(start.lpAttributeList);
    if (!launched) return {};
    CloseHandle(process.hThread);
    Handle child{process.hProcess};
    DWORD code{}, count{};
    char reply[512]{};
    // The status protocol returns a single short line and never streams samples.
    if (WaitForSingleObject(child.value,train?120000:6000)!=WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.value,&code) || code ||
        !PeekNamedPipe(reader.value,reply,sizeof(reply),&count,nullptr,nullptr)) return {};
    return parse_learning({reply,count});
}

std::wstring extension_folder() {
    auto exe = module();
    if (exe.empty()) return {};
    auto folder = exe.parent_path() / L"Extension";
    std::error_code ec;
    return fs::is_regular_file(folder / L"manifest.json", ec) ? folder.native() : std::wstring{};
}
bool installed() {
    std::error_code ec;
    return fs::is_regular_file(module(), ec);
}
bool enabled() {
    std::error_code ec;
    return fs::is_regular_file(setting(L"ai.enabled"), ec);
}
bool enable(bool on) {
    const auto path = setting(L"ai.enabled");
    if (path.empty() || (on && !installed())) return false;
    std::error_code ec;
    if (on) {
        fs::create_directories(path.parent_path(), ec);
        if (ec || !std::ofstream(path)) return false;
    } else {
        fs::remove(path, ec);
        if (ec) return false;
    }
    notify();
    return true;
}
HANDLE change_event() {
    return CreateEventW(nullptr, FALSE, FALSE, (Link::prefix() + L".changed").c_str());
}
HANDLE worker_handle() {
    if (!running()) return nullptr;
    auto s = current.load();
    return s ? s->process : nullptr;
}
void worker_exited() {
    active = false;
    if (auto s = current.load()) {
        Lock lock(s->link.mutex, 25);
        if (lock) s->link.data->status = Status::failed;
    }
}
void shutdown() noexcept {
    active = false;
    if (auto s = current.exchange({})) {
        Lock lock(s->link.mutex, 50);
        if (lock) {
            s->link.data->status = Status::stopped;
            s->link.data->parent = 0;
            SetEvent(s->link.wake);
        }
    }
}
void refresh() noexcept try {
    if (!enabled() || !installed()) {
        shutdown();
        return;
    }
    auto rules = std::make_shared<Choices>(read_choices());
    if (auto s = current.load(); s && s->process && WaitForSingleObject(s->process, 0) == WAIT_TIMEOUT) {
        s->choices.store(rules);
        return;
    }
    shutdown();
    auto s = std::make_shared<Session>();
    s->choices.store(rules);
    if (!s->link.data) return;
    Lock lock(s->link.mutex, 100);
    if (!lock) return;
    auto& c = *s->link.data;
    if (c.parent && c.parent != GetCurrentProcessId() && alive(c.parent)) return;
    std::memset(&c, 0, sizeof c);
    c.parent = GetCurrentProcessId();
    auto exe = module();
    std::wstring command = L"\"" + exe.native() + L"\" --worker " + std::to_wstring(c.parent);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, exe.parent_path().c_str(), &si, &pi)) {
        c.status = Status::failed;
        return;
    }
    CloseHandle(pi.hThread);
    s->process = pi.hProcess;
    c.worker = pi.dwProcessId;
    current.store(s);
    active = true;
} catch (...) {
    shutdown();
}
bool running() noexcept {
    return active.load(std::memory_order_relaxed);
}

bool changed(const Snapshot& prior) {
    if (!prior.enabled || !prior.installed) return false;
    Link link;
    if (!link.data) return prior.status != Status::stopped;
    Lock lock(link.mutex);
    return lock &&
           (link.data->cpu != prior.cpu || link.data->status != prior.status || link.data->scans != prior.scans || link.data->hits != prior.hits);
}

Snapshot snapshot(bool countersOnly) {
    Snapshot out;
    out.installed = installed();
    out.enabled = enabled();
    if (!out.enabled || !out.installed) return out;
    auto choices = countersOnly ? Choices{} : read_choices();
    Link link;
    if (!link.data) return out;
    Lock lock(link.mutex, 20);
    if (!lock) return out;
    const auto& c = *link.data;
    out.status = alive(c.worker) ? c.status : Status::failed;
    out.cpu = c.cpu;
    out.scans = c.scans;
    out.hits = c.hits;
    if (countersOnly) return out;
    for (unsigned i = 0; i < std::min(128u, c.used); ++i) {
        const auto& r = c.results[(c.next - 1 - i) % 128];
        auto str = [](const auto& a) { return std::string(a, strnlen(a, sizeof a)); };
        const auto& s = r.sample;
        auto id = hex(s.key);
        auto it = choices.find(id);
        out.rows.push_back({id, str(s.site), str(s.host), str(s.file), s.width, s.height, r.score, s.html,
                            it == choices.end() ? Choice::reset : it->second});
        if (it != choices.end()) choices.erase(it);
    }
    for (const auto& [id, choice] : choices)
        out.rows.push_back({id, {}, {}, {}, 0, 0, 0, false, choice});
    std::stable_sort(out.rows.begin(), out.rows.end(),
                     [](const Entry& a, const Entry& b) { return a.score > b.score; });
    return out;
}
bool feedback(std::string_view id, Choice choice) {
    const auto dest = setting(L"ai-feedback.txt");
    if (dest.empty()) return false;
    auto choices = read_choices();
    if (id == "all" && choice == Choice::reset)
        choices.clear();
    else {
        if (id.size() != 64 || id.find_first_not_of("0123456789abcdef") != id.npos) return false;
        auto rows = snapshot().rows;
        if (!choices.contains(std::string(id)) && std::ranges::none_of(rows, [&](const auto& r) { return r.id == id; }))
            return false;
        if (choice == Choice::reset)
            choices.erase(std::string(id));
        else
            choices[std::string(id)] = choice;
    }
    if (choices.size() > 512) return false;
    auto tmp = dest;
    tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    std::ofstream file(tmp);
    for (const auto& [key, value] : choices)
        file << key << ' ' << unsigned(value) << '\n';
    file.close();
    if (!file || !MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    notify();
    return true;
}
bool eligible(std::string_view site, std::string_view host, std::string_view target) {
    return site.find('.') != site.npos && host.find('.') != host.npos && valid_hostname(site) && valid_hostname(host) &&
           !sensitive(site) && !sensitive(host) && target.starts_with('/') && target.size() <= 2048 &&
           !sensitive(ascii_lower(target)) && !target.starts_with("//");
}
bool blocked(std::string_view site, std::string_view host, std::string_view target) noexcept try {
    if (!running()) return false;
    const auto s = current.load();
    if (!s) return false;
    const auto choices = s->choices.load();
    if (choices->empty() || !eligible(site, host, target)) return false;
    const auto key = digest(site, host, target);
    if (key == Key{}) return false;
    const auto rule = choices->find(hex(key));
    return rule != choices->end() && rule->second == Choice::ad;
} catch (...) {
    return false;
}

namespace {
std::string_view attr(std::string_view tag, std::string_view raw, std::string_view key) {
    size_t pos = tag.find_first_of(" \r\n\t");
    while (pos < tag.size()) {
        pos = tag.find_first_not_of(" \r\n\t/", pos);
        if (pos == tag.npos) break;
        auto end = tag.find_first_of(" \r\n\t=", pos);
        if (end == tag.npos || end == pos) break;
        const auto name = tag.substr(pos, end - pos);
        pos = tag.find_first_not_of(" \r\n\t", end);
        if (pos == tag.npos || tag[pos] != '=') continue;
        pos = tag.find_first_not_of(" \r\n\t", pos + 1);
        if (pos == tag.npos) break;
        const auto quote = tag[pos];
        const bool quoted = quote == '"' || quote == '\'';
        if (quoted) ++pos;
        end = quoted ? tag.find(quote, pos) : tag.find_first_of(" \r\n\t", pos);
        if (end == tag.npos && quoted) return {};
        if (name == key) return raw.substr(pos, end - pos);
        pos = end == tag.npos ? end : end + quoted;
    }
    return {};
}
unsigned dimension(std::string_view text) {
    unsigned v{};
    if (text.empty()) return 0;
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    return ec == std::errc{} && end == text.data() + text.size() && v < 32768 ? v : 0;
}
std::pair<unsigned, unsigned> image_size(std::string_view raw) {
    const auto* p = reinterpret_cast<const unsigned char*>(raw.data());
    auto be = [&](size_t i) { return unsigned(p[i]) * 256 + p[i + 1]; };
    auto le = [&](size_t i) { return unsigned(p[i + 1]) * 256 + p[i]; };
    if (raw.size() >= 24 && raw.starts_with("\x89PNG\r\n\x1a\n") && raw.substr(12, 4) == "IHDR" && !be(16) && !be(20))
        return {be(18), be(22)};
    if (raw.size() >= 10 && (raw.starts_with("GIF89a") || raw.starts_with("GIF87a"))) return {le(6), le(8)};
    if (raw.size() >= 30 && raw.starts_with("RIFF") && raw.substr(8, 8) == "WEBPVP8X" && !p[26] && !p[29])
        return {le(24) + 1, le(27) + 1};
    if (raw.starts_with("\xff\xd8")) {
        for (size_t i = 2; i + 9 <= raw.size() && p[i] == 255;) {
            if (p[i + 1] >= 0xc0 && p[i + 1] <= 0xc3) return {be(i + 7), be(i + 5)};
            if (p[i + 1] == 0xda || be(i + 2) < 2) break;
            i += 2 + be(i + 2);
        }
    }
    return {};
}
} // namespace
void Observer::begin(std::string_view site, std::string_view host, std::string_view target, bool html) noexcept try {
    if (!running() || !eligible(site, host, target)) return;
    site_ = site;
    host_ = host;
    target_ = target;
    html_ = html;
    remaining_ = html ? 256 * 1024 : 4096;
} catch (...) {
    remaining_ = 0;
}

void Observer::feed(std::string_view bytes) noexcept try {
    if (!remaining_ || bytes.empty() || !running()) return;
    bytes = bytes.substr(0, remaining_);
    remaining_ -= static_cast<unsigned>(bytes.size());
    consume(bytes);
} catch (...) {
    remaining_ = 0;
}

void Observer::finish() noexcept try {
    if (html_ || !remaining_ || tail_.empty()) return;
    remaining_ = 0;
    const auto [w, h] = image_size(tail_);
    if (!submitted_) submit(site_, host_, target_, w, h, false);
} catch (...) {}

void Observer::consume(std::string_view bytes) {
    tail_.append(bytes);
    if (!html_) {
        if (submitted_) return;
        auto [w, h] = image_size(std::string_view(tail_).substr(0,4096));
        if (w || tail_.size() >= 4096 || (tail_.size() >= 32 && !tail_.starts_with("\xff\xd8"))) {
            submit(site_, host_, target_, w, h, false);
            submitted_ = true;
            remaining_ = 0;
            tail_.clear();
        }
        return;
    }
    // Only inspect bounded, complete static tags. Do not evaluate scripts or collect text/input values.
    std::string_view raw = tail_;
    while (!raw.empty()) {
        if (!skipTo_.empty()) {
            auto end = raw.find(skipTo_.front());
            while (end != raw.npos && ascii_lower(raw.substr(end, skipTo_.size())) != skipTo_)
                end = raw.find(skipTo_.front(), end + 1);
            if (end == raw.npos) {
                raw = raw.substr(raw.size() - std::min(raw.size(), skipTo_.size()));
                break;
            }
            raw.remove_prefix(end + skipTo_.size());
            skipTo_.clear();
            continue;
        }
        auto pos = raw.find('<');
        if (pos == raw.npos) {
            raw = {};
            break;
        }
        raw.remove_prefix(pos);
        if (raw.starts_with("<!--")) {
            skipTo_ = "-->";
            continue;
        }
        const auto end = raw.find('>');
        if (end == raw.npos) {
            if (raw.size() > 4096) remaining_ = 0;
            break;
        }
        const auto text = raw.substr(1, end - 1);
        raw.remove_prefix(end + 1);
        if (text.size() > 4096 || text.empty()) continue;
        const auto tag = ascii_lower(text);
        const auto name = std::string_view(tag).substr(0, tag.find_first_of(" \r\n\t/"));
        if (name == "script" || name == "style" || name == "textarea" || name == "form" || name == "template") {
            skipTo_ = "</" + std::string(name) + ">";
            anchor_.clear();
            continue;
        }
        if (tag == "/a") {
            anchor_.clear();
            continue;
        }
        if (name == "a") {
            anchor_ = attr(tag, tag, "href");
            continue;
        }
        if (name != "img") continue;
        if (++images_ > 64) {
            remaining_ = 0;
            break;
        }
        auto src = attr(tag, text, "src");
        if (src.empty()) src = attr(tag, text, "data-src");
        if (src.empty() || src.size() > 2048 || src.find_first_of(" \t\r\n\\") != src.npos) continue;
        src = src.substr(0, src.find('#'));
        std::string host = host_, path;
        if (src.starts_with("https://") || src.starts_with("//")) {
            src.remove_prefix(src.starts_with("//") ? 2 : 8);
            const auto sep = src.find('/');
            if (sep == src.npos) continue;
            host = ascii_lower(src.substr(0, sep));
            src.remove_prefix(sep);
        }
        if (src.empty() || src.find(':') != src.npos) continue;
        if (!src.starts_with('/')) {
            auto base = target_.substr(0, target_.find('?'));
            path = base.substr(0, base.rfind('/') + 1);
        }
        path += src;
        submit(site_, host, path, dimension(attr(tag, tag, "width")), dimension(attr(tag, tag, "height")), true,
               anchor_, attr(tag, tag, "alt"), attr(tag, tag, "class"),
               attr(tag,tag,"aria-label"), attr(tag,tag,"title"), attr(tag,tag,"id"));
    }
    if (!raw.empty())
        tail_.erase(0, tail_.size() - raw.size());
    else
        tail_.clear();
}
} // namespace fw3::guard::detection
