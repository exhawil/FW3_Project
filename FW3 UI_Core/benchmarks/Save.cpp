#include "Fw3Save.hpp"
#include "Fw3Data.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#pragma comment(lib,"windowscodecs.lib")
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <thread>

namespace ui = fw3::ui;
namespace fs = std::filesystem;

struct Scratch {
    fs::path dir;
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(dir,ec);
    }
};

using Record = std::array<DWORD,9>;
static constexpr Record original{3,0,1,2,4,5,6,7,1000};

static bool matches(const fs::path& path, const Record& expected) {
    Record value{};
    std::ifstream in(path,std::ios::binary);
    return in.read(reinterpret_cast<char*>(&value),sizeof(value)) &&
        value==expected && in.peek()==EOF;
}

static HANDLE reader(const fs::path& path, DWORD share) {
    return CreateFileW(path.c_str(),GENERIC_READ,share,nullptr,OPEN_EXISTING,0,nullptr);
}

static bool save(const fs::path& dir) {
    ui::SaveSelection target{};
    target.path = dir/L"file.bin";
    Record updated = original;
    updated.back() = 13;
    auto write = [](IStream* stream,void* context)->HRESULT {
        ULONG n{};
        const HRESULT hr = stream->Write(context,sizeof(Record),&n);
        return FAILED(hr) ? hr : (n==sizeof(Record) ? S_OK : STG_E_WRITEFAULT);
    };
    Record seed = original;
    if (ui::write_save_file(target,write,&seed)!=S_OK ||
        SUCCEEDED(ui::write_save_file(target,write,&updated)) || !matches(target.path,original)) return false;
    target.replace = true;
    auto interrupt = [](IStream* stream,void* context)->HRESULT {
        ULONG n{};
        HRESULT hr = stream->Write(context,7,&n);
        return FAILED(hr) ? hr : STG_E_MEDIUMFULL;
    };
    if (ui::write_save_file(target,interrupt,&updated)!=STG_E_MEDIUMFULL || !matches(target.path,original))
        return false;
    HANDLE lock = reader(target.path,FILE_SHARE_READ);
    if (lock==INVALID_HANDLE_VALUE) return false;
    bool blocked = FAILED(ui::write_save_file(target,write,&updated));
    CloseHandle(lock);
    if (!blocked || !matches(target.path,original) ||
        ui::write_save_file(target,write,&updated)!=S_OK || !matches(target.path,updated)) return false;
    if (!SetFileAttributesW(target.path.c_str(),FILE_ATTRIBUTE_READONLY)) return false;
    const bool denied = !fw3::data::write_file_atomic(target.path,original.data(),sizeof(original));
    if (!SetFileAttributesW(target.path.c_str(),FILE_ATTRIBUTE_NORMAL) || !denied ||
        fw3::data::write_file_atomic(target.path,nullptr,1) || !matches(target.path,updated)) return false;
    return fs::remove(target.path) && fs::is_empty(dir);
}

