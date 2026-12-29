#include "filter_feed.hpp"
#include "filter_policy.hpp"
#include "host_name.hpp"
#include "proxy_journal.hpp"
#include "network_settings.hpp"

#include <winhttp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <fstream>
#include <limits>
#include <optional>
#include <mutex>

namespace fw3::guard {
namespace {

constexpr std::size_t maxFeedBytes = 8 * 1024 * 1024;
constexpr std::size_t maxCacheBytes = 24 * 1024 * 1024;
constexpr std::string_view cacheHeader = "FW3 Guard subscriptions 5";
using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;

bool stopped(HANDLE stop) {
    return stop && WaitForSingleObject(stop, 0) != WAIT_TIMEOUT;
}

bool usable_host(std::string_view host) {
    return valid_hostname(host) && host.find('.') != host.npos &&
        !std::ranges::all_of(host, [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
}

bool usable_selector(std::string_view selector) {
    if (selector.empty() || selector.size() > 768 || selector.starts_with("+js(")) return false;
    std::string nesting;
    char quote = 0;
    for (const unsigned char c : selector) {
        if (c < 32 || c == 127 || c == '<' || c == '\\' || c == '{' || c == '}') return false;
        if (quote) {
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            if (nesting.empty() || nesting.back() != ']') return false;
            quote = static_cast<char>(c);
        } else if (c == '[' || c == '(') {
            nesting.push_back(c == '[' ? ']' : ')');
        } else if (c == ']' || c == ')') {
            if (nesting.empty() || nesting.back() != c) return false;
            nesting.pop_back();
        } else if (c == '/' || c == '@' || c == ';' || c == '$' || c == '&') {
            return false;
        }
    }
    return nesting.empty() && !quote;
}

void import_elements(std::string_view line, DownloadedRules& rules) {
    const auto marker = line.find('#');
    if (marker == line.npos) return;
    auto hosts = line.substr(0, marker);
    const auto tail = line.substr(marker);
    const bool exception = tail.starts_with("#@#");
    if (!exception && !tail.starts_with("##")) return;
    const auto selector = tail.substr(exception ? 3 : 2);
    if (!usable_selector(selector) || hosts.find_first_of("[]*") != hosts.npos) return;
    if (hosts.find('~') != hosts.npos) {
        ScopedElementRule rule{std::string(line), std::string(selector), {}, {}, exception};
        while (!hosts.empty()) {
            const auto comma = hosts.find(',');
            auto scope = hosts.substr(0, comma);
            const bool exclude = scope.starts_with('~');
            if (exclude) scope.remove_prefix(1);
            const auto name = normalize_host(scope);
            if (!usable_host(name)) return;
            (exclude ? rule.excludedSites : rule.sites).push_back(name);
            if (comma == hosts.npos) break;
            hosts.remove_prefix(comma + 1);
        }
        rules.scopedElements.push_back(std::move(rule));
        return;
    }
    auto& entries = exception ? rules.shownElements : rules.hiddenElements;
    if (hosts.empty()) {
        if (selector.starts_with('#') || selector.starts_with('.')) entries.push_back({{}, std::string(selector)});
        return;
    }
    while (!hosts.empty()) {
        const auto comma = hosts.find(',');
        const auto name = normalize_host(hosts.substr(0, comma));
        if (usable_host(name)) entries.push_back({name, std::string(selector)});
        if (comma == hosts.npos) break;
        hosts.remove_prefix(comma + 1);
    }
}

bool usable_path(std::string_view path) {
    return path.starts_with('/') && path.size() <= 768 && std::ranges::all_of(path, [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               std::string_view("/-_.~%").find(c) != std::string_view::npos;
    });
}

std::filesystem::path cache_path() {
    const auto folder = guard_data_path();
    return folder.empty() ? std::filesystem::path{} : folder / L"subscriptions-v5.rules";
}

std::optional<std::string> download(HINTERNET session, std::string_view url, HANDLE stop) {
    const auto feed = parse_https_endpoint(url);
    if (!feed) return std::nullopt;
    const HttpHandle connection(WinHttpConnect(session, feed->host.c_str(), feed->port, 0), WinHttpCloseHandle);
    if (!connection || stopped(stop)) return std::nullopt;
    const HttpHandle request(WinHttpOpenRequest(connection.get(), L"GET", feed->path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    if (!request) return std::nullopt;
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) ||
        !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        stopped(stop) || !WinHttpReceiveResponse(request.get(), nullptr)) return std::nullopt;
    DWORD code = 0;
    DWORD codeBytes = sizeof(code);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &code, &codeBytes, WINHTTP_NO_HEADER_INDEX) || code != 200) return std::nullopt;

    std::string text;
    std::array<char, 16384> buffer{};
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!stopped(stop) && std::chrono::steady_clock::now() < until) {
        DWORD read = 0;
        if (!WinHttpReadData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &read) ||
            text.size() + read > maxFeedBytes) return std::nullopt;
        if (read == 0) {
            const auto firstLines = text.substr(0, std::min<std::size_t>(text.size(), 2048));
            if (text.empty() || ascii_lower(firstLines).find("<html") != firstLines.npos) return std::nullopt;
            return text;
        }
        text.append(buffer.data(), read);
    }
    return std::nullopt;
}

