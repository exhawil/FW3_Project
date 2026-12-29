#include "Fw3ColorPicker.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cwchar>
#include <vector>
#include <oleacc.h>
#pragma comment(lib,"oleacc.lib")
#pragma comment(lib,"oleaut32.lib")

static bool named(HWND field,const wchar_t* expected) {
    IAccessible* acc{};
    if(FAILED(AccessibleObjectFromWindow(field,static_cast<DWORD>(OBJID_CLIENT),
        IID_IAccessible,reinterpret_cast<void**>(&acc)))) return false;
    VARIANT self{};
    self.vt=VT_I4;
    self.lVal=CHILDID_SELF;
    BSTR name{};
    const bool ok=SUCCEEDED(acc->get_accName(self,&name)) && name && !std::wcscmp(name,expected);
    std::printf("id=%d nameLength=%u match=%d\n",GetDlgCtrlID(field),SysStringLen(name),ok);
    SysFreeString(name);
    acc->Release();
    return ok;
}

namespace ui=fw3::ui;
static unsigned changes;
static LRESULT CALLBACK observe(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==ui::color_picker_changed) ++changes;
    return DefSubclassProc(w,msg,wp,lp);
}

static int run(UINT dpi,bool dual) {
    ui::Context ui;
    if(!ui.update_resources(dpi,dual?ui::Theme::dark:ui::Theme::light)) return 1;
    const int side=ui.px(340);
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,WC_STATICW,L"",WS_POPUP|WS_CLIPCHILDREN,
        20,20,side,side,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    ui::ColorPicker picker;
    if(!host || !SetWindowSubclass(host,observe,1,0) ||
        !picker.create(host,host,ui,100,dual?L"Primary":nullptr,dual?L"Secondary":nullptr)) return 2;
    picker.place({0,0,side,side});
    picker.set_live_input(true);
    HWND w=picker.window(),hue=GetDlgItem(w,11),alpha=GetDlgItem(w,12);
    ShowWindow(host,SW_SHOWNOACTIVATE);
    const auto flush=[&](UINT extra=0) {
        RedrawWindow(host,nullptr,nullptr,RDW_ALLCHILDREN|RDW_UPDATENOW|extra);
        GdiFlush();
    };
    flush(RDW_INVALIDATE);
    HDC live=GetDC(w),mem=CreateCompatibleDC(live);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),side,-side,1,32};
    void* bits{};
    HBITMAP dib=CreateDIBSection(live,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!mem || !dib || !SelectObject(mem,dib)) return 3;
    const auto snapshot=[&] {
        if(!BitBlt(mem,0,0,side,side,live,0,0,SRCCOPY)) return std::vector<DWORD>{};
        GdiFlush();
        auto data=static_cast<DWORD*>(bits);
        std::vector<DWORD> result(data,data+side*side);
        for(auto& v:result) v&=0xffffff;
        return result;
    };
    const auto same=[&] {
        flush();
        const auto before=snapshot();
        flush(RDW_INVALIDATE);
        return !before.empty() && before==snapshot();
    };
    for(int mode:{0,1,2}) {
        picker.set_color(0xffaa0000);
        flush();
        changes=0;
        unsigned square=0,track=0;
        std::array<ULONG64,101> samples{};
        int i=0;
        for(auto& sample:samples) {
            ++i;
            const unsigned color=mode==0?(unsigned(i)<<24)|0xaa0000u:
                mode==1?0xff000000u|(unsigned(101+i)<<16):0xff00ff00u|unsigned(i*2);
            ULONG64 start{},end{};
            QueryThreadCycleTime(GetCurrentThread(),&start);
            picker.set_color(color);
            RECT dirty{};
            if(GetUpdateRect(w,&dirty,FALSE) && dirty.top<ui.px(75)) ++square;
            if(GetUpdateRect(hue,nullptr,FALSE)) ++track;
            flush();
            QueryThreadCycleTime(GetCurrentThread(),&end);
            sample=end-start;
            if(picker.color()!=color || SendMessageW(alpha,TBM_GETPOS,0,0)!=(dual?255:0)+(dual?-1:1)*int(color>>24)) return 4;
        }
        std::sort(samples.begin(),samples.end());
        std::printf("dpi=%u mode=%d square=%u track=%u changes=%u cycles=%llu/%llu\n",
            dpi,mode,square,track,changes,samples[50],samples[95]);
        if(changes!=samples.size() || !same()) return 5;
        if((mode==0 && square) || (mode!=2 && track)) return 12;
    }
    for(unsigned c:{0xff000000u,0xffffffffu,0xff010101u,0xff00ff00u,0xff800080u,0xff807f80u}) {
        picker.set_color(c);
        if(!same()) return 6;
    }
    // At 1% brightness, different saturations round to the same RGB triplet.
    // Raising brightness after an alpha edit must keep the original saturation.
    picker.set_color(0xff030000);
    SetFocus(w);
    for(int j=0;j<15;++j) SendMessageW(w,WM_KEYDOWN,VK_LEFT,1);
    if(picker.color()!=0xff030000 || !same()) return 13;
    picker.set_color(0x88030000);
    SendMessageW(w,WM_KEYDOWN,VK_UP,1);
    if(picker.color()!=0x88050101 || !same()) return 14;
    if(dual) {
        picker.select_slot(ui::ColorSlot::secondary);
        picker.set_color(0xff0000ff);
        picker.set_color(0xff444444);
        picker.swap_colors();
        if(!same()) return 7;
        picker.select_slot(ui::ColorSlot::primary);
        if(!same() || SendMessageW(hue,TBM_GETPOS,0,0)!=240) return 8;
        SetFocus(picker.text_field());
        SetWindowTextW(picker.text_field(),L"#44112233");
        if(picker.color()!=0x44112233u) return 9;
        SetWindowTextW(picker.text_field(),L"#4411223");
        if(picker.has_valid_hex() || picker.color()!=0x44112233u) return 15;
        for(int j=0;j<4;++j)
            if(GetDlgItemInt(w,40+j,nullptr,FALSE)!=17u*(j+1)) return 10;
    }
    bool valid=named(picker.text_field(),L"HEX 색상");
    if(dual) {
        constexpr const wchar_t* names[]{L"빨강",L"초록",L"파랑",L"알파"};
        for(int i=0;i<4;++i) valid &= named(GetDlgItem(w,40+i),names[i]);
    }
    DeleteDC(mem);
    DeleteObject(dib);
    ReleaseDC(w,live);
    DestroyWindow(host);
    return valid?0:16;
}

int wmain() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES};
    if(!InitCommonControlsEx(&controls)) return 11;
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 17;
    const int a=run(96,false),b=run(144,true);
    CoUninitialize();
    return a?a:b;
}