static bool conflicts(const fs::path& dir) {
    ui::SaveSelection target{};
    target.path=dir/L"conflict.bin";
    Record other=original;
    other.back()=123;
    struct Job {
        ui::SaveSelection* target;
        const Record* other;
        int mode;
        int calls{};
        bool injected{};
    } job{&target,&other,0};
    auto write=[](IStream* stream,void* context)->HRESULT {
        auto& j=*static_cast<Job*>(context);
        ++j.calls;
        ULONG n{};
        const ULONG length=j.mode==1?7:sizeof(original);
        const auto hr=stream->Write(original.data(),length,&n);
        if(hr!=S_OK || n!=length) return STG_E_WRITEFAULT;
        if(j.mode==1) return S_FALSE;
        if(j.mode==2) j.target->replace=true;
        if(j.mode>=2) {
            const auto& path=j.target->path;
            if(j.mode==8) {
                WIN32_FILE_ATTRIBUTE_DATA data{};
                if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)) return E_FAIL;
                Sleep(20);
                const auto f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
                if(f==INVALID_HANDLE_VALUE) return E_FAIL;
                DWORD bytes{};
                j.injected=WriteFile(f,j.other->data(),sizeof(Record),&bytes,nullptr) &&
                    bytes==sizeof(Record) && SetFileTime(f,nullptr,nullptr,&data.ftLastWriteTime);
                CloseHandle(f);
            } else if(j.mode==4) {
                std::ofstream file(path,std::ios::binary|std::ios::trunc);
                file.write("edit",4);
                file.close();
                j.injected=file.good();
            } else if(j.mode==5) {
                j.injected=DeleteFileW(path.c_str())!=FALSE;
            } else {
                const auto temp=path.parent_path()/L"concurrent.bin";
                if(!fw3::data::write_file_atomic(temp,j.other->data(),sizeof(Record))) return E_FAIL;
                if(j.mode==6) {
                    WIN32_FILE_ATTRIBUTE_DATA data{};
                    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data)) return E_FAIL;
                    const auto f=CreateFileW(temp.c_str(),FILE_WRITE_ATTRIBUTES,0,nullptr,OPEN_EXISTING,0,nullptr);
                    if(f==INVALID_HANDLE_VALUE) return E_FAIL;
                    const bool stamped=SetFileTime(f,nullptr,nullptr,&data.ftLastWriteTime)!=FALSE;
                    CloseHandle(f);
                    if(!stamped) return E_FAIL;
                }
                j.injected=MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)!=FALSE;
            }
            if(!j.injected) return E_FAIL;
        }
        return S_OK;
    };
    bool ok=true;
    for(int mode=1;mode<=8;++mode) {
        if(mode!=2 && mode!=7 && !fw3::data::write_file_atomic(target.path,
            mode==1?other.data():original.data(),sizeof(Record))) return false;
        target.replace=mode!=2;
        job.mode=mode;
        job.injected=false;
        const auto hr=ui::write_save_file(target,write,&job);
        const bool preserved=mode==5?!fs::exists(target.path):mode==4?fs::file_size(target.path)==4:matches(target.path,other);
        std::printf("conflict=%d injected=%d preserved=%d result=%08lx\n",mode,job.injected,preserved,hr);
        ok &= (mode==1 || job.injected) && preserved && FAILED(hr);
        fs::remove(target.path);
        if(!fs::is_empty(dir)) return false;
    }
    using Clock=std::chrono::steady_clock;
    job.mode=0;
    target.replace=false;
    if(ui::write_save_file(target,write,&job)!=S_OK) return false;
    for(bool replace:{false,true}) {
        target.replace=replace;
        job.calls=0;
        std::array<double,64> times{};
        for(auto& time:times) {
            const auto start=Clock::now();
            const auto hr=ui::write_save_file(target,write,&job);
            time=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
            if(SUCCEEDED(hr)!=replace) return false;
        }
        std::sort(times.begin(),times.end());
        std::printf("replace=%d calls=%d us=%.1f/%.1f\n",replace,job.calls,times[32],times[60]);
        ok &= job.calls==(replace?64:0) && matches(target.path,original);
    }
    return fs::remove(target.path) && fs::is_empty(dir) && ok;
}

static bool simultaneous(const fs::path& dir) {
    ui::SaveSelection target{};
    target.path=dir/L"simultaneous.bin";
    target.replace=true;
    struct Work {
        Record record;
        HANDLE ready,peer;
        HRESULT result=E_FAIL;
        bool encoded=false;
    };
    const auto write=[](IStream* stream,void* context)->HRESULT {
        auto& job=*static_cast<Work*>(context);
        ULONG written{};
        if(stream->Write(job.record.data(),sizeof(Record),&written)!=S_OK || written!=sizeof(Record)) return E_FAIL;
        SetEvent(job.ready);
        if(WaitForSingleObject(job.peer,5000)!=WAIT_OBJECT_0) return E_FAIL;
        job.encoded=true;
        return S_OK;
    };
    int both=0,neither=0;
    for(int i=0;i<16;++i) {
        if(!fw3::data::write_file_atomic(target.path,original.data(),sizeof(original))) return false;
        HANDLE left=CreateEventW(nullptr,TRUE,FALSE,nullptr),right=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!left || !right) return false;
        Work a{original,left,right},b{original,right,left};
        a.record.back()=11;
        b.record.back()=22;
        std::thread other([&] { b.result=ui::write_save_file(target,write,&b); });
        a.result=ui::write_save_file(target,write,&a);
        other.join();
        CloseHandle(left);
        CloseHandle(right);
        if(!a.encoded || !b.encoded) return false;
        if(SUCCEEDED(a.result) && SUCCEEDED(b.result)) ++both;
        else if(FAILED(a.result) && FAILED(b.result)) ++neither;
        else if(!matches(target.path,SUCCEEDED(a.result)?a.record:b.record)) return false;
        fs::remove(target.path);
        if(!fs::is_empty(dir)) return false;
    }
    std::printf("simultaneous=16 both=%d neither=%d\n",both,neither);
    return !both && !neither;
}

