#define NOMINMAX
#include "connect_request.hpp"
#include "accelerator.hpp"
#include "filtered_head.hpp"
#include "resource_schedule.hpp"
#include "filter_policy.hpp"
#include "host_name.hpp"
#include "proxy_journal.hpp"
#include "youtube_player.hpp"
#include "network_settings.hpp"
#include "adblock_detection.hpp"
#include "dpi.hpp"
#include "browser_compatibility.hpp"
#include "cloudflare_dns.hpp"
#include "activity.hpp"
#include "ai_detection.hpp"

#include <windows.h>
#include <wininet.h>

#include <source_location>
#include <barrier>
#include <thread>
#include <cstdio>
#include <fstream>
#include <cstdlib>

#include "../ai/features.hpp"
using namespace fw3::guard;

namespace {
void require(bool condition, std::source_location source = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "FW3 Guard core test failed at line %u\n", source.line());
        std::exit(1);
    }
}
bool has(std::string_view text, std::string_view item) { return text.find(item) != text.npos; }
}

int main(int argc, char** argv) {
    using namespace std::literals;
    {
        AssetFlight leader,second;
        const CacheKey key{"test",1};
        require(!leader.join(key));
        leader.release();
        require(!second.join(key));
        leader.release();
        second.release();
    }
    {
        namespace fs=std::filesystem;
        const auto dir=fs::temp_directory_path()/("guard-cache-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
        require(fs::create_directory(dir));
        const auto path=dir/L"test.rules";
        auto replace=[&](const char* contents) {
            auto tmp=dir/L"pending";
            std::ofstream(tmp,std::ios::binary)<<"FW3 Guard subscriptions 5\n"<<contents;
            if (!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)) {
                std::fprintf(stderr,"cache replacement error %lu\n",GetLastError());
                require(false);
            }
        };
        replace("B b.test\nB a.test\nB b.test\n");
        auto first=read_filter_file(path).rules;
        require(first && first->blockedHosts==std::vector<std::string>{"a.test","b.test"});
        require(first==read_filter_file(path).rules);
        replace("B x.test\nB a.test\nB x.test\n");
        auto next=read_filter_file(path).rules;
        require(next && first!=next && next->blockedHosts.back()=="x.test");
        replace("B truncated.test");
        require(!read_filter_file(path).rules);
        replace("B INVALID.test\n");
        require(!read_filter_file(path).rules);
        require(fs::remove(path) && !read_filter_file(path).rules && fs::remove(dir));
    }
    if (argc==2 && std::string_view(argv[1])=="--filter-bench") {
        using Clock=std::chrono::steady_clock;
        auto start=Clock::now();
        auto first=read_filter_cache();
        require(first.rules!=nullptr);
        std::printf("cold %.3f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        for (int i=0;i<10;++i) {
            start=Clock::now();
            auto next=read_filter_cache();
            require(next.rules && (first.rules==next.rules || *first.rules==*next.rules));
            std::printf("reload %.3f ms shared=%d\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count(),int(first.rules==next.rules));
        }
        const auto hosts=first.rules->blockedHosts.size();
        std::weak_ptr<const DownloadedRules> weak=first.rules;
        first.rules.reset();
        require(weak.expired());
        start=Clock::now();
        for (int i=0;i<100;++i) require(filter_summary().hosts==hosts);
        std::printf("summary mean %.3f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count()/100);
        return 0;
    }
    {
        OriginIndex origins={{'B',"a",2},{'B',"a",1},{'T',"test /x",0},{'B',"a",1}};
        origins.finalize();
        require(origins.find('B',"a")==1 && origins.find('T',"test /x")==0 && origins.find('D',"a")==unsigned(-1));
        unsigned n=0;
        origins.each([&](auto,auto,auto){++n;});
        require(n==3);
        ResolverHealth health;
        require(!health.observe(1000,501,DnsStatus::resolved));
        require(!health.observe(1600,520,DnsStatus::resolved));
        require(health.observe(2200,520,DnsStatus::resolved) && health.backup(2500) && !health.backup(62200));
        require(!health.observe(63000,30,DnsStatus::noAddress));
        require(health.observe(64000,10,DnsStatus::failed));
        auto table=std::make_unique<ActivityTable>();
        for (unsigned tick:{100u,300u,300100u,600150u,900100u}) {
            auto& row=table->lookup(L"browser.exe","local.adguard.org");
            row.observe(tick,true,true,false,false);
            require(row.newApp && row.newHost);
        }
        auto& sample=table->entries.front();
        require(sample.requests==5 && sample.regular==3 && sample.background==5 && sample.failures==5 &&
                sample.interval>299000 && sample.interval<301000);
        auto& other=table->lookup(L"other.exe","local.adguard.org");
        require(other.newApp && !other.newHost);
        const auto pref=pair_key(L"test.exe","api.mixpanel.com");
        require(pref.size()==64);
        telemetryEnabled=true;
        publish_votes({{pref,1}});
        require(activity_block("api.mixpanel.com",L"test.exe")=="Telemetry");
        publish_votes({{pref,2}});
        require(activity_block("api.mixpanel.com",L"test.exe").empty());
        require(!activity_block("api.mixpanel.com",L"another.exe").empty());
        telemetryEnabled=false;
        publish_votes({{pref,-2}});
        require(activity_block("api.mixpanel.com",L"test.exe")=="Learned app policy");
        publish_votes({});
        require(tracker("region.google-analytics.com") && !tracker("notgoogle-analytics.com"));
        require(suspicious_name("login.xn--example.org") && !suspicious_name("normal.example.org"));
    }
    if (argc==2 && std::string_view(argv[1])=="--dns-fallback") {
        // Fail the primary locally. The only external queries go to the already selected provider.
        auto dns=std::make_shared<CloudflareDns>("https://127.0.0.1:1/dns-query",read_network_settings().activeResolver);
        require(dns->resolve("example.com",DnsRecordType::ipv4).status==DnsStatus::resolved);
        require(dns->resolve("example.org",DnsRecordType::ipv4).status==DnsStatus::resolved);
        require(dns->switches==1 && dns->backupQueries==2);
        std::puts("primary failed, 1 switch, 2 successful fallback queries");
        return 0;
    }
    if (argc==2 && std::string_view(argv[1])=="--dns-burst") {
        auto dns=std::make_shared<CloudflareDns>(read_network_settings().activeResolver);
        std::barrier sync(16);
        std::vector<std::jthread> jobs;
        for (int i=0;i<16;++i) jobs.emplace_back([&]{
            sync.arrive_and_wait();
            require(dns->resolve("cdnjs.cloudflare.com",DnsRecordType::ipv4).status==DnsStatus::resolved);
        });
        jobs.clear();
        const auto before=std::chrono::steady_clock::now();
        for (int i=0;i<1000;++i)
            require(dns->resolve("cdnjs.cloudflare.com",DnsRecordType::ipv4).status==DnsStatus::resolved);
        const auto us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-before).count();
        std::printf("queries=%llu joined=%llu hits=%llu meanHitUs=%.3f\n",dns->queries.load(),
            dns->joined.load(),dns->hits.load(),us/1000);
        require(dns->queries==1 && dns->hits+dns->joined==1015);
        return 0;
    }
    if (argc==2 && std::string_view(argv[1])=="--download-pac") {
        auto rules=std::make_shared<DownloadedRules>();
        import_threat_feed("danger.steamcontent.com\nhttps://unsafe.steamcontent.com/bad\n",*rules);
        import_filter_feed("||blocked.steamcontent.com^\n||epicgames.com^\n||nvidia.com/api/client-logger\n"
                           "||filtered.steamcontent.com/track/\n",*rules);
        sort_filter_rules(*rules);
        auto policy=FilterPolicy({"microsoft.com"},{{"custom.steamcontent.com","/ads"}},true,rules,true)
            .with_inspected_domains({"manual.steamcontent.com"});
        std::fputs(policy.proxy_auto_config(31234,true).c_str(),stdout);
        return 0;
    }
    require(event_kind(BlockReason::subscription, "List-KR") == EventKind::guardBlock);
    require(event_kind(BlockReason::userPath, "Site settings") == EventKind::guardBlock);
    require(event_kind(BlockReason::userPath, "Guard AI") == EventKind::aiBlock);
    require(event_kind(BlockReason::inspectionFailure, "FW3 Guard HTTP 502") == EventKind::connectionFailure);
    require(event_kind(BlockReason::none, "Guard AI") == EventKind::pass);
    const auto cf = site_response("HTTP/2 403\r\nCF-Ray: sample\r\n\r\n", true);
    require(event_kind(cf.reason, cf.source) == EventKind::siteDenied && cf.source == "Cloudflare HTTP 403");
    require(site_response("HTTP/1.1 403 Forbidden\r\n\r\n", true).source == "HTTP 403");
    require(site_response("HTTP/2 403\r\nCf-Mitigated: challenge\r\n\r\n", false).rule == "Cloudflare challenge");
    require(!site_response("HTTP/1.1 200 OK\r\nServer: cloudflare\r\n\r\n", true));
    require(!site_response("HTTP/1.1 403 Forbidden\r\n\r\n", false));
    require(default_network_settings().autoCompatibility);
    require(retryable_navigation("GET", "document", "navigate", true, false, false, false));
    require(!retryable_navigation("POST", "document", "navigate", true, false, false, false));
    require(!retryable_navigation("GET", "iframe", "navigate", true, false, false, false));
    require(!retryable_navigation("GET", "document", "navigate", false, false, false, false));
    require(!retryable_navigation("GET", "document", "navigate", true, true, false, false));
    require(!retryable_navigation("GET", "document", "navigate", true, false, true, false));
    require(!retryable_navigation("GET", "document", "navigate", true, false, false, true));
    {
        using Trigger = BrowserCompatibility::Trigger;
        BrowserCompatibility cache;
        BlockHistoryClient app(0, [](std::uintptr_t) { return std::wstring(L"chrome.exe"); });
        BlockHistoryClient other(0, [](std::uintptr_t) { return std::wstring(L"msedge.exe"); });
        require(cache.observe("test.example", app.executable(), 100, Trigger::navigation) == disabledSource);
        cache.configure(true);
        require(relay_failure("HTTP/1.1 502 FW3-Relay-DNS\r\n\r\n") == "Relay DNS no address");
        require(relay_failure("HTTP/1.1 502 FW3-Relay-TCP\r\n\r\n") == "Relay TCP connect");
        require(relay_failure("HTTP/1.1 502 Bad Gateway\r\n\r\n").empty());
        require(retryable_read("GET", "/index", false, false, false));
        require(retryable_read("HEAD", "/", false, false, false));
        require(!retryable_read("POST", "/", false, false, false));
        require(!retryable_read("GET", "/?key=value", false, false, false));
        require(!retryable_read("GET", "/", true, false, false));
        require(!retryable_read("GET", "/", false, true, false));
        require(!retryable_read("GET", "/", false, false, true));
        int queries = 0;
        auto recovered = recover_lookup([&](DnsRecordType type) {
            require(type == DnsRecordType::ipv4);
            return ++queries == 1 ? DnsResult{} : DnsResult{DnsStatus::resolved, {"192.0.2.1"}};
        });
        require(queries == 2 && recovered.addresses.size() == 1);
        queries = 0;
        recover_lookup([&](DnsRecordType type) {
            require(type == (++queries == 1 ? DnsRecordType::ipv4 : DnsRecordType::ipv6));
            return DnsResult{DnsStatus::noAddress, {}};
        });
        require(queries == 2);
        require(cache.observe("cert.example", app.executable(), 10, Trigger::certificate) == waitingSource);
        require(cache.observe("cert.example", app.executable(), 30010, Trigger::certificate) == waitingSource);
        require(cache.observe("cert.example", app.executable(), 30011, Trigger::response) == waitingSource);
        require(!cache.matches("cert.example", app, 30012));
        cache.observe("cert.example", app.executable(), 30013, Trigger::certificate);
        require(cache.matches("cert.example", app, 30014));
        require(!cache.matches("cert.example", other, 30014));
        require(!cache.matches("other.example", app, 30014));
        require(!cache.matches("cert.example", app, 150013));
        require(cache.observe("test.example", {}, 100, Trigger::challenge) == unknownAppSource);
        require(site_response("HTTP/2 403\r\nCF-Ray: sample\r\n\r\n", false).source == cloudflare403);
        require(cache.observe("resource.example", app.executable(), 100, Trigger::challenge) == challengeSource);
        require(cache.matches("resource.example", app, 101));
        for (unsigned i=0; i<110; ++i) {
            const auto source = cache.observe("burst.example", app.executable(), 100+i, Trigger::response);
            require(source == (i<2 ? waitingSource : i==2 ? repeatedSource : activeSource));
        }
        require(!cache.matches("burst.example", other, 300));
        require(cache.matches("burst.example", app, 600101));
        require(!cache.matches("burst.example", app, 600102));
        require(cache.observe("slow.example", app.executable(), 600103, Trigger::response) == waitingSource);
        require(cache.observe("slow.example", app.executable(), 605104, Trigger::response) == waitingSource);
        require(cache.observe("slow.example", app.executable(), 605105, Trigger::response) == waitingSource);
        cache.configure(false);
        cache.configure(true);
        require(cache.observe("test.example", app.executable(), 100, Trigger::navigation) == compatibilitySource);
        require(cache.observe("test.example", app.executable(), 101, Trigger::navigation) == activeSource);
        require(cache.matches("test.example", app, 102));
        require(!cache.matches("test.example", other, 102));
        require(!cache.matches("sub.test.example", app, 102));
        require(!cache.matches("test.example", app, 600100));
        require(cache.observe("test.example", app.executable(), 600101, Trigger::navigation) == compatibilitySource);
        cache.configure(false);
        require(!cache.matches("test.example", app, 600102));
    }
    const auto hello = "\x16\x03\x01\x00\x0c\x01" "example.org"sv;
    require(hello_boundary(hello, "example.org") == 11);
    require(!hello_boundary(hello.substr(0, 8), "example.org"));
    require(!hello_boundary("GET /example.org", "example.org"));
    require(!hello_boundary(hello, "other.org"));
    {
        const auto report = detection::parse_learning(R"({"ok":true,"pending":7,"version":36,"personal":0,"total":7,"ads":5,"last":"changed"})");
        require(report.valid && report.total == 7 && report.ads == 5 && !report.personal && report.pending == 7);
        require(!detection::parse_learning("{}").valid);
        require(!detection::parse_learning(R"({"ok":true,"pending":7,"version":36,"personal":1,"total":3,"ads":5,"last":"changed"})").valid);
    }
    const auto endpoint = parse_https_endpoint("https://Dns.Example:8443/dns-query?profile=home");
    require(endpoint && endpoint->host == L"dns.example" && endpoint->port == 8443 &&
            endpoint->path == L"/dns-query?profile=home");
    require(!parse_https_endpoint("http://dns.example/dns-query"));
    require(!parse_https_endpoint("https://account@dns.example/dns-query"));
    require(!parse_https_endpoint("https://dns.example:0/dns-query"));
    require(!parse_https_endpoint("https://dns.example/dns-query#local"));
    const auto defaults = default_network_settings();
    require(defaults.activeResolver == cloudflareEndpoint && defaults.filters.size() == 3);
    for (const auto& filter : filter_catalog()) require(parse_https_endpoint(filter.url).has_value());
    for (const auto& filter : threat_catalog()) require(parse_https_endpoint(filter.url).has_value());
    {
        auto methods=std::make_shared<DownloadedRules>();
        import_filter_feed("||track.example^$method=post|put\n||cdn.example^$strict3p,image\n"
            "||disabled.example^\n||disabled.example^$badfilter\n||off.example^$script\n"
            "||off.example^$script,badfilter\n||docs.example^$document\n",*methods);
        sort_filter_rules(*methods);
        FilterPolicy policy({}, {}, true,methods,true);
        require(policy.request_decision("track.example","/",true,{"",ResourceType::xhr,RequestParty::first,"POST"}).block.reason==BlockReason::path);
        require(!policy.request_decision("track.example","/",true,{}).block);
        require(policy.request_decision("cdn.example","/",true,{"news.example",ResourceType::image}).block.reason==BlockReason::path);
        require(!policy.request_decision("cdn.example","/",true,{"cdn.example",ResourceType::image}).block);
        require(policy.app_action("disabled.example",AppMode::domains,true)==ConnectAction::tunnel);
        require(policy.app_action("disabled.example",AppMode::blocked,true)==ConnectAction::block);
        require(policy.app_action("disabled.example",AppMode::bypass,true)==ConnectAction::tunnel);
        require(policy.connect_action("disabled.example")==ConnectAction::inspect);
        require(!policy.request_decision("off.example","/",true,{"",ResourceType::script}).block);
        require(policy.request_decision("docs.example","/",true,{"",ResourceType::document}).block.reason==BlockReason::path);
    }
    require(known_adblock_detector("/assets/blockadblock.min.js?rev=4"));
    require(known_adblock_detector("/cdn/FuckAdBlock.js"));
    require(known_adblock_detector("/cdn/block-ad-block-v3.2.1.min.js"));
    require(!known_adblock_detector("/cdn/blockadblock-news.js"));
    for (auto label : {"광고 없는 뉴스","광고 설정","광고가 아닙니다","not sponsored","ad-free","skip ad"}) {
        ai::Features x{};
        ai::image_label(x,label);
        require(!x[24]);
    }
    for (auto label : {"광고","[광고] 이벤트","유료 광고","paid partnership","sponsored","ads"}) {
        ai::Features x{};
        ai::image_label(x,label);
        require(x[24]==1);
    }
    require(!known_adblock_detector("/assets/site-blockadblock.min.js"));
    require(!known_adblock_detector("/news?asset=/blockadblock.js"));
    const FilterPolicy policy({"keep.doubleclick.net"}, {{"publisher.example", "/ads"}});
    require(policy.connect_action("Sub.Doubleclick.Net.") == ConnectAction::block);
    require(policy.connect_action("doubleclick.net.example") == ConnectAction::tunnel);
    require(policy.connect_action("nam.veta.naver.com") == ConnectAction::block);
    require(policy.connect_action("siape.veta.naver.com") == ConnectAction::block);
    require(policy.connect_action("gfd-phinf.pstatic.net") == ConnectAction::block);
    require(policy.connect_action("www.naver.com") == ConnectAction::tunnel);
    require(policy.connect_action("ssl.pstatic.net") == ConnectAction::tunnel);
    require(FilterPolicy({"nam.veta.naver.com"}, {}).connect_action("nam.veta.naver.com") == ConnectAction::tunnel);
    require(policy.connect_action("keep.doubleclick.net") == ConnectAction::tunnel);
    require(policy.connect_action("publisher.example") == ConnectAction::inspect);
    require(policy.connect_action("login.publisher.example") == ConnectAction::tunnel);
    require(policy.block_path("publisher.example", "/ads/banner?format=large"));
    require(!policy.block_path("publisher.example", "/adslib.js"));
    require(!policy.block_path("publisher.example", "/article?next=/ads/banner"));
    require(FilterPolicy({}, {}, false).connect_action("doubleclick.net") == ConnectAction::tunnel);

    const auto subscribed = std::make_shared<DownloadedRules>();
    import_filter_feed("||delivery.example^\r\n||images.example/ads/\n"
                       "||conditional.example^$third-party\n@@||keep.delivery.example^$document\n"
                       "@@||images.example/ads/logo.svg\nimages.example##.advertisement", *subscribed);
    sort_filter_rules(*subscribed);
    const FilterPolicy usingFeed({"trusted.delivery.example"}, {{"images.example", {}}}, true, subscribed);
    require(usingFeed.connect_action("a.delivery.example") == ConnectAction::block);
    require(usingFeed.connect_action("delivery.example.net") == ConnectAction::tunnel);
    require(usingFeed.connect_action("a.keep.delivery.example") == ConnectAction::block);
    require(usingFeed.connect_action("trusted.delivery.example") == ConnectAction::tunnel);
    require(usingFeed.connect_action("conditional.example") == ConnectAction::tunnel);
    require(usingFeed.connect_action("images.example") == ConnectAction::inspect);
    require(usingFeed.block_path("images.example", "/ads/banner.jpg?v=7"));
    require(!usingFeed.block_path("images.example", "/ads/logo.svg"));
    require(!usingFeed.block_path("images.example", "/news/banner.jpg"));
    require(!FilterPolicy({}, {}, true, subscribed).block_path("images.example", "/ads/banner.jpg"));

    import_filter_feed("##.advertisement\nimages.example##.sponsored\n"
                       "keep.images.example#@#.sponsored\n@@||generic.example^$generichide\n"
                       "@@||plain.example^$elemhide\n"
                       "images.example##.bad{background:url(/beacon)}\n"
                       "images.example##+js(noop)\n"
                       "images.example##.hero:has(> a[href^=\"https://ad.example/\"])", *subscribed);
    sort_filter_rules(*subscribed);
    const FilterPolicy global({"allowed.example"}, {}, true, subscribed, true);
    {
        const std::string script=R"(<script async src="https://googleads.g.doubleclick.net/ad.js"></script>)";
        const std::string hint=R"(<link rel="preconnect" href="//googleads.g.doubleclick.net">)";
        const std::string wanted=R"(<script src="/app.js"></script><title>Test</title>)";
        std::string doc="<html><head>"+script+wanted+hint+"</head><body>Hello</body></html>";
        const auto cut=prune_head(doc,doc.find("</head>"),"news.example",global);
        require(cut==hint.size()+script.size());
        require(doc=="<html><head>"+wanted+"</head><body>Hello</body></html>");
        for (auto keep:{"<!--"+script+"-->","<template>"+hint+"</template>",
            "<script>let example='"+hint+"';</script>","<base href='/'>"+script,
            "<script src='https://googleads.g.doubleclick.net/a.js' onerror='x()'></script>"+wanted}) {
            auto copy=keep;
            require(!prune_head(copy,copy.size(),"news.example",global) && copy==keep);
        }
        head_filter::Hints resources;
        auto page="<html><head>"+hint+script+
            "<link rel='dns-prefetch' href='//cdn.jsdelivr.net'>"
            "<link rel='stylesheet' href='https://cdn.jsdelivr.net/styles.css' integrity='abc'>"
            "<script src='https://unsafe.example/a.js'></script>"
            "<link rel='preconnect' href='https://cdn.news.example'>"
            "<link rel='preconnect' href='https://127.0.0.1'>"
            "<script src='https://cdn.jsdelivr.net.evil.example/x'></script></head>";
        auto repeated=page;
        require(prune_head(page,page.find("</head>"),"news.example",global,&resources)==hint.size()+script.size());
        require(resources.size()==2 && resources[0].host=="cdn.jsdelivr.net" && resources[0].tls &&
                resources[1].host=="cdn.news.example" && !resources[1].tls);
        const auto plans=planHits.load();
        require(prune_head(repeated,repeated.find("</head>"),"news.example",global,&resources)==hint.size()+script.size());
        require(planHits==plans+1 && repeated==page);
        const auto original="<head>"+script+"<script src='https://cdn.jsdelivr.net/a.js'></script></head>";
        for (std::size_t split=1;split<original.find("</head>");++split) {
            auto prefix=original.substr(0,split);
            std::size_t boundary{};
            prune_head(prefix,prefix.size(),"news.example",global,nullptr,0,&boundary);
            auto sent=prefix.substr(0,boundary);
            prefix+=original.substr(split);
            prune_head(prefix,prefix.find("</head>"),"news.example",global,nullptr,boundary);
            require(prefix.starts_with(sent) && prefix=="<head><script src='https://cdn.jsdelivr.net/a.js'></script></head>");
        }
        ResourceHistory profile;
        profile.observe(false,100);
        profile.observe(false,200);
        require(profile.retryAt==300200);
        profile.observe(true,300300);
        require(profile.retryAt==0 && profile.score(3)>30 && profile.score(3)<40);
        NetworkQuality network;
        for (int i=0;i<4;++i) network.observe(600,true);
        require(network.slots()==1 && network.tls_slots()==0);
        for (int i=0;i<12;++i) network.observe(30,true);
        require(network.slots()==4 && network.tls_slots()==2);
        network.observe(0,false);
        network.observe(0,false);
        require(network.tls_slots()==0);
        const auto hits=decisionHits.load();
        require(!global.request_decision("cdn.example","/a.js",true,{}).block);
        require(!global.request_decision("cdn.example","/a.js",true,{}).block && decisionHits==hits+1);
        require(!global.request_decision("cdn.example","/a.js",false,{}).block && decisionHits==hits+1);
        auto changed=std::make_shared<DownloadedRules>();
        import_filter_feed("||cdn.example/a.js",*changed);
        sort_filter_rules(*changed);
        require(global.with_downloaded(changed).request_decision("cdn.example","/a.js",true,{}).block.reason==BlockReason::path);
        AssetCache cache;
        const auto key=cache.key("news.example","/","Accept: text/html\r\n",L"browser.exe");
        require(bool(key));
        const std::string reply="HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nCache-Control: public, max-age=60\r\n";
        const std::string filtered="HTTP/1.1 200 OK\r\nCache-Control: no-store\r\n\r\n";
        require(!cache.prepare(reply+"\r\n",filtered,0,1000,1100));
        for (auto field:{"Set-Cookie: a=b","Cache-Control: private","Cache-Control: no-transform","Vary: *",
            "Cache-Control: no-store","Cache-Control: no-cache","Age: 60","Content-Security-Policy: script-src 'nonce-x'"})
            require(!cache.prepare(reply+field+"\r\n\r\n",filtered,cut,1000,1100));
        for (auto field:{"Cookie: a=b","Authorization: Bearer test","If-None-Match: abc","Range: bytes=0-5",
                        "Cache-Control: no-cache","X-Api-Key: abc"})
            require(!cache.key("news.example","/",std::string(field)+"\r\n",L"browser.exe"));
        require(!cache.key("news.example","/?secret=1","",L"browser.exe"));
        auto stale=cache.prepare("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nCache-Control: public,max-age=0,must-revalidate\r\nETag: W/\"abc\"\r\n\r\n",filtered,cut,1000,1100);
        require(stale && stale->validated("HTTP/1.1 304 Not Modified\r\nETag: W/\"abc\"\r\n\r\n"));
        require(!stale->validated("HTTP/1.1 304 Not Modified\r\nETag: W/\"new\"\r\n\r\n"));
        require(!stale->validated("HTTP/1.1 304 Not Modified\r\nETag: W/\"abc\"\r\nSet-Cookie: a=1\r\n\r\n"));
        require(!stale->validated("HTTP/1.1 304 Not Modified\r\nETag: W/\"abc\"\r\nCache-Control: no-store\r\n\r\n"));
        auto item=cache.prepare(reply+"Age: 10\r\n\r\n",filtered,cut,1000,1100);
        require(bool(item));
        item->body=doc;
        require(cache.put(key,std::move(item),1200));
        const auto hit=cache.find(key,2100);
        require(hit && hit->body==doc && has(hit->response_headers(2100),"Age: 12"));
        require(!cache.find(cache.key("news.example","/","Accept: text/html\r\n",L"other.exe"),2100));
        require(!cache.find(cache.key("news.example","/","Accept: text/html\r\nOrigin: https://a.example\r\n",L"browser.exe"),2100));
        require(!cache.find(key,50100));
        cache.reset(false);
        require(!cache.key("news.example","/","",L"browser.exe"));
    }
    require(default_network_settings().defaultAllowedSites);
    for (const auto& site : default_allowed_sites()) {
        require(valid_hostname(site.domain) && !site.service.empty());
        require(global.connect_action(site.domain) == ConnectAction::tunnel);
        require(global.connect_action("deep.sub." + std::string(site.domain)) == ConnectAction::tunnel);
    }
    require(global.connect_action("CHATGPT.COM.") == ConnectAction::tunnel);
    require(global.connect_action("dash.cloudflare.com") == ConnectAction::tunnel);
    require(global.connect_action("unrelated.cloudflare.com") == ConnectAction::inspect);
    require(global.connect_action("lh3.googleusercontent.com") == ConnectAction::tunnel);
    require(global.connect_action("unrelated.googleusercontent.com") == ConnectAction::inspect);
    require(global.connect_action("raw.githubusercontent.com") == ConnectAction::inspect);
    require(global.connect_action("api.stripe.com") == ConnectAction::inspect);
    require(global.connect_action("stats.g.doubleclick.net") == ConnectAction::block);
    require(global.connect_action("cloudflareinsights.com") == ConnectAction::inspect);
    require(global.connect_action("en.wikipedia.org") == ConnectAction::tunnel);
    require(global.connect_action("www.amazon.co.jp") == ConnectAction::tunnel);
    require(global.connect_action("www.netflix.com") == ConnectAction::tunnel);
    const auto restoredInspection = global.with_inspected_domains({"netflix.com", "static.doubleclick.net"});
    require(restoredInspection.connect_action("www.netflix.com") == ConnectAction::inspect);
    require(restoredInspection.connect_action("netflix.com") == ConnectAction::inspect);
    require(restoredInspection.connect_action("static.doubleclick.net") == ConnectAction::block);
    require(restoredInspection.connect_action("netflix.com.example") == ConnectAction::inspect);
    require(restoredInspection.connect_action("chatgpt.com") == ConnectAction::tunnel);
    require(global.connect_action("app.slack.com") == ConnectAction::tunnel);
    require(global.connect_action("www.amazon-adsystem.com") == ConnectAction::inspect);
    require(global.connect_action("unrelated.cloudfront.net") == ConnectAction::inspect);
    require(global.connect_action("learn.microsoft.com") == ConnectAction::tunnel);
    require(global.connect_action("ipv6.msftconnecttest.com") == ConnectAction::tunnel);
    require(global.connect_action("ipv6.msftncsi.com") == ConnectAction::tunnel);
    require(global.connect_action("ipv6.msftncsi.com.example") == ConnectAction::inspect);
    require(global.connect_action("client.wns.windows.com") == ConnectAction::tunnel);
    require(global.connect_action("detectportal.firefox.com") == ConnectAction::tunnel);
    require(global.connect_action("public.files.1drv.com") == ConnectAction::tunnel);
    require(global.connect_action("www.onenote.com") == ConnectAction::tunnel);
    require(global.connect_action("drive.usercontent.google.com") == ConnectAction::tunnel);
    require(global.connect_action("dl.boxcloud.com") == ConnectAction::tunnel);
    require(global.connect_action("files.1drv.com.example") == ConnectAction::inspect);
    require(global.connect_action("update.googleapis.com") == ConnectAction::tunnel);
    require(global.connect_action("incoming.telemetry.mozilla.org") == ConnectAction::inspect);
    require(global.connect_action("teams.cloud.microsoft") == ConnectAction::tunnel);
    require(global.connect_action("seogilang.tistory.com") == ConnectAction::tunnel);
    require(global.connect_action("m.blog.naver.com") == ConnectAction::tunnel);
    require(global.connect_action("author.wordpress.com") == ConnectAction::tunnel);
    require(global.connect_action("newsletter.substack.com") == ConnectAction::tunnel);
    require(global.connect_action("microsoft.com.example") == ConnectAction::inspect);
    require(global.connect_action("faketistory.com") == ConnectAction::inspect);
    require(global.connect_action("unrelated.azurewebsites.net") == ConnectAction::inspect);
    require(global.connect_action("unrelated.kakaocdn.net") == ConnectAction::inspect);
    require(global.with_inspected_domains({"seogilang.tistory.com"}).connect_action("seogilang.tistory.com") == ConnectAction::inspect);
    require(global.with_default_allowed_sites(false).connect_action("seogilang.tistory.com") == ConnectAction::inspect);
    require(global.connect_action("unrelated.service.gov.uk.example") == ConnectAction::inspect);
    require(global.connect_action("fakechatgpt.com") == ConnectAction::inspect);
    require(global.connect_action("chatgpt.com.example") == ConnectAction::inspect);
    require(global.connect_action("www.youtube.com") == ConnectAction::inspect);
    require(!default_network_settings().youtube.hideShorts && default_network_settings().youtube.ads);
    const auto shortsOnly = global.with_youtube({false, true});
    const auto shortsStyle = shortsOnly.element_style("www.youtube.com");
    require(has(shortsStyle, "ytd-reel-shelf-renderer") && !has(shortsStyle, "ytp-featured-product"));
    require(!has(shortsOnly.element_style("other.example"), "ytd-reel-shelf-renderer"));
    require(!shortsOnly.block_path("www.youtube.com", "/shorts/example"));
    const auto shopping = global.element_style("www.youtube.com");
    require(!has(shopping,"ytd-reel-shelf-renderer"));
    require(has(shopping, ".ytp-timely-shelf-overlay") && has(shopping, ".ytp-featured-product"));
    require(has(FilterPolicy({}, {}, true, {}, true).element_style("www.youtube.com"), "yt-shopping-timely-shelf-content-view-model"));
    require(!has(global.element_style("www.youtube.com.example"), ".ytp-timely-shelf-overlay"));
    require(FilterPolicy({"www.youtube.com"}, {}, true, {}, true).element_style("www.youtube.com").empty());
    require(global.connect_action("www.naver.com") == ConnectAction::inspect);
    require(global.connect_action("nam.veta.naver.com") == ConnectAction::block);
    require(global.with_default_allowed_sites(false).connect_action("namu.wiki") == ConnectAction::inspect);
    require(FilterPolicy({}, {{"namu.wiki", "/ads"}}, true, {}, true).block_path("namu.wiki", "/ads"));
    const auto compatibilityRules = std::make_shared<DownloadedRules>();
    import_threat_feed("danger.chatgpt.com\ndanger.tistory.com\nhttps://files.oaiusercontent.com/bad?x=1\n", *compatibilityRules);
    import_filter_feed("||blocked.chatgpt.com^\n", *compatibilityRules);
    sort_filter_rules(*compatibilityRules);
    const auto compatibility = global.with_downloaded(compatibilityRules);
    require(compatibility.connect_action("sub.danger.chatgpt.com") == ConnectAction::block);
    require(compatibility.connect_action("danger.tistory.com") == ConnectAction::block);
    require(compatibility.connect_action("blocked.chatgpt.com") == ConnectAction::block);
    require(compatibility.connect_action("files.oaiusercontent.com") == ConnectAction::inspect);
    constexpr std::wstring_view browser = L"C:\\Apps\\Browser.exe", wrongBrowser = L"D:\\Apps\\Browser.exe";
    const auto appSpecific = compatibility.with_app_inspection_exceptions({
        {"*.example.net", std::wstring(browser)}, {"example.com", std::wstring(browser)},
        {"files.oaiusercontent.com", std::wstring(browser)}
    });
    require(appSpecific.has_app_inspection_exception("sub.example.net"));
    require(appSpecific.skips_inspection_for_app("SUB.Example.NET.", L"c:\\apps\\browser.exe"));
    require(appSpecific.skips_inspection_for_app("example.com", browser));
    require(!appSpecific.skips_inspection_for_app("sub.example.net", wrongBrowser));
    require(!appSpecific.skips_inspection_for_app("notexample.net", browser));
    require(!appSpecific.skips_inspection_for_app("sub.example.com", browser));
    require(!appSpecific.skips_inspection_for_app("files.oaiusercontent.com", browser));
    require(!appSpecific.has_app_inspection_exception("files.oaiusercontent.com"));
    const auto customPath = FilterPolicy({}, {{"example.com", "/ads"}})
        .with_app_inspection_exceptions({{"example.com", std::wstring(browser)}});
    require(!customPath.skips_inspection_for_app("example.com", browser));
    require(!customPath.permits_temporary_tunnel("example.com"));
    require(!compatibility.permits_temporary_tunnel("files.oaiusercontent.com"));
    require(!global.permits_temporary_tunnel("googleads.g.doubleclick.net"));
    require(!global.permits_temporary_tunnel("localhost"));
    require(global.permits_temporary_tunnel("ordinary.example"));
    require(!global.with_inspected_domains({"ordinary.example"}).permits_temporary_tunnel("www.ordinary.example"));
    require(compatibility.block_path("files.oaiusercontent.com", "/bad?x=1"));
    require(!compatibility.block_path("files.oaiusercontent.com", "/good"));
    require(compatibility.connect_action("sub.files.oaiusercontent.com") == ConnectAction::tunnel);
    const auto compactPac = compatibility.proxy_auto_config(31234);
    require(has(compactPac, "fw3MayBlock(reversed)"));
    require(has(compactPac, "fw3Matches(fw3DirectBlocks, reversed)"));
    require(has(compactPac, "fw3Matches(fw3DangerUrlHosts, reversed, true)"));
    require(!has(compactPac, "var fw3Block ="));
    require(global.connect_action("images.example") == ConnectAction::inspect);
    require(global.connect_action("allowed.example") == ConnectAction::tunnel);
    require(global.connect_action("server.home.arpa") == ConnectAction::tunnel);
    require(global.connect_action("127.0.0.1") == ConnectAction::tunnel);
    require(global.connect_action("rr1.googlevideo.com") == ConnectAction::tunnel);
    require(global.connect_action("i.ytimg.com") == ConnectAction::tunnel);
    require(global.connect_action("www.youtube.com") == ConnectAction::inspect);
    auto youtubeAssets = std::make_shared<DownloadedRules>();
    youtubeAssets->blockedPaths.push_back({"ytimg.com", "/test-block/"});
    youtubeAssets->dangerUrls.push_back({"yt3.ggpht.com", "/threat"});
    const auto scopedAssets = global.with_downloaded(youtubeAssets);
    require(scopedAssets.connect_action("i.ytimg.com") == ConnectAction::inspect);
    require(scopedAssets.connect_action("yt3.ggpht.com") == ConnectAction::inspect);
    require(!has(scopedAssets.proxy_auto_config(31234), "host === 's.ytimg.com'"));
    require(global.connect_action("delivery.example") == ConnectAction::inspect);
    require(global.request_decision("delivery.example", "/ad", true, {"news.example", ResourceType::script,
        RequestParty::third}).block.reason == BlockReason::path);
    require(!global.request_decision("delivery.example", "/ad", true, {"a.keep.delivery.example", ResourceType::script,
        RequestParty::third}).block);
    require(global.block_path("cdn.images.example", "/ads/banner.jpg?v=7"));
    const auto requestExceptions = global.with_request_inspection_exceptions({{"cdn.images.example", "/ads/banner.jpg"}});
    require(requestExceptions.connect_action("cdn.images.example") == ConnectAction::inspect);
    require(!requestExceptions.block_path("cdn.images.example", "/ads/banner.jpg?v=7"));
    require(static_cast<bool>(requestExceptions.path_block("cdn.images.example", "/ads/banner.jpg?v=7", false)));
    require(requestExceptions.block_path("cdn.images.example", "/ads/Banner.jpg"));
    require(requestExceptions.block_path("cdn.images.example", "/ads/other.jpg"));
    require(requestExceptions.block_path("images.example", "/ads/banner.jpg"));
    require(!global.block_path("cdn.images.example", "/ads/logo.svg"));
    require(!global.block_path("otherimages.example", "/ads/banner.jpg"));
    const auto cosmetics = global.element_style("images.example");
    require(has(cosmetics, ".advertisement") && has(cosmetics, ".sponsored") && has(cosmetics, ".hero"));
    require(!has(cosmetics, "beacon") && !has(cosmetics, "+js"));
    require(!has(global.element_style("keep.images.example"), ".sponsored"));
    require(!has(global.element_style("other.example"), ".sponsored"));
    require(global.element_style("generic.example").empty());
    require(global.element_style("plain.example").empty());
    require(global.element_style("allowed.example").empty());
    import_threat_feed("# note\nphishing.example\n0.0.0.0 malware.example\n"
                       "||another-threat.example^\nhttps://shared.example/bad?case=test#fragment\n"
                       "0.0.0.0 localhost\n", *subscribed);
    import_filter_feed("@@||phishing.example^\n||sub.images.example/ads/banner.jpg", *subscribed);
    sort_filter_rules(*subscribed);
    require(global.connect_action("phishing.example") == ConnectAction::block);
    require(global.connect_action("sub.malware.example") == ConnectAction::block);
    require(global.connect_action("another-threat.example") == ConnectAction::block);
    require(global.block_path("shared.example", "/bad?case=test"));
    require(!global.block_path("shared.example", "/bad?case=legitimate"));
    require(!global.block_path("shared.example", "/other"));
    require(has(global.proxy_auto_config(31234), "fw3Danger"));
    subscribed->sourceNames = {"Threat fixture", "Ad fixture"};
    subscribed->origins = {{'D', "phishing.example", 0}, {'B', "delivery.example", 1},
                           {'P', "images.example /ads/", 1}, {'P', "sub.images.example /ads/banner.jpg", 0},
                           {'T', "shared.example /bad?case=test", 0}};
    sort_filter_rules(*subscribed);
    require(global.request_decision("sub.delivery.example", "/ad", true, {}).block.source == "Ad fixture");
    require(global.host_block("phishing.example").reason == BlockReason::threatHost);
    require(global.path_block("shared.example", "/bad?case=test").source == "Threat fixture");
    require(global.with_request_inspection_exceptions({{"shared.example", "/bad"}})
        .path_block("shared.example", "/bad?case=test").reason == BlockReason::threatUrl);
    require(FilterPolicy({}, {{"example.com", "/ads"}})
        .with_request_inspection_exceptions({{"example.com", "/ads"}})
        .path_block("example.com", "/ads").reason == BlockReason::userPath);
    require(global.path_block("sub.images.example", "/ads/banner.jpg").source == "Ad fixture");
    const auto excepted = global.with_quick_exceptions({"phishing.example"});
    require(excepted.connect_action("phishing.example") == ConnectAction::tunnel);
    require(excepted.connect_action("sub.phishing.example") == ConnectAction::block);
    const auto domainExceptions = global.with_quick_exceptions({"*.phishing.example", "*.images.example", "delivery.example"});
    require(domainExceptions.connect_action("phishing.example") == ConnectAction::tunnel);
    require(domainExceptions.connect_action("Deep.Sub.PHISHING.EXAMPLE.") == ConnectAction::tunnel);
    require(domainExceptions.connect_action("otherphishing.example") == ConnectAction::inspect);
    require(domainExceptions.connect_action("phishing.example.other") == ConnectAction::inspect);
    require(domainExceptions.connect_action("delivery.example") == ConnectAction::tunnel);
    require(domainExceptions.connect_action("sub.delivery.example") == ConnectAction::inspect);
    require(static_cast<bool>(domainExceptions.request_decision("sub.delivery.example", "/ad", true, {}).block));
    require(!domainExceptions.block_path("cdn.images.example", "/ads/banner.jpg"));
    const auto exceptionPac = domainExceptions.proxy_auto_config(31234);
    require(has(exceptionPac, "host === 'phishing.example' || dnsDomainIs(host, '.phishing.example')"));
    require(has(exceptionPac, "if (host === 'delivery.example') return 'DIRECT';"));

    const auto dpiPac = domainExceptions.proxy_auto_config(31234, true);
    require(has(dpiPac,"fw3Download(host)") && has(dpiPac,"'.steamcontent.com'"));
    require(!has(global.with_default_allowed_sites(false).proxy_auto_config(31234,true),"fw3Downloads"));
    require(!has(FilterPolicy({}, {}, false).proxy_auto_config(31234,true),"fw3Downloads"));
    require(!has(exceptionPac, "fw3Exception("));
    require(has(dpiPac, "function fw3Exception(url, host)"));
    require(has(dpiPac, "if (host === 'delivery.example') return fw3Exception(url, host);"));
    require(has(dpiPac, "dnsDomainIs(host, '.phishing.example')) return fw3Exception(url, host);"));
    require(has(dpiPac, "dnsDomainIs(host, '.allowed.example')) return fw3Exception(url, host);"));
    require(has(dpiPac, "fw3Matches(fw3Defaults, reversed)"));
    require(has(dpiPac, " : fw3Exception(url, host);"));
    require(has(dpiPac, " ? 'PROXY 127.0.0.1:31234' : 'DIRECT';"));
    require(domainExceptions.connect_action("delivery.example") == ConnectAction::tunnel);
    require(!has(FilterPolicy({}, {}, false).proxy_auto_config(31234, true), "fw3Exception("));

    const auto contextual = std::make_shared<DownloadedRules>();
    contextual->sourceNames = {"EasyList fixture"};
    import_filter_feed("||blocked.example^\n"
                       "@@||blocked.example/login/*$script,domain=store.example|~bad.store.example\n"
                       "||assets.example/ad*^$script,third-party,domain=store.example\n"
                       "||assets.example/CaSe.js|$match-case,script\n"
                       "||assets.example/pixel^$image,denyallow=trusted.assets.example\n"
                       "||assets.example/allow>$image\n"
                       "||assets.example/ads/warn$script,important\n"
                       "@@||assets.example/ads/*$script\n"
                       "genericBanner*$image\n"
                       "BannerWidget*$match-case,script\n"
                       "store.example,~checkout.store.example##.scoped-ad\n", *contextual, 0);
    sort_filter_rules(*contextual);
    const FilterPolicy scoped({}, {}, true, contextual, true);
    const auto script = RequestContext{"sub.store.example", ResourceType::script, RequestParty::third};
    const auto image = RequestContext{"sub.store.example", ResourceType::image, RequestParty::third};
    const auto longQuery = "/video?" + std::string(2048, 'x');
    require(static_cast<bool>(scoped.request_decision("assets.example", longQuery + "BannerWidget", true, script).block));
    require(!scoped.request_decision("assets.example", longQuery + "bannerWidget", true, script).block);
    const auto changed = scoped.request_decision("blocked.example", "/login/widget.js", true, script);
    require(!changed.block && changed.source == "EasyList fixture" && has(changed.rule, "$script,domain="));
    require(static_cast<bool>(scoped.request_decision("blocked.example", "/login/widget.js", true, image).block));
    require(static_cast<bool>(scoped.request_decision("blocked.example", "/login/widget.js", true,
        {"bad.store.example", ResourceType::script, RequestParty::third}).block));
    require(static_cast<bool>(scoped.request_decision("assets.example", "/adfoo/script.js", true, script).block));
    require(!scoped.request_decision("assets.example", "/adfoo/script.js", true, {}).block);
    require(!scoped.request_decision("assets.example", "/adfoo/script.js", true, image).block);
    require(!scoped.request_decision("assets.example", "/adfoo/script.js", true,
        {"store.example", ResourceType::script, RequestParty::first}).block);
    require(static_cast<bool>(scoped.request_decision("assets.example", "/CaSe.js", true, script).block));
    require(!scoped.request_decision("assets.example", "/case.js", true, script).block);
    require(!scoped.request_decision("assets.example", "/CaSe.js.map", true, script).block);
    require(static_cast<bool>(scoped.request_decision("assets.example", "/ads/warn.js", true, script).block));
    require(!scoped.request_decision("assets.example", "/ads/normal.js", true, script).block);
    require(static_cast<bool>(scoped.request_decision("unlisted.example", "/genericbanner_92.png", true, image).block));
    require(!scoped.request_decision("trusted.assets.example", "/pixel", true, image).block);
    require(has(scoped.element_style("store.example"), ".scoped-ad"));
    require(!has(scoped.element_style("checkout.store.example"), ".scoped-ad"));
    auto merged = std::make_shared<DownloadedRules>();
    import_filter_feed("##.bbb\n##.ccc\n##.ddd\nstore.example##.aaa\nstore.example##.bbb\n"
                       "store.example#@#.ccc\nstore.example##.eee\n", *merged);
    sort_filter_rules(*merged);
    const FilterPolicy cosmeticPolicy({}, {}, true, merged, true);
    require(cosmeticPolicy.element_style("store.example") ==
            ":is(.aaa,\n.bbb,\n.ddd,\n.eee){display:none!important}\n");

    require(youtube_payload("www.youtube.com", "GET", "/watch?v=example") == YouTubePayload::document);
    require(youtube_payload("www.youtube.com", "GET", "/shorts/example") == YouTubePayload::shortsDocument);
    require(youtube_payload("www.youtube.com", "POST", "/youtubei/v1/player?prettyPrint=false") == YouTubePayload::player);
    require(youtube_payload("www.youtube.com", "POST", "/youtubei/v1/next") == YouTubePayload::player);
    require(youtube_payload("www.youtube.com", "POST", "/youtubei/v1/resolve_url") == YouTubePayload::player);
    require(youtube_payload("www.youtube.com", "POST", "/youtubei/v1/get_watch") == YouTubePayload::player);
    require(youtube_payload("www.youtube.com", "POST", "/youtubei/v1/reel/reel_watch_sequence?prettyPrint=false") == YouTubePayload::player);
    require(youtube_payload("m.youtube.com", "POST", "/youtubei/v1/reel/reel_item_watch") == YouTubePayload::player);
    require(youtube_payload("www.youtube.com.example", "POST", "/youtubei/v1/reel/reel_watch_sequence") == YouTubePayload::none);
    require(youtube_payload("www.youtube.com", "GET", "/playlist?list=test") == YouTubePayload::document);
    require(youtube_payload("www.youtube.com", "POST", "/youtubei/v1/search") == YouTubePayload::none);
    require(youtube_payload("www.youtube.com.example", "POST", "/youtubei/v1/player") == YouTubePayload::none);
    require(youtube_payload("r1.googlevideo.com", "GET", "/videoplayback") == YouTubePayload::none);
    const auto tunedWatch = tune_youtube_watch_request(
        R"({"context":{"client":{"clientName":"WEB"}},"playerRequest":{"videoId":"lyuFLU2Zqz0","playlistId":"RDexample","playbackContext":{}},"params":"original"})", false);
    require(tunedWatch ==
        R"({"context":{"client":{"clientName":"WEB"}},"playerRequest":{"videoId":"lyuFLU2Zqz0","playlistId":"RDexample","playbackContext":{"params":"eAFgAQ"},"params":"eAFgAQ"},"params":"eAFgAQ"})");
    require(tune_youtube_watch_request(R"({"videoId":"lyuFLU2Zqz0","playlistId":"PL","context":{"client":{"clientName":"WEB"}}})", false).empty());
    require(tune_youtube_watch_request("invalid gzip", true).empty());
    require(playable_youtube_watch_response(R"([{"playerResponse":{"playabilityStatus":{"status":"OK"},"streamingData":{"serverAbrStreamingUrl":"https://example.com"}}}])"));
    require(!playable_youtube_watch_response(R"([{"playerResponse":{"playabilityStatus":{"status":"UNPLAYABLE"}}}])"));
    const std::string originalWatch =
        R"({"context":{"client":{"clientName":"WEB"}},"playerRequest":{"videoId":"lyuFLU2Zqz0"},"watchNextRequest":{"videoId":"lyuFLU2Zqz0"}})";
    const auto watchRequests = split_youtube_watch_request(originalWatch, tune_youtube_watch_request(originalWatch, false), false);
    require(watchRequests.player == R"({"context":{"client":{"clientName":"WEB"}},"playerRequest":{"videoId":"lyuFLU2Zqz0","params":"eAFgAQ"},"params":"eAFgAQ"})");
    require(watchRequests.next == R"({"context":{"client":{"clientName":"WEB"}},"watchNextRequest":{"videoId":"lyuFLU2Zqz0"}})");
    const std::string watchBatch = ")]}'\r\n" +
        std::string(R"([{"playerResponse":{"playabilityStatus":{"status":"OK"},"adSlots":[],"streamingData":{"serverAbrStreamingUrl":"https://example.com"}}},{"watchNextResponse":{"contents":{}}}])");
    require(youtube_watch_reply_item(watchBatch, true) ==
        R"({"playerResponse":{"playabilityStatus":{"status":"OK"},"streamingData":{"serverAbrStreamingUrl":"https://example.com"}}})");
    require(youtube_watch_reply_item(watchBatch, false) == R"({"watchNextResponse":{"contents":{}}})");
    const std::string mutedWatch = R"([{"playerResponse":{"playabilityStatus":{"status":"OK"},"streamingData":{"serverAbrStreamingUrl":"https://example.com"},"playerConfig":{"audioConfig":{"muteOnStart":true,"loudnessDb":-2},"other":{"muteOnStart":true}}}}])";
    auto regularWatch = mutedWatch;
    require(!prune_youtube_ads(regularWatch, YouTubePayload::player) && regularWatch == mutedWatch);
    auto tunedMutedWatch = mutedWatch;
    require(prune_youtube_ads(tunedMutedWatch, YouTubePayload::player, true));
    require(tunedMutedWatch ==
        R"([{"playerResponse":{"playabilityStatus":{"status":"OK"},"streamingData":{"serverAbrStreamingUrl":"https://example.com"},"playerConfig":{"audioConfig":{"loudnessDb":-2},"other":{"muteOnStart":true}}}}])");
    require(youtube_watch_reply_item(mutedWatch, true) == tunedMutedWatch.substr(1, tunedMutedWatch.size() - 2));
    const std::string metadata = R"({"adPlacements":[{"description":"an ad"}],"playabilityStatus":{"status":"OK"},"streamingData":{"url":"https://video.example/keep","value":12345678901234567890},"videoDetails":{"title":"a \"quoted\" title","adSlots":[1]},"playerAds":[{}],"adSlots":[]})";
    const std::string wanted = R"({"playabilityStatus":{"status":"OK"},"streamingData":{"url":"https://video.example/keep","value":12345678901234567890},"videoDetails":{"title":"a \"quoted\" title","adSlots":[1]}})";
    auto player = metadata;
    require(prune_youtube_ads(player, YouTubePayload::player) && player == wanted);
    auto page = "<html><script nonce=\"original\">var ytInitialPlayerResponse = " + metadata + ";</script></html>";
    require(prune_youtube_ads(page, YouTubePayload::document));
    require(page == "<html><script nonce=\"original\">var ytInitialPlayerResponse = " + wanted + ";</script></html>");
    auto incomplete = metadata.substr(0, metadata.size() - 1);
    require(!prune_youtube_ads(incomplete, YouTubePayload::player) && incomplete == metadata.substr(0, metadata.size() - 1));
    std::string unrelated = R"({"adPlacements":[],"test":true})";
    require(!prune_youtube_ads(unrelated, YouTubePayload::player));
    const std::string suffix = ";var meta = document.createElement('meta'); meta.name = 'referrer';</script>";
    const auto prefix = "<script>" + std::string(initialYouTubePlayer);
    auto withMeta = prefix + metadata + suffix;
    require(prune_youtube_ads(withMeta, YouTubePayload::document) && withMeta == prefix + wanted + suffix);
    auto partial = prefix + metadata + ";var meta";
    require(!prune_youtube_ads(partial, YouTubePayload::document) && partial == prefix + metadata + ";var meta");
    for (std::string other : {R"({"videoDetails":"title","adSlots":[1]})",
                              R"({"videoDetails":{},"playerAds":"description","adSlots":{"name":"keep"}})"}) {
        const auto original = other;
        require(!prune_youtube_ads(other, YouTubePayload::player) && other == original);
    }
    auto watch = "{\"playerResponse\":" + metadata + ",\"nextResponse\":{\"adSlots\":[1]}}";
    require(prune_youtube_ads(watch, YouTubePayload::player));
    require(watch == "{\"playerResponse\":" + wanted + ",\"nextResponse\":{\"adSlots\":[1]}}");
    const std::string navigation = "{\"endpoint\":{\"watchEndpoint\":{\"unserializedPrefetchData\":{\"playerResponse\":";
    auto prefetched = ")]}'\n" + navigation + metadata + ",\"continuation\":\"retain\"}}}}";
    require(prune_youtube_ads(prefetched, YouTubePayload::player));
    require(prefetched == ")]}'\n" + navigation + wanted + ",\"continuation\":\"retain\"}}}}");
    auto batch = "[{\"response\":{\"playerResponse\":" + metadata + "}},{" + std::string("\"adSlots\":[1]}]");
    require(prune_youtube_ads(batch, YouTubePayload::player));
    require(batch == "[{\"response\":{\"playerResponse\":" + wanted + "}},{\"adSlots\":[1]}]");
    auto truncated = "[" + metadata;
    require(!prune_youtube_ads(truncated, YouTubePayload::player) && truncated == "[" + metadata);
    const std::string adReel = R"({"command":{"reelWatchEndpoint":{"videoId":"ad","adClientParams":{"isAd":true}}}})";
    const std::string organicReel = R"({"command":{"reelWatchEndpoint":{"videoId":"organic","adClientParams":{"isAd":false}}}})";
    const std::string otherEntry = R"({"command":{"otherEndpoint":{"adClientParams":{"isAd":true}}}})";
    std::string reels = "{\"entries\":[" + adReel + "," + organicReel + "],\"continuation\":\"page2\"}";
    require(prune_youtube_ads(reels, YouTubePayload::player) &&
        reels == "{\"entries\":[" + organicReel + "],\"continuation\":\"page2\"}");
    std::string reelWrapper = ")]}'\n{\"reelWatchSequenceResponse\":{\"entries\":[" + otherEntry + "," + adReel + "]}}";
    require(prune_youtube_ads(reelWrapper, YouTubePayload::player) &&
        reelWrapper == ")]}'\n{\"reelWatchSequenceResponse\":{\"entries\":[" + otherEntry + "]}}");
    auto embedded = "<script nonce=\"nonce\">" + std::string(initialYouTubeReels) + R"('\x7b\x22entries\x22:\x5b)" +
        adReel + "," + organicReel + R"(\x5d,\x22text\x22:\x22\ud83e\uddc0\x3c/script\x3e\x22\x7d';</script>)";
    const auto originalEmbedded = embedded;
    require(!prune_youtube_ads(embedded, YouTubePayload::document) && embedded == originalEmbedded);
    require(prune_youtube_ads(embedded, YouTubePayload::shortsDocument));
    require(embedded.find(adReel) == std::string::npos && embedded.find(organicReel) != std::string::npos &&
        embedded.find("\xf0\x9f\xa7\x80\\x3c/script>") != std::string::npos);

    const std::string header = "CONNECT Googleads.g.Doubleclick.Net:443 HTTP/1.1\r\nHost: googleads.g.doubleclick.net:443\r\n\r\n";
    require(parse_connect_request(std::string_view(header).substr(0, header.size() - 1)).status ==
            ConnectParseStatus::incomplete);
    const auto connect = parse_connect_request(header + "TLS bytes");
    require(connect.status == ConnectParseStatus::ready && connect.port == 443 &&
            connect.host == "googleads.g.doubleclick.net" && connect.headerBytes == header.size());
    require(policy.connect_action(connect.host) == ConnectAction::block);
    require(parse_connect_request("CONNECT [2001:db8::1]:443 HTTP/1.1\r\n\r\n").host == "2001:db8::1");
    require(parse_connect_request("CONNECT a.example:65536 HTTP/1.1\r\n\r\n").status == ConnectParseStatus::invalid);
    require(parse_connect_request("CONNECT a@b.example:443 HTTP/1.1\r\n\r\n").status == ConnectParseStatus::invalid);
    require(parse_connect_request("CONNECT a.example:443 HTTP/1.1\r\nContent-Length: 1\r\n\r\n").status == ConnectParseStatus::invalid);
    require(parse_connect_request("CONNECT a.example:443 HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n").status == ConnectParseStatus::invalid);
    require(parse_connect_request(std::string(16384, 'x')).status == ConnectParseStatus::invalid);
    require(parse_connect_request("GET http://a.example/ HTTP/1.1\r\n\r\n").status == ConnectParseStatus::otherMethod);

    const WindowsProxy previous{PROXY_TYPE_DIRECT | PROXY_TYPE_AUTO_DETECT, L"disabled:3128", L"<local>", L""};
    const auto installed = with_guard_pac(previous, L"http://127.0.0.1:32123/fw3guard.pac");
    require(installed.has_auto_config() && !installed.has_auto_detection());
    require(restore_guard_pac(installed, installed, previous) == previous);
    auto refreshed = installed;
    refreshed.autoConfigUrl += L"?v=12345";
    require(restore_guard_pac(refreshed, installed, previous) == previous);
    refreshed.autoConfigUrl += L"&other=yes";
    require(!restore_guard_pac(refreshed, installed, previous));
    auto externallyChanged = installed;
    externallyChanged.autoConfigUrl = L"https://configured.example/proxy.pac";
    require(!restore_guard_pac(externallyChanged, installed, previous));
    externallyChanged = installed;
    externallyChanged.proxyServer = L"newproxy:3128";
    externallyChanged.flags |= PROXY_TYPE_PROXY;
    const auto restored = restore_guard_pac(externallyChanged, installed, previous);
    require(restored && restored->has_manual_proxy() && !restored->has_auto_config() &&
            restored->autoConfigUrl.empty() && restored->proxyServer == L"newproxy:3128");
}
