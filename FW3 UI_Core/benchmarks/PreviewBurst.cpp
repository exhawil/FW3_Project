#include "../../FW3 Search/preview.hpp"
#include "Fw3PreviewWire.hpp"
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <memory>

using Clock=std::chrono::steady_clock;
namespace fs=std::filesystem;
namespace ui=fw3::ui;
using Handle=std::unique_ptr<void,decltype(&CloseHandle)>;

static int producer(const fs::path& path) {
    const auto output=GetStdHandle(STD_OUTPUT_HANDLE);
    fw3::preview_wire::ImageHeader header{fw3::preview_wire::imageMagic,1,1,0};
    const DWORD data[]{path.filename()==L"stall.png" ? 0xff000000u : 0xff223344u,0};
    DWORD written{};
    if (!WriteFile(output,&header,sizeof(header),&written,nullptr)) return 4;
    const DWORD bytes=path==L"extra.png" ? 5 : path==L"short.png" ? 3 : 4;
    if (!WriteFile(output,data,bytes,&written,nullptr)) return 5;
    if (path.filename()==L"stall.png") {
        Handle wrote(OpenEventW(EVENT_MODIFY_STATE,FALSE,path.parent_path().c_str()),CloseHandle);
        if (!wrote || !SetEvent(wrote.get())) return 7;
        Sleep(5000);
    }
    return path==L"failed.png" ? 6 : 0;
}

static auto wait_result(HWND host,preview::Loader& loader) {
    MSG msg{};
    const auto deadline=Clock::now()+std::chrono::seconds(6);
    while (Clock::now()<deadline) {
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.hwnd==host && msg.message==preview::readyMessage) {
                auto result=loader.take();
                if (result) return result;
            } else DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjectsEx(0,nullptr,100,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    return std::optional<preview::Result>{};
}

static bool invalid_outputs(HWND host,const fs::path& programs) {
    preview::Loader loader(host,programs);
    bool ok=true;
    for (auto path:{L"valid.png",L"short.png",L"extra.png",L"failed.png"}) {
        loader.select(path,{128,128});
        auto result=wait_result(host,loader);
        const bool valid=result && !result->error && result->image.width==1;
        std::printf("%ls accepted=%d\n",path,valid);
        ok &= result.has_value() && (valid==(std::wstring_view(path)==L"valid.png"));
    }
    // Stop a decoder after all pixels arrived but before stdout closes.
    const auto name=L"FW3.Preview.Test."+std::to_wstring(GetCurrentProcessId());
    Handle signal(CreateEventW(nullptr,TRUE,FALSE,name.c_str()),CloseHandle);
    if (!signal || GetLastError()==ERROR_ALREADY_EXISTS) return false;
    loader.select(fs::path(name)/L"stall.png",{128,128});
    if (WaitForSingleObject(signal.get(),3000)!=WAIT_OBJECT_0) return false;
    const auto start=Clock::now();
    loader.select(L"valid.png",{128,128});
    auto next=wait_result(host,loader);
    const auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    std::printf("cancelled_stall_ms=%.2f\n",elapsed);
    return ok && next && !next->error && next->image.width==1 && next->image.pixels.size()==1 &&
           next->image.pixels[0]==0xff223344 && elapsed<3000;
}

static DWORD launched(HANDLE job) {
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION stats{};
    if (!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&stats,sizeof(stats),nullptr))
        return 0;
    return stats.TotalProcesses;
}

static double ms(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}

static bool run(HWND host,HANDLE job,const fs::path& root,const ui::Context& ui) {
    ui::PreviewPane pane;
    if (!pane.create(host,ui)) return false;
    MoveWindow(pane.window(),0,0,400,320,FALSE);
    ShowWindow(pane.window(),SW_SHOWNA);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    preview::Loader loader(host,root);
    for (DWORD gap:{0u,8u,28u,0u}) {
        const int count=gap ? 8 : 100;
        Sleep(100);
        const auto before=launched(job);
        auto last=Clock::now();
        double interval=0;
        for (int i=0;i<count;++i) {
            if (gap && i) Sleep(gap);
            if (i) interval+=ms(last);
            last=Clock::now();
            pane.message(L"Loading");
            loader.select(root/(i==count-1 ? L"128.png" : L"32.png"),{256,256});
        }
        auto result=wait_result(host,loader);
        if (!result || result->error || result->image.width!=128 || result->image.height!=128) return false;
        pane.image(result->image);
        UpdateWindow(pane.window());
        GdiFlush();
        const auto elapsed=ms(last);
        auto children=launched(job)-before;
        std::printf("gap=%lu actual=%.2f last_ms=%.3f children=%lu\n",
            gap,interval/(count-1),elapsed,children);
        if (!children) return false;
    }
    loader.select(root/L"partial.zip",{256,256});
    auto archive=wait_result(host,loader);
    if (!archive || archive->error || !archive->archive) return false;
    std::printf("archive=%zu/%zu\n",archive->entries.size(),archive->total);
    return archive->total==4500 && archive->entries.size()==4096 &&
           archive->entries.front().name==L"item-0000.txt" &&
           archive->entries.back().name==L"item-4095.txt";
}

int wmain(int argc,wchar_t** argv) {
    if (argc==5 && !wcscmp(argv[1],L"preview")) return producer(argv[2]);
    if (argc!=3 || wcscmp(argv[1],L"--window")) return 1;
    Handle job(CreateJobObjectW(nullptr,nullptr),CloseHandle);
    if (!job || !AssignProcessToJobObject(job.get(),GetCurrentProcess())) return 2;
    ui::Context ui;
    if (!ui.update_resources(96,fw3::ui::Theme::light)) return 3;
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        60,60,400,320,nullptr,nullptr,nullptr,nullptr);
    if (!host) return 4;
    const auto root=fs::absolute(argv[2]);
    auto tmp=root/(L"probe-"+std::to_wstring(GetCurrentProcessId()));
    if (!fs::create_directory(tmp)) return 5;
    fs::create_directory(tmp/L"FW3 ImageView");
    const auto path=tmp/L"FW3 ImageView"/L"fw3image.exe";
    fs::copy_file(fs::absolute(argv[0]),path);
    bool ok=invalid_outputs(host,tmp);
    ok &= run(host,job.get(),root,ui);
    DestroyWindow(host);
    fs::remove(path);
    fs::remove(path.parent_path());
    fs::remove(tmp);
    return ok ? 0 : 6;
}
