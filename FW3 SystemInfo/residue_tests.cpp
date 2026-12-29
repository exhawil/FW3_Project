// Exercise the private move/restore primitives against disposable HKCU and AppData fixtures.
#include "residues.cpp"
#include "program_ui.hpp"
#include <fstream>
#include <iostream>
#include <source_location>
using namespace sysinfo;
void require(bool condition,std::source_location where=std::source_location::current()) { if (!condition) fail(L"Test assertion failed at "+std::to_wstring(where.line())); }
void exercise() {
    GUID guid{};
    check_hresult(CoCreateGuid(&guid),L"GUID");
    wchar_t id[40]{};
    StringFromGUID2(guid,id,40);
    Text name=L"FW3Test-"+Text(id);
    PWSTR root=nullptr;
    check_hresult(SHGetKnownFolderPath(FOLDERID_RoamingAppData,0,nullptr,&root),L"AppData");
    const fs::path base=fs::path(root)/(L"Backup-"+Text(id)), folder=fs::path(root)/(name+L".exe");
    CoTaskMemFree(root);
    const Text key=L"Software\\"+name+L" for Windows", path=(base/L"missing").native();
    require(fs::create_directory(base) && fs::create_directory(folder));
    fs::create_directory(folder/L"EBWebView");
    const auto file=folder/L"EBWebView/data.bin";
    std::ofstream(file)<<"hello";
    {
        Reg r;
        DWORD made=0;
        require(!RegCreateKeyExW(HKEY_CURRENT_USER,key.c_str(),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&r.value,&made)
            && made==REG_CREATED_NEW_KEY);
        require(!RegSetValueExW(r.value,L"InstallDir",0,REG_SZ,reinterpret_cast<const BYTE*>(path.c_str()),DWORD(2*path.size()+2)));
    }
    auto found=find_residues(name);
    require(found.items.size()==2 && found.items[0].eligible && found.items[1].eligible && found.items[1].bytes==5);
    std::ofstream(file,std::ios::app)<<"!";
    bool stale=false;
    try {isolate_residues(name,{found.items[1].id});} catch (Failure& e) {stale=e.code==ERROR_REVISION_MISMATCH;}
    require(stale);
    found=find_residues(name);
    for (auto& item:found.items) {
        auto token=isolate(base,item);
        require(original(base,token)==item.path && relocate(base,token,item.path,false,true));
        if (item.path==folder.native()) {
            require(missing(folder) && fs::create_directory(folder));
            bool blocked=false;
            try {restore_one(base,token);} catch (Failure&) {blocked=true;}
            require(blocked && fs::remove(folder));
        }
        restore_one(base,token);
    }
    require(fs::file_size(file)==6);
    {
        Reg r;
        require(!RegOpenKeyExW(HKEY_CURRENT_USER,key.c_str(),0,KEY_READ,&r.value) && install_dir(r.value)==path);
    }
    std::ofstream(folder/L"keep.exe")<<"test";
    require(!find_residues(name).items[1].eligible);
    require(fs::remove(folder/L"keep.exe"));
    for (auto& item:found.items) purge_one(base,isolate(base,item));
    Reg r;
    require(missing(folder) && RegOpenKeyExW(HKEY_CURRENT_USER,key.c_str(),0,KEY_READ,&r.value)==ERROR_FILE_NOT_FOUND);
    const auto vendor=base/L"Sample Software Limited", app=vendor/L"Sample for Windows";
    const auto v1=app/L"8.0.0 nightly 8 (5122)", v2=app/L"7.20.3 (4994)";
    require(fs::create_directories(v1) && fs::create_directory(v2));
    Discovery automatic;
    automatic.root(base,true,true);
    require(automatic.result.items.size()==1 && automatic.result.items.front().eligible &&
            automatic.result.items.front().path==vendor.native());
    auto saved=isolate(base,automatic.result.items.front());
    require(!fs::exists(vendor));
    restore_one(base,saved);
    require(fs::is_directory(v1) && fs::is_directory(v2));
    std::ofstream(v1/L"keep.txt")<<"keep";
    Discovery mixed;
    mixed.query=L"sample";
    mixed.root(base,true,true);
    require(mixed.result.items.size()==1 && mixed.result.items.front().path==v2.native());
    mixed.result={};
    mixed.live.insert(L"Sample");
    mixed.root(base,true,true);
    require(mixed.result.items.size()==1 && !mixed.result.items.front().eligible);
    require(fs::remove(v1/L"keep.txt") && fs::remove(v1) && fs::remove(v2) && fs::remove(app) && fs::remove(vendor));
    require(fs::remove(base));
    std::cout<<"PASS system profile empty versions, mixed data, active product, restore\n";
    std::cout<<"PASS scan, stale id, isolation, collision, restore, executable guard, purge\n";
}

static bool capture(HWND window, const char* filename) {
    RECT bounds{};
    GetClientRect(window, &bounds);
    const int width = bounds.right, height = bounds.bottom;
    const auto window_dc = GetDC(window);
    const auto dc = CreateCompatibleDC(window_dc);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    const auto previous = SelectObject(dc, bitmap);
    const bool drawn = PrintWindow(window, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT) != FALSE;
    const DWORD bytes = width * height * 4u;
    constexpr DWORD offset = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    BITMAPFILEHEADER header{0x4D42, offset + bytes, 0, 0, offset};
    std::ofstream output(filename, std::ios::binary);
    output.write(reinterpret_cast<const char*>(&header), sizeof(header));
    output.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    if (pixels) output.write(static_cast<const char*>(pixels), bytes);
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(window, window_dc);
    return drawn && output.good();
}



static BOOL CALLBACK observe(HWND w,LPARAM) {
    static int phase=0;
    auto list=GetDlgItem(w,1163);
    if (!list || !IsWindowEnabled(GetDlgItem(w,IDOK))) return TRUE;
    if (!phase++) {
        SetDlgItemTextW(w,1161,L"AdGuard");
        SendMessageW(w,WM_COMMAND,IDOK,0);
    } else {
        if (ListView_GetSelectedCount(list) || IsWindowEnabled(GetDlgItem(w,1166)) ||
            !capture(w,"residue.bmp")) ExitProcess(3);
        PostMessageW(w,WM_CLOSE,0,0);
    }
    return FALSE;
}
int main(int argc,char**) {
    try {
        if (argc==1) {Com com;exercise();return 0;}
        auto desktop=CreateDesktopW(L"FW3ResidueQA",nullptr,nullptr,0,GENERIC_ALL,nullptr);
        require(desktop && SetThreadDesktop(desktop));
        (void)fw3::ui::enable_per_monitor_dpi();
        INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_LISTVIEW_CLASSES|ICC_STANDARD_CLASSES};
        require(InitCommonControlsEx(&controls)!=FALSE);
        SetTimer(nullptr,0,150,[](HWND,UINT,UINT_PTR,DWORD){
            static int ticks=0;
            if (++ticks>140) ExitProcess(4);
            EnumThreadWindows(GetCurrentThreadId(),observe,0);
        });
        show_residue_cleanup(nullptr,fw3::ui::Theme::light);
    } catch (Failure& e) {std::wcerr<<e.message<<L" "<<e.code;return 1;}
}
