#include "../../FW3 Search/preview.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <oleacc.h>
#include <wrl/client.h>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")

using Clock=std::chrono::steady_clock;
namespace fs=std::filesystem;
namespace ui=fw3::ui;

static double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}

static bool run(HWND host,const fs::path& root,const ui::Context& core) {
    unsigned counts=0;
    ui::PreviewPane pane;
    if (!pane.create(host,core)) return false;
    const auto window=pane.window();
    MoveWindow(window,0,0,400,320,TRUE);
    ShowWindow(window,SW_SHOWNA);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    std::wstring text=L"Loading 123";
    pane.message(text.c_str());
    UpdateWindow(window);
    auto hash=[&] {
        auto dc=GetDC(window);
        unsigned long long value=1;
        for (int y=145;y<175;++y) for (int x=150;x<250;x+=3)
            value=value*1099511628211ull+GetPixel(dc,x,y);
        ReleaseDC(window,dc);
        return value;
    };
    auto before=hash();
    text.assign(text.size(),L'X');
    RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    Microsoft::WRL::ComPtr<IAccessible> acc;
    if (FAILED(AccessibleObjectFromWindow(window,static_cast<DWORD>(OBJID_CLIENT),
        IID_IAccessible,reinterpret_cast<void**>(acc.GetAddressOf())))) return false;
    wchar_t caption[128]{};
    auto named=[&](const wchar_t* value) {
        VARIANT self{};
        self.vt=VT_I4;
        self.lVal=CHILDID_SELF;
        BSTR name{};
        bool result=SUCCEEDED(acc->get_accName(self,&name)) && name && !std::wcscmp(name,value) &&
                    GetWindowTextW(window,caption,128)>0 && std::wcscmp(caption,value)==0;
        SysFreeString(name);
        return result;
    };
    bool stable=hash()==before && named(L"Loading 123");
    pane.archive({{L"sample.png",123,false}},1);
    UpdateWindow(window);
    const auto list=FindWindowExW(window,nullptr,WC_LISTVIEWW,nullptr);
    if (!list || !IsWindowVisible(list)) return false;
    if (!SetWindowSubclass(list,[](HWND w,UINT msg,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref)->LRESULT {
        if (msg==LVM_SETITEMCOUNT) ++*reinterpret_cast<unsigned*>(ref);
        return DefSubclassProc(w,msg,a,b);
    },1,reinterpret_cast<DWORD_PTR>(&counts))) return false;
    pane.message(L"Loading");
    UpdateWindow(window);
    counts=0;
    const auto start=Clock::now();
    for (int i=0;i<200;++i) pane.message(L"Loading");
    const auto repeat=elapsed(start);
    const bool dirty=GetUpdateRect(window,nullptr,FALSE)!=0;
    std::printf("stable=%d repeat_ms=%.3f list_updates=%u dirty=%d\n",stable,repeat,counts,dirty);
    preview::Loader loader(host,root);
    auto load=[&](unsigned count,UINT expected) {
        auto start=Clock::now();
        for (unsigned i=0;i<count;++i) {
            pane.message(L"Loading");
            loader.select(root/(i+1==count && expected==128 ? L"128.png" : L"32.png"),{256,256});
        }
        MSG msg{};
        while (elapsed(start)<5000) {
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message==preview::readyMessage && msg.hwnd==host) {
                    auto result=loader.take();
                    if (!result) continue;
                    if (result->error || result->image.width!=expected || result->image.height!=expected)
                        return -1.0;
                    pane.image(result->image);
                    UpdateWindow(window);
                    GdiFlush();
                    return elapsed(start);
                }
                DispatchMessageW(&msg);
            }
            MsgWaitForMultipleObjectsEx(0,nullptr,100,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        }
        return -1.0;
    };
    std::array<double,11> times{};
    for (size_t i=0;i<times.size();++i) {
        Sleep(90);
        times[i]=load(1,i%2 ? 32 : 128);
        if (times[i]<0) { std::puts("selection failed"); return false; }
    }
    std::sort(times.begin(),times.end());
    const auto burst=load(100,128);
    std::printf("single_ms=%.3f burst_ms=%.3f list_updates=%u\n",times[5],burst,counts);
    loader.select(root/L"32.png",{256,256});
    loader.cancel();
    Sleep(120);
    const bool cancelled=!loader.take() && named(L"이미지 미리 보기");
    pane.image({});
    UpdateWindow(window);
    const auto error=hash();
    pane.image({1,1,false,{0xff22cc44}});
    UpdateWindow(window);
    const bool changed=hash()!=error;
    pane.image({});
    UpdateWindow(window);
    const bool restored=error==hash() && named(L"이미지를 표시할 수 없습니다.");
    pane.image({1,1,false,{0xff22cc44}});
    const auto immediate=hash();
    UpdateWindow(window);
    const auto green=hash();
    bool clean=immediate==error || immediate==green;
    pane.message(L"Loading");
    const auto immediateText=hash();
    UpdateWindow(window);
    const auto loading=hash();
    std::printf("error=%llx after_image=%llx green=%llx after_message=%llx loading=%llx\n",
        error,immediate,green,immediateText,loading);
    clean &= immediateText==green || immediateText==loading;
    pane.image({1,1,true,{0x00000000}});
    UpdateWindow(window);
    auto dc=GetDC(window);
    const auto alpha=GetPixel(dc,200,160);
    ReleaseDC(window,dc);
    clean &= alpha==core.colors().surface;
    std::printf("transition=%d alpha=%08lx surface=%08lx\n",clean,alpha,core.colors().surface);
    std::printf("cancelled=%d changed=%d restored=%d\n",cancelled,changed,restored);
    const bool noListWork=counts==0;
    pane.archive({{L"correct.png",456,false}},1);
    UpdateWindow(window);
    return clean && cancelled && noListWork && changed && restored && named(L"압축 파일 미리 보기") && IsWindowVisible(list) && ListView_GetItemCount(list)==1 &&
           stable && !dirty && burst>0;
}

int wmain(int argc,wchar_t** argv) {
    if (argc!=3 || wcscmp(argv[1],L"--window")) return 1;
    ui::Context core;
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&cc) || !core.update_resources(96,ui::Theme::light)) return 2;
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        60,60,400,320,nullptr,nullptr,nullptr,nullptr);
    if (!host) return 3;
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 5;
    bool ok=run(host,fs::absolute(argv[2]),core);
    DestroyWindow(host);
    CoUninitialize();
    return ok ? 0 : 4;
}
