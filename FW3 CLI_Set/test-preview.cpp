#include "../FW3 UI_Core/Fw3MailPreview.hpp"
#include <cstdio>
#include <thread>
using namespace fw3::mailimage;

// Self-hosted test producer. Never opens a user document or starts a GUI.
int wmain(int argc,wchar_t** argv) {
    if (argc > 1) {
        if (argc < 5 || std::wstring_view(argv[1]) != L"preview") return 4;
        const std::wstring_view mode(argv[2]);
        if (mode == L"--stdin" || mode == L"stall") { Sleep(5000); return 3; }
        if (mode == L"old") return 2;
        ImageHeader header{fw3::preview_wire::imageMagic,1,2,1};
        if (mode == L"large") header.width = 2049;
        if (mode == L"bad") header.magic = 0;
        const BYTE data[]{12,34,56,255,0,0,0,0,7};
        DWORD n{};
        const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
        WriteFile(output,&header,sizeof(header),&n,nullptr);
        WriteFile(output,data,mode==L"short"?7:mode==L"extra"?9:8,&n,nullptr);
        return mode==L"failed"?1:0;
    }
    const auto self=fw3::app::executable();
    const auto image=preview(self,L"valid",{},2).bitmap;
    const BYTE expected[]{255,255,255,0,12,34,56,0};
    if (image.width!=1 || image.height!=2 || image.dib.size()!=sizeof(BITMAPINFOHEADER)+8 ||
        std::memcmp(image.dib.data()+sizeof(BITMAPINFOHEADER),expected,8)) return 1;
    for (auto mode : {L"large",L"bad",L"short",L"extra",L"failed"})
        if (preview(self,mode,{},2048).bitmap.width) return 2;
    const auto start=GetTickCount64();
    if (preview(self,L"stall",{},2048,{},150).bitmap.width) return 3;
    std::stop_source stop;
    std::jthread cancel([&] { Sleep(150); stop.request_stop(); });
    if (preview(self,{},std::string(1024*1024,'x'),2048,stop.get_token()).bitmap.width) return 4;
    if (GetTickCount64()-start>2500) return 5;
    std::puts("Preview framing, pixels, timeout and cancellation passed");
    return 0;
}
