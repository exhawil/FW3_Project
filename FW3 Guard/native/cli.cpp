#include "cloudflare_dns.hpp"
#include "app_ports.hpp"
#include "ai_detection.hpp"
#include <filesystem>
#include "filter_policy.hpp"
#include "gui_messages.hpp"
#include "host_name.hpp"
#include "inspection_identity.hpp"
#include "kakao_banner.hpp"
#include "loopback_proxy.hpp"
#include "preferences.hpp"
#include "network_settings.hpp"
#include "protection.hpp"
#include "startup.hpp"
#include "windows_proxy.hpp"
#include <shellapi.h>
#include <sstream>
#include "proxy_journal.hpp"
#include "activity.hpp"
#include "../../FW3 UI_Core/Fw3Cli.hpp"

#include <charconv>
#include <iostream>
#include <memory>
#include <string_view>

namespace {

void help(std::ostream& output) {
    output << "FW3 Guard\n"
              "  fw3guard activity status|on|alerts|off  (session-only metadata, alerts enable tray notices)\n"
              "  fw3guard activity report [HOST]  (JSON, exact host)\n"
              "  fw3guard activity leftovers PRODUCT  (SystemInfo scan)\n"
              "  fw3guard activity vote ID allow|block|reset  (net two votes apply, reset all via vote all reset)\n"
              "  fw3guard activity audit ID  (SystemInfo file signature and SHA256, admin)\n"
              "  fw3guard activity preview HOST  (show fields that would be shared, no transfer)\n"
              "  fw3guard activity share HOST DEVICE_KEY IPv4|relay --yes  (send limited JSON via Transfer)\n"
              "  fw3guard telemetry status|on|off\n"
              "  fw3guard --help\n"
              "  fw3guard ai status|on|off|list|extension|learning|train\n"
              "  fw3guard ai ad|normal|reset ID  (reset all clears feedback)\n"
              "  fw3guard check HOST\n"
              "  fw3guard filters status\n"
              "  fw3guard filters update\n"
              "  fw3guard filters check-path HOST PATH\n"
              "  fw3guard filters elements HOST\n"
              "  fw3guard filters catalog|list|add URL|remove URL|reset\n"
              "  fw3guard threats catalog|list|add URL|remove URL|update|reset\n"
              "  fw3guard dpi status|on|off\n"
              "  fw3guard detection status|on|off\n"
              "  fw3guard kakao-banner status|on|off\n"
              "  fw3guard allowlist list|status|on|off\n"
              "  fw3guard allowlist inspected\n"
              "  fw3guard allowlist inspect|restore DOMAIN\n"
              "  fw3guard inspection-exceptions list|add HOST EXE_PATH|remove HOST EXE_PATH\n"
              "  fw3guard request-exceptions list|add URL|remove URL\n"
              "  fw3guard history [--apps]\n"
              "  fw3guard youtube ads|hide-shorts status|on|off\n"
              "  fw3guard compatibility status|on|off\n"
              "  fw3guard acceleration status|on|off|clear|dns|full\n"
              "  fw3guard traffic [watch SECONDS]\n"
              "  fw3guard requests [watch SECONDS]\n"
              "  fw3guard exceptions list|add HOST|remove HOST\n"
              "  fw3guard exceptions add-domain DOMAIN|remove-domain DOMAIN\n"
              "    Domain exceptions cover the domain and all subdomains; list marks them with *.\n"
              "  fw3guard apps list|standard|domains|bypass|blocked [EXE_PATH] (blocked changes require elevation)\n"
              "  fw3guard ports list [--all]\n"
              "  fw3guard ports block|unblock TCP|UDP PORT EXE_PATH (elevated)\n"
              "  fw3guard ports clear (elevated if any rules exist)\n"
              "  fw3guard dns fallback [CONFIGURED_DOH_URL|off]\n"
              "  fw3guard dns list|add URL|remove URL|select URL|test [URL]|reset\n"
              "  fw3guard status --json\n"
              "  fw3guard settings --json  (read six network switches)\n"
              "  fw3guard start [ALLOWED_HOSTS|- [HOST PATH_PREFIX CERT_THUMBPRINT]]\n"
              "  fw3guard startup protection|windows status|on|off\n"
              "  fw3guard stop\n"
              "  fw3guard cert issue HOST\n"
              "  fw3guard cert issue-root\n"
              "  fw3guard cert remove CERT_THUMBPRINT\n"
              "  fw3guard resolve HOST [A|AAAA]\n"
              "  fw3guard serve [PORT]\n"
              "  fw3guard serve-inspect HOST PATH_PREFIX CERT_THUMBPRINT\n"
              "  fw3guard start ALLOWED_HOSTS|- * - ROOT_THUMBPRINT\n";
}

int protection_result(fw3::guard::ProtectionResult result) {
    using fw3::guard::ProtectionResult;
    switch (result) {
        case ProtectionResult::ok:
        case ProtectionResult::active: return 0;
        case ProtectionResult::proxyConflict: std::cerr << "An existing Windows proxy is active.\n"; return 3;
        case ProtectionResult::recoveryFailed: std::cerr << "Windows proxy recovery failed.\n"; return 4;
        case ProtectionResult::invalidSettings: std::cerr << "Invalid protection settings.\n"; return 2;
        case ProtectionResult::untrustedCertificate: std::cerr << "The configured HTTPS inspection certificate is not trusted.\n"; return 5;
        default: std::cerr << "FW3 Guard could not start.\n"; return 1;
    }
}

int port_result(fw3::guard::PortResult result) {
    using fw3::guard::PortResult;
    switch (result) {
        case PortResult::ok: break;
        case PortResult::invalid: std::cerr << "Specify TCP or UDP, a port number and an absolute executable path.\n"; break;
        case PortResult::adminRequired: std::cerr << "Run this command as administrator to change FW3 Guard firewall rules.\n"; break;
        case PortResult::cancelled: std::cerr << "Administrator approval was cancelled.\n"; break;
        case PortResult::unavailable: std::cerr << "Could not read or change Windows Firewall rules.\n"; break;
        case PortResult::conflict: std::cerr << "A conflicting Windows Firewall rule already exists.\n"; break;
        case PortResult::policyOverride: std::cerr << "The current Windows Firewall profiles cannot apply this local rule.\n"; break;
        case PortResult::stale: std::cerr << "The executable no longer has this externally bound port. Refresh the list.\n"; break;
    }
    return static_cast<int>(result);
}

std::string port_field(std::wstring field) {
    for (auto& character : field) if (character < L' ') character = L' ';
    const auto length = static_cast<int>(field.size());
    if (!length) return {};
    const auto bytes = WideCharToMultiByte(CP_UTF8, 0, field.data(), length, nullptr, 0, nullptr, nullptr);
    std::string output(static_cast<std::size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, field.data(), length, output.data(), bytes, nullptr, nullptr);
    return output;
}

int ports_command() {
    using namespace fw3::guard;
    int count{};
    const auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::unique_ptr<void, decltype(&LocalFree)> storage(argv, LocalFree);
    if (!argv || count < 3) { help(std::cerr); return 1; }
    const std::wstring_view action(argv[2]);
    if (action == L"list" && (count == 3 || (count == 4 && std::wstring_view(argv[3]) == L"--all"))) {
        const auto view = read_app_ports(count == 4);
        for (const auto& row : view.entries) {
            std::cout << (row.protocol == PortProtocol::tcp ? "TCP" : "UDP") << '\t' << row.port << '\t';
            for (std::size_t i = 0; i < row.pids.size(); ++i) std::cout << (i ? "," : "") << row.pids[i];
            std::cout << '\t' << (row.addresses.empty() ? "closed" : row.external ? "network" : "loopback") << '\t';
            for (std::size_t i = 0; i < row.addresses.size(); ++i) std::cout << (i ? "," : "") << port_field(row.addresses[i]);
            std::cout << '\t' << (!view.rulesReadable ? "unknown" : !row.blocked ? "off" : view.policyApplies ? "on" : "policy")
                      << '\t' << port_field(row.appName) << '\t' << port_field(row.processName) << '\t' << port_field(row.path) << '\n';
        }
        if (!view.endpointsReadable) std::cerr << "Some Windows endpoint tables could not be read.\n";
        if (!view.rulesReadable) std::cerr << "Windows Firewall rule status could not be read.\n";
        return view.endpointsReadable && view.rulesReadable ? 0 : static_cast<int>(PortResult::unavailable);
    }
    if (action == L"clear" && count == 3) return port_result(clear_app_port_blocks());
    if ((action == L"block" || action == L"unblock") && count == 6) {
        const std::wstring_view protocol(argv[3]), value(argv[4]);
        unsigned port = 0;
        if ((protocol != L"TCP" && protocol != L"UDP") || value.empty() || value.size() > 5)
            return port_result(PortResult::invalid);
        for (const auto character : value) {
            if (character < L'0' || character > L'9') return port_result(PortResult::invalid);
            port = port * 10 + static_cast<unsigned>(character - L'0');
        }
        if (!port || port > 65535) return port_result(PortResult::invalid);
        return port_result(set_app_port_block(argv[5], protocol == L"TCP" ? PortProtocol::tcp : PortProtocol::udp,
                                              static_cast<std::uint16_t>(port), action == L"block"));
    }
    help(std::cerr);
    return 1;
}

const char* network_error(fw3::guard::NetworkResult result) {
    using fw3::guard::NetworkResult;
    switch (result) {
        case NetworkResult::invalid: return "Enter a supported HTTPS endpoint or valid filter list.";
        case NetworkResult::duplicate: return "The endpoint is already in the list.";
        case NetworkResult::missing: return "Endpoint not found.";
        case NetworkResult::limit: return "List limit reached or at least one DNS resolver is required.";
        case NetworkResult::unreachable: return "The endpoint could not be reached. Existing settings were kept.";
        case NetworkResult::tooLarge: return "The combined domain rules exceed the browser PAC size limit.";
        case NetworkResult::cacheFailed: return "Settings saved, but new rules could not be activated.";
        default: return "Could not save settings.";
    }
}

#include "activity_cli.inc"
} // namespace