static bool image(const fs::path& dir) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) return false;
    ui::SaveSelection target{};
    target.path = dir/L"encoded.png";
    static constexpr BYTE pixels[]{1,2,3,4,5,6,7,8,9,10,11,12};
    auto encode = [](IStream* stream,void* context)->HRESULT {
        auto* api = static_cast<IWICImagingFactory*>(context);
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        auto format = GUID_WICPixelFormat24bppBGR;
        BYTE input[sizeof(pixels)]{};
        std::memcpy(input,pixels,sizeof(input));
        HRESULT hr = api->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder);
        if (SUCCEEDED(hr)) hr = encoder->Initialize(stream,WICBitmapEncoderNoCache);
        if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame,nullptr);
        if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
        if (SUCCEEDED(hr)) hr = frame->SetSize(2,2);
        if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&format);
        if (SUCCEEDED(hr) && format!=GUID_WICPixelFormat24bppBGR) return E_FAIL;
        if (SUCCEEDED(hr)) hr = frame->WritePixels(2,6,sizeof(input),input);
        if (SUCCEEDED(hr)) hr = frame->Commit();
        if (SUCCEEDED(hr)) hr = encoder->Commit();
        return hr;
    };
    if (FAILED(ui::write_save_file(target,encode,factory.Get()))) return false;
    target.replace = true;
    if (FAILED(ui::write_save_file(target,encode,factory.Get()))) return false;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    BYTE decoded[sizeof(pixels)]{};
    if (FAILED(factory->CreateDecoderFromFilename(target.path.c_str(),nullptr,GENERIC_READ,
        WICDecodeMetadataCacheOnLoad,&decoder)) || FAILED(decoder->GetFrame(0,&frame)) ||
        FAILED(frame->CopyPixels(nullptr,6,sizeof(decoded),decoded)) ||
        std::memcmp(pixels,decoded,sizeof(decoded))) return false;
    frame.Reset();
    decoder.Reset();
    return fs::remove(target.path) && fs::is_empty(dir);
}

static bool snapshots(const fs::path& dir) {
    const auto path = dir/L"snapshot.bin";
    Record latest{};
    if (!fw3::data::write_file_atomic(path,latest.data(),sizeof(latest))) return false;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    for (DWORD i=1;i<=128;++i) {
        HANDLE held = reader(path,FILE_SHARE_READ | FILE_SHARE_DELETE);
        if (held==INVALID_HANDLE_VALUE) return false;
        Record next{}, old{};
        next.fill(i);
        DWORD n{};
        bool ok = fw3::data::write_file_atomic(path,next.data(),sizeof(next)) &&
            ReadFile(held,&old,sizeof(old),&n,nullptr) && n==sizeof(old) &&
            old==latest && matches(path,next);
        CloseHandle(held);
        if (!ok) return false;
        latest = next;
    }
    std::printf("snapshots=128 elapsed_ms=%.1f\n",
        std::chrono::duration<double,std::milli>(Clock::now()-start).count());
    return fs::remove(path) && fs::is_empty(dir);
}