bool publish_cache(const std::filesystem::path& path, const DownloadedRules& rules,
                   const NetworkSettings& sources, HANDLE stop) {
    if (path.empty() || stopped(stop)) return false;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto pending = path;
    pending += L"." + std::to_wstring(GetCurrentProcessId()) + L".pending";
    std::ofstream output(pending, std::ios::binary | std::ios::trunc);
    output << cacheHeader << '\n';
    for (const auto& source : sources.filters) output << "U " << source << '\n';
    for (const auto& source : sources.threats) output << "V " << source << '\n';
    for (const auto& host : rules.blockedHosts) output << "B " << host << '\n';
    for (const auto& host : rules.allowedHosts) output << "A " << host << '\n';
    for (const auto& rule : rules.blockedPaths) output << "P " << rule.host << ' ' << rule.pathPrefix << '\n';
    for (const auto& rule : rules.allowedPaths) output << "E " << rule.host << ' ' << rule.pathPrefix << '\n';
    for (const auto& rule : rules.hiddenElements) output << "H " << rule.host << ' ' << rule.pathPrefix << '\n';
    for (const auto& rule : rules.shownElements) output << "S " << rule.host << ' ' << rule.pathPrefix << '\n';
    for (const auto& host : rules.dangerHosts) output << "D " << host << '\n';
    for (const auto& rule : rules.dangerUrls) output << "T " << rule.host << ' ' << rule.pathPrefix << '\n';
    for (const auto& rule : rules.networkRules) output << "N " << rule.source << ' ' << rule.text << '\n';
    for (const auto& rule : rules.scopedElements) output << "C " << rule.text << '\n';
    rules.origins.each([&](char kind,std::string_view key,unsigned source){
        output << "Q " << kind << ' ' << source << ' ' << key << '\n';
    });
    output.close();
    if (output && std::filesystem::file_size(pending, error) <= maxCacheBytes && !error && !stopped(stop) &&
        MoveFileExW(pending.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::filesystem::remove(pending, error);
    return false;
}

} // namespace

void import_threat_feed(std::string_view feed, DownloadedRules& rules) {
    while (!feed.empty()) {
        const auto end = feed.find('\n');
        auto line = feed.substr(0, end);
        feed = end == feed.npos ? std::string_view{} : feed.substr(end + 1);
        const auto start = line.find_first_not_of(" \t\r");
        if (start == line.npos) continue;
        line = line.substr(start, line.find_last_not_of(" \t\r") - start + 1);
        if (line.starts_with('#') || line.starts_with('!')) continue;
        if (line.starts_with("https://") || line.starts_with("http://")) {
            const auto authorityStart = line.find("://") + 3;
            auto target = line.substr(authorityStart);
            const auto endHost = target.find_first_of("/?#");
            const auto name = normalize_host(target.substr(0, endHost));
            if (!usable_host(name)) continue;
            const auto suffix = endHost == target.npos ? std::string_view{} : target.substr(endHost);
            std::string path = suffix.starts_with('/') ? std::string{} : "/";
            path += suffix.substr(0, suffix.find('#'));
            if (path.size() <= 1024 && std::ranges::all_of(path, [](unsigned char c) {
                return c > 32 && c < 127 && c != '\\';
            })) rules.dangerUrls.push_back({name, std::move(path)});
            continue;
        }
        if (line.starts_with("||") && line.ends_with('^')) {
            line.remove_prefix(2);
            line.remove_suffix(1);
        } else if (line.starts_with("0.0.0.0 ") || line.starts_with("127.0.0.1 ") ||
                   line.starts_with("0.0.0.0\t") || line.starts_with("127.0.0.1\t")) {
            line.remove_prefix(line.find_first_of(" \t"));
            const auto next = line.find_first_not_of(" \t");
            if (next == line.npos) continue;
            line.remove_prefix(next);
            line = line.substr(0, line.find_first_of(" \t#"));
        }
        const auto host = normalize_host(line);
        if (usable_host(host)) rules.dangerHosts.push_back(host);
    }
}

void import_filter_feed(std::string_view feed, DownloadedRules& rules, unsigned source) {
    while (!feed.empty()) {
        const auto separator = feed.find('\n');
        auto line = feed.substr(0, separator);
        feed = separator == feed.npos ? std::string_view{} : feed.substr(separator + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        const auto original = line;
        if (line.size()<=1024 && line.find("badfilter")!=line.npos && !line.starts_with('!') &&
            line.find('#')==line.npos && line.find('$')!=line.npos) {
            const auto dollar=line.find('$');
            auto rest=line.substr(dollar+1);
            std::string target(line.substr(0,dollar));
            bool disabled=false, first=true;
            while (!rest.empty()) {
                const auto comma=rest.find(',');
                const auto item=rest.substr(0,comma);
                if (item=="badfilter") disabled=true;
                else { target+=first?'$':','; first=false; target+=item; }
                if (comma==rest.npos) break;
                rest.remove_prefix(comma+1);
            }
            if (disabled) {
                if (rules.disabledFilters.size()<8192) rules.disabledFilters.push_back(std::move(target));
                continue;
            }
        }
        const bool exception = line.starts_with("@@||");
        if (exception) line.remove_prefix(2);
        if (!line.starts_with("||")) {
            if (line.find('#') != line.npos) import_elements(line, rules);
            else (void)import_network_rule(original, source, rules.networkRules);
            continue;
        }
        line.remove_prefix(2);
        const auto options = line.find('$');
        if (options != line.npos) {
            const auto domainRule = line.substr(0, options);
            auto modifiers = line.substr(options + 1);
            if (modifiers=="ehide") modifiers="elemhide";
            if (modifiers=="ghide") modifiers="generichide";
            if (modifiers=="shide") modifiers="specifichide";
            if (exception && domainRule.ends_with('^') &&
                (modifiers == "elemhide" || modifiers == "generichide" || modifiers == "specifichide")) {
                const auto name = normalize_host(domainRule.substr(0, domainRule.size() - 1));
                if (usable_host(name)) {
                    if (modifiers == "elemhide") rules.shownElements.push_back({name, "!all"});
                    if (modifiers == "generichide") rules.shownElements.push_back({name, "!generic"});
                    if (modifiers == "specifichide") rules.shownElements.push_back({name, "!specific"});
                }
            } else (void)import_network_rule(original, source, rules.networkRules);
            continue;
        }
        const auto delimiter = line.find_first_of("/^");
        if (delimiter == line.npos) {
            (void)import_network_rule(original, source, rules.networkRules);
            continue;
        }
        const auto host = normalize_host(line.substr(0, delimiter));
        if (!usable_host(host)) {
            (void)import_network_rule(original, source, rules.networkRules);
            continue;
        }
        auto suffix = line.substr(delimiter);
        if (suffix == "^") {
            (exception ? rules.allowedHosts : rules.blockedHosts).push_back(host);
        } else if (suffix.starts_with('/')) {
            if (usable_path(suffix)) {
                (exception ? rules.allowedPaths : rules.blockedPaths).push_back({host, ascii_lower(suffix)});
            } else (void)import_network_rule(original, source, rules.networkRules);
        } else (void)import_network_rule(original, source, rules.networkRules);
    }
}

void sort_filter_rules(DownloadedRules& rules) {
    auto sort_unique = [](auto& values) {
        if (!std::ranges::is_sorted(values)) std::ranges::sort(values);
        const auto duplicates = std::ranges::unique(values);
        values.erase(duplicates.begin(), duplicates.end());
    };
    if (!rules.disabledFilters.empty()) {
        sort_unique(rules.disabledFilters);
        const auto disabled=[&](const std::string& text){return std::ranges::binary_search(rules.disabledFilters,text);};
        std::erase_if(rules.networkRules,[&](const auto& r){return disabled(r.text);});
        std::erase_if(rules.blockedHosts,[&](const auto& h){return disabled("||"+h+"^");});
        std::erase_if(rules.allowedHosts,[&](const auto& h){return disabled("@@||"+h+"^");});
        std::erase_if(rules.blockedPaths,[&](const auto& p){return disabled("||"+p.host+p.pathPrefix);});
        std::erase_if(rules.allowedPaths,[&](const auto& p){return disabled("@@||"+p.host+p.pathPrefix);});
        rules.disabledFilters.clear();
    }
    sort_unique(rules.blockedHosts);
    sort_unique(rules.allowedHosts);
    sort_unique(rules.blockedPaths);
    sort_unique(rules.allowedPaths);
    sort_unique(rules.hiddenElements);
    sort_unique(rules.shownElements);
    sort_unique(rules.dangerHosts);
    sort_unique(rules.dangerUrls);
    rules.origins.finalize();
    sort_unique(rules.networkRules);
    rules.networkTokens.rebuild(rules.networkRules);
    sort_unique(rules.scopedElements);
    rules.scopedHostExceptions.clear();
    rules.globalNetworkExceptions = false;
    for (const auto& rule : rules.networkRules) {
        if (!rule.allow) continue;
        if (rule.key.starts_with('!') || rule.documentScope) rules.globalNetworkExceptions = true;
        else rules.scopedHostExceptions.push_back(rule.key);
    }
    for (const auto& rule : rules.allowedPaths) rules.scopedHostExceptions.push_back(rule.host);
    sort_unique(rules.scopedHostExceptions);
}

std::string source_name(std::string_view url) {
    const auto name = endpoint_label(url);
    if (!name.empty()) return std::string(name);
    const auto endpoint = parse_https_endpoint(url);
    if (!endpoint) return {};
    std::string host;
    host.reserve(endpoint->host.size());
    for (const auto character : endpoint->host) host.push_back(static_cast<char>(character));
    return host;
}

RuleCache read_filter_cache() { return read_filter_file(cache_path()); }

static RuleCache load_filter_file(const std::filesystem::path& path, FilterSummary* summary) {
    if (path.empty()) return {};
    // Keep only metadata between reads so MoveFileEx can replace the cache.
    using File = std::unique_ptr<void,decltype(&CloseHandle)>;
    struct Snapshot {
        LONGLONG changeTime{};
        BY_HANDLE_FILE_INFORMATION info{};
        std::weak_ptr<const DownloadedRules> rules;
        std::vector<std::string> feeds, threats;
        FilterSummary counts;
    };
    static Snapshot last;
    static std::mutex gate;
    std::lock_guard lock(gate);
    HANDLE raw=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                           OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if (raw==INVALID_HANDLE_VALUE) return {};
    File file(raw,CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(raw,&info) || info.nFileSizeHigh || info.nFileSizeLow>maxCacheBytes) return {};
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandleEx(raw,FileBasicInfo,&basic,sizeof(basic))) basic.ChangeTime.QuadPart=0;
    auto result=[&](std::shared_ptr<const DownloadedRules> data) {
        const auto desired=read_network_settings();
        std::chrono::milliseconds ttl{};
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        auto ticks=[](FILETIME t){return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        const auto age=ticks(now)-ticks(info.ftLastWriteTime);
        constexpr auto day=86400ULL*10000000;
        if (age<day && last.feeds==desired.filters && last.threats==desired.threats)
            ttl=std::chrono::milliseconds((day-age)/10000);
        if (summary) {
            *summary=last.counts;
            summary->fresh=ttl.count()>0;
        }
        return RuleCache{std::move(data),ttl};
    };
    if (last.changeTime && last.changeTime==basic.ChangeTime.QuadPart &&
        !CompareFileTime(&info.ftCreationTime,&last.info.ftCreationTime) &&
        (info.nFileIndexHigh || info.nFileIndexLow) &&
        info.dwVolumeSerialNumber==last.info.dwVolumeSerialNumber &&
        info.nFileIndexHigh==last.info.nFileIndexHigh && info.nFileIndexLow==last.info.nFileIndexLow &&
        info.nFileSizeLow==last.info.nFileSizeLow && !CompareFileTime(&info.ftLastWriteTime,&last.info.ftLastWriteTime))
    {
        if (summary) return result({});
        if (auto live=last.rules.lock()) return result(std::move(live));
    }

    // Release consumed pages as strings move into the immutable rule index.
    auto release=[](char* p){VirtualFree(p,0,MEM_RELEASE);};
    std::unique_ptr<char,decltype(release)> bytes(static_cast<char*>(VirtualAlloc(nullptr,
        info.nFileSizeLow,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE)),release);
    DWORD read{};
    if (!bytes || !ReadFile(raw,bytes.get(),info.nFileSizeLow,&read,nullptr) ||
        read!=info.nFileSizeLow || !read || bytes.get()[read-1]!='\n') return {};
    file.reset(); // No file lock during validation, indexing or publication.
    std::string_view rest(bytes.get(),read);
    auto pop=[&] {
        auto n=rest.find('\n');
        auto row=rest.substr(0,n);
        rest.remove_prefix(n+1);
        return row;
    };
    if (pop()!=cacheHeader) return {};
    std::array<unsigned,256> counts{};
    std::size_t originBytes=0;
    for (auto rows=rest; !rows.empty();) {
        auto n=rows.find('\n');
        if (++counts[static_cast<unsigned char>(rows.front())]>500000) return {};
        if (rows.front()=='Q' && n>=6) {
            const auto split=rows.substr(0,n).find(' ',4);
            if (split<n) originBytes+=n-split-1;
        }
        rows.remove_prefix(n+1);
    }
    std::vector<std::string> sources, threatSources;
    auto rules=std::make_shared<DownloadedRules>();
    rules->blockedHosts.reserve(counts['B']);
    rules->hiddenElements.reserve(counts['H']);
    rules->blockedPaths.reserve(counts['P']);
    rules->networkRules.reserve(counts['N']);
    rules->origins.reserve(counts['Q'],originBytes);
    auto base=bytes.get();
    constexpr std::size_t chunk=256*1024;
    while (!rest.empty()) {
        while (rest.data()-base>=static_cast<std::ptrdiff_t>(chunk)) {
            VirtualFree(base,chunk,MEM_DECOMMIT);
            base+=chunk;
        }
        auto line=pop();
        if (line.size() < 4 || line[1] != ' ') return {};
        const std::string_view value = std::string_view(line).substr(2);
        if (line[0] == 'U' || line[0] == 'V') {
            auto& entries = line[0] == 'U' ? sources : threatSources;
            if (!parse_https_endpoint(value) || entries.size() >= 12) return {};
            entries.emplace_back(value);
            rules->sourceNames.push_back(source_name(value));
        } else if (line[0] == 'Q') {
            if (value.size() < 5 || std::string_view("ABDEPT").find(value[0]) == value.npos || value[1] != ' ') return {};
            const auto next = value.find(' ', 2);
            if (next == value.npos) return {};
            unsigned source{};
            const auto [end, err] = std::from_chars(value.data() + 2, value.data() + next, source);
            if (err != std::errc{} || end != value.data() + next || source >= rules->sourceNames.size() ||
                next + 1 == value.size() || value.size() > 1300) return {};
            rules->origins.add(value[0],value.substr(next+1),source);
        } else if (line[0] == 'N') {
            const auto split = value.find(' ');
            if (split == value.npos) return {};
            unsigned source{};
            const auto [end, err] = std::from_chars(value.data(), value.data() + split, source);
            if (err != std::errc{} || end != value.data() + split || source >= rules->sourceNames.size() ||
                !import_network_rule(value.substr(split + 1), source, rules->networkRules)) return {};
        } else if (line[0] == 'C') {
            const auto count = rules->scopedElements.size();
            import_elements(value, *rules);
            if (rules->scopedElements.size() == count) return {};
        } else if (line[0] == 'A' || line[0] == 'B' || line[0] == 'D') {
            if (!usable_host(value)) return {};
            (line[0] == 'A' ? rules->allowedHosts : line[0] == 'D' ? rules->dangerHosts : rules->blockedHosts).emplace_back(value);
        } else if (line[0] == 'T') {
            const auto space = value.find(' ');
            if (space == value.npos || !usable_host(value.substr(0, space))) return {};
            const auto target = value.substr(space + 1);
            if (!target.starts_with('/') || target.size() > 1024 ||
                !std::ranges::all_of(target, [](unsigned char c) { return c > 32 && c < 127 && c != '\\' && c != '#'; })) return {};
            rules->dangerUrls.push_back({std::string(value.substr(0, space)), std::string(target)});
        } else if (line[0] == 'P' || line[0] == 'E') {
            const auto space = value.find(' ');
            if (space == value.npos || !usable_host(value.substr(0, space)) ||
                !usable_path(value.substr(space + 1))) return {};
            (line[0] == 'P' ? rules->blockedPaths : rules->allowedPaths).push_back({
                std::string(value.substr(0, space)), std::string(value.substr(space + 1))
            });
        } else if (line[0] == 'H' || line[0] == 'S') {
            const auto space = value.find(' ');
            if (space == value.npos || (space && !usable_host(value.substr(0, space)))) return {};
            const auto selector = value.substr(space + 1);
            const bool pageException = line[0] == 'S' && space &&
                (selector == "!all" || selector == "!generic" || selector == "!specific");
            if (!pageException && !usable_selector(selector)) return {};
            (line[0] == 'H' ? rules->hiddenElements : rules->shownElements).push_back({
                std::string(value.substr(0, space)), std::string(value.substr(space + 1))
            });
        } else {
            return {};
        }
    }
    bytes.reset();
    sort_filter_rules(*rules);
    last=Snapshot{basic.ChangeTime.QuadPart,info,rules,std::move(sources),std::move(threatSources),
        {rules->blockedHosts.size(),rules->hiddenElements.size(),rules->dangerHosts.size()+rules->dangerUrls.size()}};
    return result(std::move(rules));
}

RuleCache read_filter_file(const std::filesystem::path& path) {
    return load_filter_file(path,nullptr);
}

FilterSummary filter_summary() {
    FilterSummary summary{};
    load_filter_file(cache_path(),&summary);
    return summary;
}

namespace {
void attach_origins(DownloadedRules& rules, unsigned source, char kind, const auto& entries, std::size_t first) {
    for (auto i = first; i < entries.size(); ++i) {
        if constexpr (std::is_same_v<typename std::decay_t<decltype(entries)>::value_type, PathRule>) {
            rules.origins.add(kind, entries[i].host + ' ' + entries[i].pathPrefix, source);
        } else {
            rules.origins.add(kind, entries[i], source);
        }
    }
}

NetworkResult compile_subscriptions(const NetworkSettings& feeds,
                                    const std::shared_ptr<DownloadedRules>& rules, HANDLE stop) {
    if (stopped(stop)) return NetworkResult::unreachable;
    const HttpHandle session(WinHttpOpen(L"FW3 Guard filter subscriptions", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 3000, 3000, 3000, 3000)) return NetworkResult::unreachable;
    for (const auto& feed : feeds.filters) {
        const auto text = download(session.get(), feed, stop);
        if (!text) return NetworkResult::unreachable;
        const auto hosts = rules->blockedHosts.size();
        const auto paths = rules->blockedPaths.size();
        const auto allowedHosts = rules->allowedHosts.size();
        const auto allowedPaths = rules->allowedPaths.size();
        const auto source = static_cast<unsigned>(rules->sourceNames.size());
        rules->sourceNames.push_back(source_name(feed));
        const auto count = hosts + paths + allowedHosts + allowedPaths + rules->hiddenElements.size() +
            rules->networkRules.size() + rules->scopedElements.size();
        import_filter_feed(*text, *rules, source);
        attach_origins(*rules, source, 'B', rules->blockedHosts, hosts);
        attach_origins(*rules, source, 'P', rules->blockedPaths, paths);
        attach_origins(*rules, source, 'A', rules->allowedHosts, allowedHosts);
        attach_origins(*rules, source, 'E', rules->allowedPaths, allowedPaths);
        if (rules->blockedHosts.size() + rules->blockedPaths.size() + rules->allowedHosts.size() + rules->allowedPaths.size() +
            rules->hiddenElements.size() + rules->networkRules.size() + rules->scopedElements.size() == count) return NetworkResult::invalid;
    }
    for (const auto& feed : feeds.threats) {
        const auto text = download(session.get(), feed, stop);
        if (!text) return NetworkResult::unreachable;
        const auto hosts = rules->dangerHosts.size();
        const auto urls = rules->dangerUrls.size();
        const auto source = static_cast<unsigned>(rules->sourceNames.size());
        rules->sourceNames.push_back(source_name(feed));
        const auto count = rules->dangerHosts.size() + rules->dangerUrls.size();
        import_threat_feed(*text, *rules);
        attach_origins(*rules, source, 'D', rules->dangerHosts, hosts);
        attach_origins(*rules, source, 'T', rules->dangerUrls, urls);
        if (rules->dangerHosts.size() + rules->dangerUrls.size() == count) return NetworkResult::invalid;
    }
    sort_filter_rules(*rules);
    if (FilterPolicy({}, {}, true, rules, true).proxy_auto_config(65535).size() >= maxPacBytes - 16384) return NetworkResult::tooLarge;
    return NetworkResult::ok;
}
} // namespace

bool update_filter_cache(HANDLE stop) {
    const auto rules = std::make_shared<DownloadedRules>();
    const auto feeds = read_network_settings();
    if (compile_subscriptions(feeds, rules, stop) != NetworkResult::ok) return false;
    const auto current = read_network_settings();
    if (feeds.filters != current.filters || feeds.threats != current.threats) return false;
    return publish_cache(cache_path(), *rules, feeds, stop);
}

NetworkResult change_filter_subscriptions(NetworkList list, NetworkChange change, std::string_view value) {
    const auto rules = std::make_shared<DownloadedRules>();
    NetworkSettings desired;
    const auto result = change_network_settings(list, change, value, [&](const auto& feeds) {
        desired = feeds;
        return compile_subscriptions(feeds, rules, nullptr);
    });
    if (result != NetworkResult::ok) return result;
    const auto current = read_network_settings();
    if (current.filters != desired.filters || current.threats != desired.threats ||
        !publish_cache(cache_path(), *rules, desired, nullptr)) {
        return NetworkResult::cacheFailed;
    }
    return NetworkResult::ok;
}

} // namespace fw3::guard
