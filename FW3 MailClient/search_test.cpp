#include "mail.hpp"
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace mail;
void check(bool valid) {
    if (!valid) throw std::runtime_error("mail search regression");
}

void compare(const SummarySearch& actual,const SummarySearch& expected) {
    check(actual.ids == expected.ids && actual.revision == expected.revision &&
        actual.searchIndexMissing == expected.searchIndexMissing && actual.groups.size() == expected.groups.size());
    for (size_t i=0; i<expected.groups.size(); ++i)
        check(actual.groups[i].day == expected.groups[i].day && actual.groups[i].count == expected.groups[i].count);
}

// No mailbox contents or query text are emitted. Only open read snapshots.
void benchmark(const fs::path& file,const std::string& query) {
    if (query.empty() || !fs::is_regular_file(file)) throw std::runtime_error("Expected a mailbox and nonempty query");
    MailSearchCache cache;
    const auto longer = query + "x";
    const SummaryFilter filter{inbox,query,false,false,SummaryOrder::date,true};
    const SummaryFilter next{inbox,longer,false,false,SummaryOrder::date,true};
    using Clock = std::chrono::steady_clock;
    std::puts("pass,matches,uncached_ms,revisit_ms");
    for (int i=0; i<5; ++i) {
        const auto before = Clock::now();
        const auto expected = Store::search_summaries(file,filter);
        const auto scan = Clock::now()-before;
        if (!i) compare(Store::search_summaries(file,filter,{},&cache),expected);
        Store::search_summaries(file,next,{},&cache);
        const auto start = Clock::now();
        const auto actual = Store::search_summaries(file,filter,{},&cache);
        const auto elapsed = Clock::now()-start;
        compare(actual,expected);
        std::printf("%d,%zu,%.3f,%.3f\n",i+1,actual.ids.size(),
            std::chrono::duration<double,std::milli>(scan).count(),
            std::chrono::duration<double,std::milli>(elapsed).count());
    }
}

void exercise(const fs::path& directory) {
    {
        const auto path = directory / "local-day.fw3mail";
        Store dated(path);
        dated.enable_view_revision();
        for (int hour=0; hour<24; ++hour) {
            const auto clock = std::to_string(100+hour).substr(1);
            dated.save(inbox,"From: sender@example.invalid\r\nDate: Tue, 29 Dec 2026 "+clock+
                ":52:00 +0000\r\nSubject: midnight\r\n\r\nbody");
        }
        for (bool ascending : {false,true}) {
            const auto browse = Store::browse_summaries(path,{inbox,"",false,ascending});
            const auto search = Store::search_summaries(path,{inbox,"midnight",false,ascending});
            check(search.ids.size()==24 && browse.groups.size()==search.groups.size());
            int index=0;
            for (size_t i=0;i<browse.groups.size();++i) {
                const auto& group = browse.groups[i];
                check(group.day==search.groups[i].day && group.count==search.groups[i].count);
                for (Id n=0;n<group.count;++n,++index) {
                    SYSTEMTIME utc{2026,12,0,29,static_cast<WORD>(ascending ? index : 23-index),52},local{};
                    check(SystemTimeToTzSpecificLocalTime(nullptr,&utc,&local));
                    check(group.day=="202612"+std::to_string(local.wDay));
                }
            }
            check(index==24);
        }
    }
    const auto file = directory / "fixture.fw3mail";
    Store store(file);
    store.enable_view_revision();
    const auto add = [&](std::string_view folder, std::string subject) {
        return store.save(folder,"From: Sender <sender@example.invalid>\r\nTo: Target <target@example.invalid>\r\n"
            "Subject: " + subject + "\r\n\r\nbody\r\n");
    };
    MailSearchCache cache;
    auto search = [&](SummaryFilter filter) {
        const auto actual = Store::search_summaries(file,filter,{},&cache);
        const auto expected = Store::search_summaries(file,filter);
        compare(actual,expected);
        return actual.ids.size();
    };
    for (int n=0; n<32; ++n) add(inbox,std::string(n,'x')+"sToCk[12345678]Z");
    add(inbox,"stock{12345678}z");
    add("Archive","stock-a");
    for (int pass=0; pass<2; ++pass) {
        if (pass) store.rebuild_search({});
        check(search({inbox,"stock"}) == 33);
        check(search({inbox,"stock["}) == 32);
        check(search({inbox,"stock[12345678]z"}) == 32);
        check(search({inbox,"stock"}) == 33);
        check(search({inbox,"stock",false,true,SummaryOrder::sender,true}) == 34);
        check(search({inbox,"target",false,false,SummaryOrder::date,true,SearchField::sender}) == 0);
        check(search({inbox,"target",false,false,SummaryOrder::date,true,SearchField::recipients}) == 34);
        std::stop_source stop;
        stop.request_stop();
        check(Store::search_summaries(file,{inbox,"stock"},stop.get_token(),&cache).ids.empty());
        check(search({inbox,"stock"}) == 33);
    }
    check(search({inbox,"newmail",true}) == 0);
    const auto id = add(inbox,"newmail");
    check(search({inbox,"newmail",true}) == 1);
    store.mark(id,false);
    check(search({inbox,"newmail",true}) == 0);
    check(search({inbox,"newmail"}) == 1);
    const auto other = directory / "second.fw3mail";
    Store second(other);
    second.enable_view_revision();
    check(Store::search_summaries(other,{inbox,"newmail"},{},&cache).ids.empty());
}
}

int wmain(int argc,wchar_t** argv) {
    if (argc != 1) {
        if (argc == 4 && std::wstring_view(argv[1]) == L"--benchmark") {
            try { benchmark(argv[2],mail::utf8(argv[3])); return 0; }
            catch (const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 1; }
        }
        std::puts("fw3_mail_search_test [--benchmark MAILBOX QUERY]");
        return argc == 2 && std::wstring_view(argv[1]) == L"--help" ? 0 : 2;
    }
    const auto dir = fs::temp_directory_path() / ("fw3-mail-search-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    int status = 0;
    try { exercise(dir); }
    catch (const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); status = 1; }
    fs::remove_all(dir);
    if (!status) std::puts("Mail search regression tests passed");
    return status;
}