static bool toolbar(const fs::path& dir) {
    ui::Context core;
    if (!core.update_resources(96,ui::Theme::light)) return false;
    auto path = dir/L"toolbar.dat";
    auto wrong = dir/L"changed.dat";
    bool ok = true;
    for (int mode=0;mode<4;++mode) {
        if (!fw3::data::write_file_atomic(path,original.data(),sizeof(original))) return false;
        auto host = CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP,
            20,20,460,44,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!host) return false;
        ShowWindow(host,SW_SHOWNOACTIVATE);
        ui::ToolbarLayout bar;
        auto name = path.wstring();
        bar.attach_file(host,core,name.c_str());
        if (mode==1) wrong.native().copy(name.data(),name.size());
        const ui::ToolbarLayout::Group command{{nullptr,80}};
        bar.place(core.rect(8,4,440,32),{command,command});
        const auto a = bar.group(0), b = bar.group(1);
        HANDLE held = INVALID_HANDLE_VALUE;
        if (mode>=2) {
            held = reader(path,FILE_SHARE_READ | (mode==2 ? FILE_SHARE_DELETE : 0));
            if (held==INVALID_HANDLE_VALUE) return false;
        }
        const auto y = (a.top+a.bottom)/2;
        SendMessageW(host,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(a.left+3,y));
        SendMessageW(host,WM_LBUTTONUP,0,MAKELPARAM(b.right-1,y));
        DestroyWindow(host);
        if (held!=INVALID_HANDLE_VALUE) {
            Record snapshot{};
            DWORD n{};
            ok &= ReadFile(held,&snapshot,sizeof(snapshot),&n,nullptr) && n==sizeof(snapshot) && snapshot==original;
            CloseHandle(held);
        }
        Record expected = original;
        if (mode!=3) std::swap(expected[1],expected[2]);
        bool persisted = matches(path,expected);
        bool redirected = fs::exists(wrong);
        std::printf("mode=%d expected=%d redirected=%d\n",mode,persisted,redirected);
        ok &= persisted && !redirected;
        if (redirected) fs::remove(wrong);
        fs::remove(path);
        ok &= fs::is_empty(dir);
    }
    return ok;
}

static int interrupt_writer() {
    ui::SaveSelection target{};
    target.path = fs::current_path()/L"interrupted.bin";
    if (!matches(target.path,original)) return 4;
    target.replace = true;
    auto stop = [](IStream* stream,void*)->HRESULT {
        ULONG n{};
        const DWORD value = MAXDWORD;
        if (stream->Write(&value,sizeof(value),&n)!=S_OK || n!=sizeof(value)) return STG_E_WRITEFAULT;
        ExitProcess(73); // No stack unwinding or stream destructor.
    };
    return FAILED(ui::write_save_file(target,stop,nullptr)) ? 5 : 6;
}

static bool interrupted_save(const fs::path& dir) {
    auto path = dir/L"interrupted.bin";
    if (!fw3::data::write_file_atomic(path,original.data(),sizeof(original))) return false;
    wchar_t exe[32768]{};
    DWORD len = GetModuleFileNameW(nullptr,exe,static_cast<DWORD>(std::size(exe)));
    if (!len || len>=std::size(exe)) return false;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION pi{};
    wchar_t args[] = L"save-test --interrupt-writer";
    if (!CreateProcessW(exe,args,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,dir.c_str(),&startup,&pi))
        return false;
    CloseHandle(pi.hThread);
    DWORD code{};
    const bool stopped = WaitForSingleObject(pi.hProcess,30000)==WAIT_OBJECT_0 &&
                         GetExitCodeProcess(pi.hProcess,&code) && code==73;
    CloseHandle(pi.hProcess);
    bool preserved = matches(path,original);
    size_t temporary = 0;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().filename().native().starts_with(L".fw3-save-")) ++temporary;
    std::printf("interrupted=%d preserved=%d temporary=%zu\n",stopped,preserved,temporary);
    return stopped && preserved && !temporary;
}

int wmain(int argc,wchar_t** argv) {
    if (argc==2 && !std::wcscmp(argv[1],L"--interrupt-writer")) return interrupt_writer();
    GUID id{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,name,39)) return 2;
    auto path = fs::temp_directory_path()/name;
    if (!fs::create_directory(path)) return 3;
    Scratch scratch{path};
    bool ok = save(path);
    std::printf("save=%d\n",ok);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 7;
    const bool encoded = image(path);
    CoUninitialize();
    std::printf("png=%d\n",encoded);
    ok &= encoded;
    ok &= conflicts(path);
    ok &= simultaneous(path);
    ok &= snapshots(path);
    if (argc==2 && !std::wcscmp(argv[1],L"--window")) ok &= toolbar(path);
    ok &= interrupted_save(path);
    return ok ? 0 : 1;
}
