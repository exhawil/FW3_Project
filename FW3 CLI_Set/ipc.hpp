#include "../FW3 UI_Core/Fw3IpcClient.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <filesystem>
#include <cstring>
#include <oleacc.h>

namespace control {
using namespace fw3::ipc;
using Microsoft::WRL::ComPtr;
inline void check(HRESULT hr) {
    if(FAILED(hr)) throw std::runtime_error("Cannot encode PNG");
}
inline void save_snapshot(HANDLE section,const wchar_t* path) {
    if(std::filesystem::path(path).extension()!=L".png") throw std::invalid_argument("Expected a new .png path");
    std::unique_ptr<void,decltype(&UnmapViewOfFile)> view(MapViewOfFile(section,FILE_MAP_READ,0,0,0),UnmapViewOfFile);
    MEMORY_BASIC_INFORMATION region{};
    if(!view||!VirtualQuery(view.get(),&region,sizeof(region))||region.RegionSize<8)
        throw std::runtime_error("Missing snapshot");
    auto pixels=static_cast<UINT*>(view.get());
    const UINT w=pixels[0],h=pixels[1];
    if(!w||!h||w>65536||h>65536||uint64_t(w)*h*4>std::min<size_t>(UINT_MAX,region.RegionSize-8))
        throw std::runtime_error("Invalid snapshot");
    check(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
    struct Apartment { ~Apartment(){ CoUninitialize(); } } apartment;
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame,nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(w,h));
    auto format=GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    if(format!=GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("PNG format unavailable");
    check(frame->WritePixels(h,w*4,w*h*4,reinterpret_cast<BYTE*>(pixels+2)));
    check(frame->Commit());
    check(encoder->Commit());
    STATSTG info{};
    check(stream->Stat(&info,STATFLAG_NONAME));
    check(stream->Seek({},STREAM_SEEK_SET,nullptr));
    HANDLE file=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot create PNG (file may already exist)");
    Handle output(file,CloseHandle);
    BYTE block[32768];
    for(auto remaining=info.cbSize.QuadPart;remaining;) {
        ULONG n{};
        DWORD written{};
        if(FAILED(stream->Read(block,sizeof(block),&n))||!n||n>remaining||
           !WriteFile(file,block,n,&written,nullptr)||written!=n) {
            output.reset(); DeleteFileW(path);
            throw std::runtime_error("PNG write failed");
        }
        remaining-=n;
    }
}
inline HWND watched{};
inline void CALLBACK notify(HWINEVENTHOOK,DWORD event,HWND w,LONG object,LONG child,DWORD,DWORD) {
    if(w!=watched||object!=OBJID_WINDOW||child!=CHILDID_SELF) return;
    const char* type=nullptr;
    switch(event) {
    case EVENT_OBJECT_NAMECHANGE:type="title";break;
    case EVENT_OBJECT_VALUECHANGE:type="value";break;
    case EVENT_OBJECT_SHOW:type="show";break;
    case EVENT_OBJECT_HIDE:type="hide";break;
    case EVENT_OBJECT_DESTROY:type="closed";PostQuitMessage(0);break;
    case EVENT_OBJECT_LOCATIONCHANGE:type="bounds";break;
    default:return;
    }
    std::printf("{\"event\":\"%s\",\"hwnd\":%llu}\n",type,static_cast<unsigned long long>(UINT_PTR(w)));
    std::fflush(stdout);
}
inline void subscribe(Target t) {
    watched=t.window;
    auto hook=SetWinEventHook(EVENT_OBJECT_DESTROY,EVENT_OBJECT_VALUECHANGE,nullptr,notify,t.pid,0,WINEVENT_OUTOFCONTEXT);
    if(!hook) throw std::runtime_error("Cannot subscribe");
    std::puts(call(t,"status").c_str());
    std::fflush(stdout);
    MSG message{};
    while(IsWindow(watched)&&GetMessageW(&message,nullptr,0,0)>0) DispatchMessageW(&message);
    UnhookWinEvent(hook);
}
inline int execute(int argc,wchar_t** argv) {
    const bool list=std::wstring_view(argv[1])==L"sessions";
    if((list&&argc!=2)||(!list&&argc<4)) throw std::invalid_argument("See --help");
    int i=3;
    DWORD pid=list?0:DWORD(number(argv[2],10,MAXDWORD));
    HWND hwnd{};
    if(!list&&!pid) throw std::invalid_argument("Expected a positive PID");
    if(!list&&std::wstring_view(argv[i])==L"--hwnd") {
        if(argc<6) throw std::invalid_argument("Expected --hwnd HWND COMMAND");
        hwnd=HWND(UINT_PTR(number(argv[4],0,UINTPTR_MAX)));
        if(!hwnd) throw std::invalid_argument("Expected window handle");
        i+=2;
    }
    auto all=targets(pid,hwnd);
    if(list||(argc==i+1&&std::wstring_view(argv[i])==L"windows")) {
        if(!list&&all.empty()) throw std::runtime_error("No matching FW3 window");
        std::string result="[";
        for(auto t:all) {
            std::string item;
            try { item=call(t,"info"); }
            catch(...) { item="{\"pid\":"+std::to_string(t.pid)+",\"hwnd\":"+std::to_string(UINT_PTR(t.window))+",\"available\":false}"; }
            if(result.size()>1) result+=',';
            result+=item;
        }
        std::puts((result+"]").c_str());
        return 0;
    }
    if(all.size()!=1) throw std::runtime_error("Expected one FW3 window. Use sessions and --hwnd HWND.");
    std::string command;
    const wchar_t* path=nullptr;
    for(;i<argc;++i) {
        if(command=="canvas snapshot") {
            if(i!=argc-1) throw std::invalid_argument("Expected one PNG path");
            path=argv[i]; break;
        }
        if(!command.empty()) command+=' ';
        command+=utf8(argv[i]);
    }
    if(command=="canvas snapshot"&&!path) throw std::invalid_argument("Expected a new .png path");
    if(command=="subscribe") subscribe(all.front());
    else if(path) {
        Handle section(nullptr,CloseHandle);
        call(all.front(),command,&section);
        save_snapshot(section.get(),path);
        std::puts(("{\"ok\":true,\"path\":"+quote(path)+"}").c_str());
    } else std::puts(call(all.front(),command).c_str());
    return 0;
}
}