int main(int argc, char* argv[]) {
    using namespace fw3::guard;
    if (argc>=2 && std::string_view(argv[1])=="activity") return activity_command(argc,argv);
    if (argc==3 && std::string_view(argv[1])=="telemetry") {
        const std::string_view action=argv[2];
        if (action=="status") {std::cout<<(read_network_settings().telemetry?"on":"off")<<'\n';return 0;}
        if (action!="on" && action!="off") return 2;
        if (!set_telemetry(action=="on")) return 1;
        notify_activity();return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "settings" && std::string_view(argv[2]) == "--json") {
        const auto settings = read_network_settings();
        std::cout << std::boolalpha
                  << "{\"dpi\":" << settings.dpiProtection
                  << ",\"detection\":" << settings.defuseDetectors
                  << ",\"compatibility\":" << settings.autoCompatibility
                  << ",\"allowlist\":" << settings.defaultAllowedSites
                  << ",\"youtube\":{\"ads\":" << settings.youtube.ads
                  << ",\"hideShorts\":" << settings.youtube.hideShorts << "}}\n";
        if (!std::cout.flush()) {
            std::cerr << "Cannot write Guard settings.\n";
            return 1;
        }
        return 0;
    }
    if (argc>=3 && std::string_view(argv[1])=="ai") {
        namespace det=fw3::guard::detection;
        const std::string_view action=argv[2];
        if (argc==3 && (action=="learning" || action=="train")) {
            const auto report=det::learning(action=="train");
            if (!report.valid) { std::cerr<<"Check the FW3 Guard AI installation and learning database.\n"; return 1; }
            std::cout<<"personal="<<report.personal<<" total="<<report.total<<" ads="<<report.ads
                     <<" normal="<<report.total-report.ads<<" pending="<<report.pending<<" last="<<report.last<<"\n";
            return 0;
        }
        if (argc==3 && action=="extension") {
            auto folder=det::extension_folder();
            if (folder.empty()) { std::cerr << "Repair the FW3 Guard installation to restore the extension.\n"; return 1; }
            auto utf8=std::filesystem::path(folder).u8string();
            std::cout.write(reinterpret_cast<const char*>(utf8.data()),utf8.size()) << '\n';
            return 0;
        }
        if (argc==3 && (action=="status" || action=="list")) {
            const auto state=det::snapshot(action=="status");
            if (action=="status") {
                const auto status=state.status==det::Status::ready?"ready":state.status==det::Status::starting?"starting":
                    state.status==det::Status::failed?"unavailable":"stopped";
                std::cout<<"installed="<<state.installed<<" enabled="<<state.enabled<<" npu="<<(state.cpu?"unavailable":status)
                         <<" scans="<<state.scans<<" cacheHits="<<state.hits
                         <<" backend="<<(state.status!=det::Status::ready?"none":state.cpu?"cpu":"npu")
                         <<" status="<<status<<"\n";
            } else for(const auto& r:state.rows) {
                std::cout<<r.id<<'\t'<<r.score/10.0<<"%\t"<<r.site<<'\t'<<r.host<<'/'<<r.file<<'\t'
                         <<r.width<<'x'<<r.height<<'\t'<<(r.html?"html":"image")<<'\t'
                         <<(r.choice==det::Choice::ad?"ad":r.choice==det::Choice::normal?"normal":"detect")<<'\n';
            }
            return 0;
        }
        if (argc==3 && (action=="on" || action=="off")) {
            if(det::enable(action=="on")) return 0;
            std::cerr<<"Check the FW3 Guard installation and data folder.\n";
            return 1;
        }
        if (argc==4 && (action=="ad" || action=="normal" || action=="reset")) {
            if(det::feedback(argv[3],action=="ad"?det::Choice::ad:action=="normal"?det::Choice::normal:det::Choice::reset)) return 0;
            std::cerr<<"Unknown image ID or unable to save feedback.\n";
            return 1;
        }
        std::cerr<<"Invalid AI command. See --help.\n";
        return 2;
    }
    if (argc == 3 && std::string_view(argv[1]) == "kakao-banner") {
        const std::string_view action(argv[2]);
        if (action == "status") {
            std::cout << (kakao_banner_enabled() ? "on\n" : "off\n");
            return 0;
        }
        if (action == "on" || action == "off") {
            if (set_kakao_banner_enabled(action == "on")) return 0;
            std::cerr << "Could not save the KakaoTalk banner setting.\n";
            return 1;
        }
    }
    if (argc>=3 && std::string_view(argv[1])=="apps") {
        const std::string_view action(argv[2]);
        if (argc==3 && action=="list") {
            const auto settings=read_network_settings();
            for (const auto& app:settings.apps)
                std::cout<<app_mode_name(app.mode)<<'\t'<<port_field(app.executable)<<'\n';
            return 0;
        }
        int count{};
        auto args=CommandLineToArgvW(GetCommandLineW(),&count);
        const std::unique_ptr<void,decltype(&LocalFree)> storage(args,LocalFree);
        if (!args || count!=4) return 2;
        if (action=="firewall-on" || action=="firewall-off")
            return port_result(app_firewall(args[3],action=="firewall-on"));
        for (auto mode:{AppMode::standard,AppMode::domains,AppMode::bypass,AppMode::blocked}) {
            if (action!=app_mode_name(mode)) continue;
            const auto result=apply_app_mode(nullptr,args[3],mode);
            if (result==PortResult::ok) notify_filter_cache();
            return port_result(result);
        }
        return 2;
    }
    if (argc >= 2 && std::string_view(argv[1]) == "ports") return ports_command();
    if (argc == 2 && std::string_view(argv[1]) == "--close-ui") {
        const auto window = FindWindowW(dashboardWindowClass, nullptr);
        if (!window) return 0;
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        const auto process = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (!process) return IsWindow(window) ? 1 : 0;
        const bool closed = PostMessageW(window, closeDashboard, 0, 0) &&
            WaitForSingleObject(process, 15000) == WAIT_OBJECT_0;
        CloseHandle(process);
        if (!closed) std::cerr << "FW3 Guard dashboard did not close.\n";
        return closed ? 0 : 1;
    }
    if (argc == 6 && std::string_view(argv[1]) == "--worker") {
        try {
            return protection_result(run_protection_worker({argv[2], argv[3], argv[4], argv[5]}));
        } catch (const std::exception&) {
            return 1;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "--watch") {
        unsigned long pid = 0;
        const std::string_view text(argv[2]);
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), pid);
        if (error != std::errc{} || end != text.data() + text.size() || pid == 0) return 2;
        return protection_result(watch_protection(pid));
    }
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        help(std::cout);
        return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "startup") {
        const std::string_view setting(argv[2]), action(argv[3]);
        if (setting != "protection" && setting != "windows") {
            std::cerr << "Choose protection or windows.\n";
            return 2;
        }
        if (action == "status") {
            const auto enabled = setting == "protection" ? std::optional(automatic_protection_enabled()) : windows_startup_enabled();
            if (!enabled.has_value()) {
                std::cerr << "Could not read Windows startup registration.\n";
                return 1;
            }
            std::cout << (*enabled ? "on" : "off") << '\n';
            return 0;
        }
        if (action == "on" || action == "off") {
            const bool enabled = action == "on";
            const bool saved = setting == "protection" ? set_automatic_protection(enabled) : set_windows_startup(enabled);
            if (saved) return 0;
            std::cerr << "Could not save the startup setting.\n";
            return 1;
        }
    }
    if ((argc == 2 || (argc == 3 && std::string_view(argv[2]) == "--apps")) && std::string_view(argv[1]) == "history") {
        for (const auto& row : recent_blocks()) {
            std::cout << row.time << '\t' << row.host << '\t' << static_cast<unsigned>(row.reason) << '\t'
                      << row.source << '\t' << row.hits;
            if (argc == 3) std::cout << '\t' << port_field(std::wstring(row.app_name()));
            std::cout << '\n';
        }
        return 0;
    }
    if (argc==3 && std::string_view(argv[1])=="acceleration") {
        const std::string_view action(argv[2]);
        if (action=="status") {
            const auto s=traffic_stats();
            const auto settings=read_network_settings();
            std::cout<<"enabled="<<settings.acceleration<<" tls="<<(settings.acceleration && settings.tlsPreparation)<<" requests="<<s.requests
                <<" hits="<<s.hits<<" stored="<<s.stored<<" reusedBodyBytes="<<s.saved
                <<" removedBytes="<<s.removed<<" deliveredBytes="<<s.bytes<<" blocked="<<s.blocked<<" failures="<<s.failures
                <<" scanned="<<s.scanned<<" infected="<<s.infected<<" scanErrors="<<s.scanErrors<<" scanSkipped="<<s.scanSkipped
                <<" merged="<<s.merged<<" http2="<<s.http2<<" h2Overlap="<<s.overlap
                <<" dnsSwitches="<<s.dnsSwitches<<" dnsBackup="<<s.dnsBackup
                <<" dnsQueries="<<s.dnsQueries<<" dnsHits="<<s.dnsHits<<" dnsJoined="<<s.joined
                <<" dnsRefreshed="<<s.refreshed<<" dnsPrefetched="<<s.prefetched
                <<" tlsPrepared="<<s.tlsPrepared<<" tlsReused="<<s.tlsReused
                <<" clientReused="<<s.clientReuse<<" earlyBodies="<<s.early<<" headPlanHits="<<s.plans
                <<" decisionHits="<<s.decisions<<" skippedWarmups="<<s.skipped<<'\n';
            return 0;
        }
        if (action=="dns" || action=="full") {
            if (!set_tls_preparation(action=="full")) return 1;
        } else if (action!="clear") {
            if (action!="on" && action!="off") return 2;
            if (!set_acceleration(action=="on")) return 1;
        }
        notify_filter_cache();
        return 0;
    }
    const bool traffic=argc>=2 && std::string_view(argv[1])=="traffic";
    if ((argc == 2 || argc == 4) && (traffic || std::string_view(argv[1]) == "requests")) {
        unsigned seconds = 0;
        if (argc == 4) {
            const std::string_view value(argv[3]);
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), seconds);
            if (std::string_view(argv[2]) != "watch" || error != std::errc{} || end != value.data() + value.size() ||
                !seconds || seconds > 3600) return 2;
        }
        const auto deadline = GetTickCount64() + static_cast<std::uint64_t>(seconds) * 1000;
        std::uint64_t lastId = 0;
        RequestLogCursor cursor;
        for (;;) {
            const auto generation = cursor.generation;
            if (const auto rows = read_request_log(seconds != 0, &cursor)) {
                if (generation != cursor.generation) lastId = 0;
                for (auto row = rows->rbegin(); row != rows->rend(); ++row) {
                    if (row->id <= lastId) continue;
                    std::cout << row->time << '\t' << (row->reason == BlockReason::none || row->reason == BlockReason::siteDenied ? "pass" : "block") << '\t'
                              << (row->secure ? "https://" : "http://") << row->host << row->target << '\t'
                              << row->source << '\t' << row->rule;
                    if (traffic) std::cout<<'\t'<<port_field(row->app)<<'\t'<<row->elapsedMs<<"ms\t"
                        <<row->upstreamMs<<"ms\t"<<row->bytes<<"B";
                    std::cout<<'\n';
                    lastId = row->id;
                }
                std::cout.flush();
            }
            if (GetTickCount64() >= deadline) break;
            Sleep(200);
        }
        return 0;
    }
    if (argc >= 3 && std::string_view(argv[1]) == "exceptions") {
        const std::string_view operation(argv[2]);
        if (argc == 3 && operation == "list") {
            for (const auto& host : quick_exceptions()) std::cout << host << '\n';
            return 0;
        }
        const bool domain = operation == "add-domain" || operation == "remove-domain";
        if (argc == 4 && (domain || operation == "add" || operation == "remove")) {
            const std::string_view input(argv[3]);
            const auto exception = domain && !input.starts_with(domainExceptionPrefix) ?
                std::string(domainExceptionPrefix) + argv[3] : std::string(argv[3]);
            if (!set_quick_exception(exception, operation == "add" || operation == "add-domain")) {
                std::cerr << "Could not save the site exception. Use a hostname and check that the exception list is not full.\n";
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
    }
    if (argc >= 3 && std::string_view(argv[1]) == "allowlist") {
        const std::string_view action(argv[2]);
        if (argc == 4 && (action == "inspect" || action == "restore")) {
            const auto result = set_domain_inspection(argv[3], action == "inspect");
            if (result != NetworkResult::ok) {
                std::cerr << (result == NetworkResult::invalid ? "Enter a valid domain." : network_error(result)) << '\n';
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
        if (argc == 3 && action == "inspected") {
            for (const auto& domain : read_network_settings().inspectedDomains) std::cout << domain << '\n';
            return 0;
        }
        if (argc == 3 && action == "list") {
            for (const auto& site : default_allowed_sites()) std::cout << site.domain << '\n';
            return 0;
        }
        if (argc == 3 && action == "status") {
            std::cout << (read_network_settings().defaultAllowedSites ? "on" : "off") << '\n';
            return 0;
        }
        if (argc == 3 && (action == "on" || action == "off")) {
            if (!set_default_allowed_sites(action == "on")) {
                std::cerr << "Could not save the default allowlist setting.\n";
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
    }
    if (argc >= 3 && std::string_view(argv[1]) == "inspection-exceptions") {
        const std::string_view action(argv[2]);
        if (argc == 3 && action == "list") {
            for (const auto& rule : read_network_settings().appInspectionExceptions) {
                std::cout << rule.host << '\t' << port_field(rule.executable) << '\n';
            }
            return 0;
        }
        if (argc == 5 && (action == "add" || action == "remove")) {
            int count = 0;
            auto args = CommandLineToArgvW(GetCommandLineW(), &count);
            const std::unique_ptr<void, decltype(&LocalFree)> release(args, LocalFree);
            if (!args || count != argc) return 1;
            const auto result = change_app_inspection_exception(argv[3], args[4], action == "add");
            if (result != NetworkResult::ok) {
                std::cerr << (result == NetworkResult::invalid ?
                    "Enter a hostname (or *.domain) and an absolute .exe path." : network_error(result)) << '\n';
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
    }
    if (argc >= 3 && std::string_view(argv[1]) == "request-exceptions") {
        const std::string_view action(argv[2]);
        if (argc == 3 && action == "list") {
            for (const auto& rule : read_network_settings().requestInspectionExceptions) {
                std::cout << inspection_request_url(rule) << '\n';
            }
            return 0;
        }
        if (argc == 4 && (action == "add" || action == "remove")) {
            const auto result = change_request_inspection_exception(argv[3], action == "add");
            if (result != NetworkResult::ok) {
                std::cerr << (result == NetworkResult::invalid ?
                    "Enter an HTTP(S) URL with an exact path and no query or fragment." : network_error(result)) << '\n';
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
    }
    if (argc == 4 && std::string_view(argv[1]) == "youtube") {
        const std::string_view key(argv[2]), action(argv[3]);
        if (key != "ads" && key != "hide-shorts") { std::cerr << "Expected ads or hide-shorts.\n"; return 2; }
        if (action == "status") {
            const auto options = read_network_settings().youtube;
            std::cout << ((key == "ads" ? options.ads : options.hideShorts) ? "on\n" : "off\n");
            return 0;
        }
        if (action != "on" && action != "off") { std::cerr << "Expected on, off or status.\n"; return 2; }
        if (!set_youtube_option(key == "ads" ? YouTubeSetting::ads : YouTubeSetting::hideShorts, action == "on")) {
            std::cerr << "Could not save YouTube settings.\n";
            return 1;
        }
        notify_filter_cache();
        return 0;
    }
    if (argc == 3 && (std::string_view(argv[1]) == "detection" || std::string_view(argv[1]) == "dpi" ||
                      std::string_view(argv[1]) == "compatibility")) {
        const bool compat = std::string_view(argv[1]) == "compatibility";
        const bool dpi = std::string_view(argv[1]) == "dpi";
        const std::string_view action(argv[2]);
        if (action == "status") {
            std::cout << ((compat ? read_network_settings().autoCompatibility : dpi ? read_network_settings().dpiProtection : read_network_settings().defuseDetectors) ? "on" : "off") << '\n';
            return 0;
        }
        if (action == "on" || action == "off") {
            if (!(compat ? set_auto_compatibility : dpi ? set_dpi_protection : set_adblock_detection_guard)(action == "on")) {
                std::cerr << "Could not save network settings.\n";
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
    }
    if (argc>=3 && std::string_view(argv[1])=="dns" && std::string_view(argv[2])=="fallback") {
        if (argc==3) {
            const auto settings=read_network_settings();
            std::cout<<(settings.backupResolver.empty()?"off":settings.backupResolver)<<'\n';
            return 0;
        }
        if (argc!=4) return 2;
        if (!set_backup_resolver(std::string_view(argv[3])=="off"?"":argv[3])) {
            std::cerr<<"Select a configured secondary DoH endpoint distinct from the primary.\n";
            return 1;
        }
        notify_filter_cache();
        return 0;
    }
    if (argc >= 3 && (std::string_view(argv[1]) == "dns" || std::string_view(argv[1]) == "filters" ||
                      std::string_view(argv[1]) == "threats")) {
        const auto group = std::string_view(argv[1]);
        const auto list = group == "dns" ? NetworkList::dns : group == "threats" ? NetworkList::threats : NetworkList::filters;
        const std::string_view action(argv[2]);
        if (argc == 3 && list != NetworkList::dns && action == "catalog") {
            for (const auto& preset : list == NetworkList::threats ? threat_catalog() : filter_catalog()) {
                std::cout << preset.title << '\t' << preset.url << '\n';
            }
            return 0;
        }
        if (argc == 3 && list == NetworkList::threats && action == "update") {
            if (!update_filter_cache()) {
                std::cerr << "Could not update threat subscriptions; last verified rules were kept.\n";
                return 1;
            }
            notify_filter_cache();
            std::cout << "Threat subscriptions updated.\n";
            return 0;
        }
        if (argc == 3 && action == "list") {
            const auto settings = read_network_settings();
            for (const auto& url : list == NetworkList::dns ? settings.resolvers :
                                   list == NetworkList::threats ? settings.threats : settings.filters) {
                if (list == NetworkList::dns) std::cout << (url == settings.activeResolver ? "active\t" : "saved\t");
                std::cout << url << '\n';
            }
            return 0;
        }
        if ((argc == 3 || argc == 4) && list == NetworkList::dns && action == "test") {
            const auto endpoint = argc == 4 ? std::string(argv[3]) : read_network_settings().activeResolver;
            const auto result = CloudflareDns(endpoint).resolve("example.com", DnsRecordType::ipv4);
            if (result.status == DnsStatus::resolved) {
                for (const auto& address : result.addresses) std::cout << address << '\n';
                return 0;
            }
            std::cerr << "DoH lookup failed.\n";
            return 1;
        }
        std::optional<NetworkChange> change;
        if (argc == 4 && action == "add") change = NetworkChange::add;
        if (argc == 4 && action == "remove") change = NetworkChange::remove;
        if (argc == 4 && list == NetworkList::dns && action == "select") change = NetworkChange::select;
        if (argc == 3 && action == "reset") change = NetworkChange::reset;
        if (change) {
            const auto value = argc == 4 ? std::string_view(argv[3]) : std::string_view{};
            const auto result = list != NetworkList::dns ? change_filter_subscriptions(list, *change, value) :
                change_network_settings(list, *change, value);
            if (result != NetworkResult::ok) {
                std::cerr << network_error(result) << '\n';
                return 1;
            }
            notify_filter_cache();
            return 0;
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "check") {
        const auto policy = FilterPolicy({}, {}, true, read_filter_cache().rules).with_quick_exceptions(quick_exceptions());
        std::cout << (policy.connect_action(argv[2]) == ConnectAction::block ? "block" : "allow") << '\n';
        return 0;
    }
    if (argc >= 3 && std::string_view(argv[1]) == "filters") {
        const std::string_view command(argv[2]);
        if (argc == 3 && command == "update") {
            if (!update_filter_cache()) {
                std::cerr << "Could not update subscriptions; last verified filters were kept.\n";
                return 1;
            }
            notify_filter_cache();
            std::cout << "Filter subscriptions updated.\n";
            return 0;
        }
        if (argc == 3 && command == "status") {
            const auto cache = read_filter_cache();
            const auto& rules = cache.rules;
            std::cout << std::boolalpha << "{\"available\":" << static_cast<bool>(rules)
                      << ",\"fresh\":" << (cache.freshFor.count() > 0)
                      << ",\"blockedHosts\":" << (rules ? rules->blockedHosts.size() : 0)
                      << ",\"allowedHosts\":" << (rules ? rules->allowedHosts.size() : 0)
                      << ",\"hiddenElements\":" << (rules ? rules->hiddenElements.size() : 0)
                      << ",\"dangerHosts\":" << (rules ? rules->dangerHosts.size() : 0)
                      << ",\"dangerUrls\":" << (rules ? rules->dangerUrls.size() : 0)
                      << ",\"blockedPaths\":" << (rules ? rules->blockedPaths.size() : 0)
                      << ",\"allowedPaths\":" << (rules ? rules->allowedPaths.size() : 0) << "}\n";
            return 0;
        }
        if (argc == 4 && command == "elements") {
            std::cout << FilterPolicy({}, {}, true, read_filter_cache().rules, true).element_style(argv[3]);
            return 0;
        }
        if (argc == 5 && command == "check-path") {
            try {
                const FilterPolicy policy({}, {{argv[3], {}}}, true, read_filter_cache().rules);
                std::cout << (policy.block_path(argv[3], argv[4]) ? "block" : "allow") << '\n';
                return 0;
            } catch (const std::invalid_argument&) {
                std::cerr << "Invalid host.\n";
                return 2;
            }
        }
    }
    if (argc == 3 && std::string_view(argv[1]) == "status" && std::string_view(argv[2]) == "--json") {
        const auto config = read_windows_proxy();
        if (!config) {
            std::cerr << "Windows proxy configuration could not be read.\n";
            return 1;
        }
        const auto state = protection_status();
        const auto status = state == ProtectionStatus::active ? "active" :
            state == ProtectionStatus::recoveryRequired ? "recoveryRequired" :
            state == ProtectionStatus::inactive ? "inactive" : "unavailable";
        std::cout << std::boolalpha << "{\"protection\":\"" << status << "\""
                  << ",\"manualProxy\":" << config->has_manual_proxy()
                  << ",\"autoConfig\":" << config->has_auto_config()
                  << ",\"autoDetection\":" << config->has_auto_detection() << "}\n";
        return 0;
    }
    if ((argc == 2 || argc == 3 || argc == 6) && std::string_view(argv[1]) == "start") {
        ProtectionSettings settings = argc == 2 ? read_preferences().protection : ProtectionSettings{};
        if (argc >= 3 && std::string_view(argv[2]) != "-") settings.allowedHosts = argv[2];
        if (argc == 6) {
            settings.inspectHost = argv[3];
            if (std::string_view(argv[4]) != "-") settings.pathPrefix = argv[4];
            settings.certificate = argv[5];
        }
        return protection_result(start_protection(settings));
    }
    if (argc == 2 && std::string_view(argv[1]) == "stop") return protection_result(stop_protection());
    if (argc == 2 && std::string_view(argv[1]) == "--uninstall") {
        if (const auto cleared = clear_app_port_blocks(true); cleared != PortResult::ok) return port_result(cleared);
        const auto stopped = stop_protection();
        if (stopped != ProtectionResult::ok) return protection_result(stopped);
        if (!remove_owned_inspection_identities()) return 1;
        if (!set_windows_startup(false)) {
            std::cerr << "Could not remove Windows startup registration.\n";
            return 1;
        }
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "cert" && std::string_view(argv[2]) == "issue-root") {
        if (const auto identity = prepare_inspection_authority(read_preferences().protection.certificate)) {
            std::cout << identity->thumbprint << '\n';
            return 0;
        }
        std::cerr << "Could not issue the HTTPS inspection authority.\n";
        return 1;
    }
    if (argc == 4 && std::string_view(argv[1]) == "cert") {
        const std::string_view operation(argv[2]);
        if (operation == "issue") {
            if (const auto identity = issue_inspection_identity(argv[3])) {
                std::cout << identity->thumbprint << '\n';
                return 0;
            }
            std::cerr << "Could not issue the HTTPS inspection certificate.\n";
            return 1;
        }
        if (operation == "remove") {
            if (protection_status() != ProtectionStatus::inactive) {
                std::cerr << "Stop protection before removing a certificate.\n";
                return 1;
            }
            if (remove_inspection_identity(argv[3])) return 0;
            std::cerr << "Could not remove the FW3 Guard inspection certificate.\n";
            return 1;
        }
    }
    if ((argc == 2 || argc == 3) && std::string_view(argv[1]) == "serve") {
        unsigned port = 0;
        if (argc == 3) {
            const std::string_view text(argv[2]);
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), port);
            if (error != std::errc{} || end != text.data() + text.size() || port > 65535) {
                std::cerr << "Invalid port.\n";
                return 2;
            }
        }
        if (serve_loopback_proxy(static_cast<std::uint16_t>(port), FilterPolicy({}, {}, true, read_filter_cache().rules))) return 0;
        std::cerr << "The loopback proxy could not run.\n";
        return 1;
    }
    if (argc == 5 && std::string_view(argv[1]) == "serve-inspect") {
        try {
            const bool global = std::string_view(argv[2]) == "*";
            const auto paths = global ? std::vector<PathRule>{} : std::vector<PathRule>{{argv[2], argv[3]}};
            if (serve_loopback_proxy(0, FilterPolicy({}, paths, true, read_filter_cache().rules, global), argv[4])) return 0;
            std::cerr << "The loopback proxy could not load the personal certificate or start.\n";
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 2;
        }
        return 1;
    }
    if ((argc == 3 || argc == 4) && std::string_view(argv[1]) == "resolve") {
        const std::string_view type = argc == 4 ? argv[3] : "A";
        if (type == "A" || type == "AAAA") {
            const auto result = CloudflareDns(read_network_settings().activeResolver)
                .resolve(argv[2], type == "A" ? DnsRecordType::ipv4 : DnsRecordType::ipv6);
            if (result.status == DnsStatus::resolved) {
                for (const auto& address : result.addresses) std::cout << address << '\n';
                return 0;
            }
            std::cerr << (result.status == DnsStatus::noAddress
                ? "No address returned by the selected DNS resolver.\n"
                : "DNS lookup failed.\n");
            return result.status == DnsStatus::noAddress ? 3 : 1;
        }
    }
    help(std::cerr);
    return 2;
}
