#include "loader.hpp"
#include "Fw3Ui.hpp"
#include "Fw3ColorPicker.hpp"
#include "Fw3Data.hpp"
#include "Fw3Paint.hpp"
#include "Fw3Capture.hpp"
#include "associations.hpp"
#include "folder_view.hpp"
#include "gpu_view.hpp"
#include "image_save.hpp"
#include "immich_ui.hpp"
#include "neural_view.hpp"
#include "viewer.hpp"
#include "image_clipboard.hpp"
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <gdiplus.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <charconv>
#include <cwchar>
#include <new>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace imageview {
namespace {
namespace ui = fw3::ui;
constexpr wchar_t windowClass[] = L"FW3ImageView";
constexpr wchar_t gpuClass[] = L"FW3ImageView.Canvas";
constexpr int prevId = 101, nextId = 102, openId = 103, optionsId = 104, toastId = 105, saveId = 106;
constexpr int captureId = 107, captureOptionsId = 108;
constexpr int captureGridId = 109;
constexpr int viewId = 110, smallerId = 111, largerId = 112, singleId = 113, folderId = 114, pickFolderId = 115;
constexpr int remotePhotosId = 116, remoteAlbumsId = 117, remoteSettingsId = 118, remoteFilterId = 119,
    remoteRefreshId = 120, remoteOriginalId = 121, remoteFavoriteId = 122, remoteAddId = 123, remoteUploadId = 124,
    remoteLoginId = 125, remoteLogoutId = 126, localTabId = 127, remoteTabId = 128;
constexpr int backId = 129, clearFilterId = 130, copyId = 131, shortcutsId = 132,
    rotateLeftId = 133, rotateRightId = 134, flipXId = 135, flipYId = 136, resetRotationId = 137,
    imageInfoId = 138, shortcutHelpId = 139;
constexpr UINT actualId = 210, verticalId = 211, horizontalId = 212, proportionalId = 213;
constexpr UINT nearestId = 220, spanv2Id = 225;
constexpr UINT registerId = 230, unregisterId = 231, zoomInId = 240, zoomOutId = 241, fullscreenId = 242;
constexpr UINT backgroundId = 250;
constexpr UINT_PTR resizeTimer = 1, toastTimer = 2, navigationTimer = 3;
constexpr UINT toastDuration = 1700;
constexpr UINT navigationDelay = 125;
constexpr wchar_t shortcutText[] =
    L"파일 열기  Ctrl+O     폴더 열기  Ctrl+Shift+O\n"
    L"저장  Ctrl+S     복사  Ctrl+C     영역 캡처  S\n"
    L"목록과 이미지 전환  G     항목 열기  Enter\n"
    L"이전 / 다음  ← / →     처음 / 마지막  Home / End\n"
    L"전체화면  F / F11     즐겨찾기  Shift+F\n"
    L"이미지 정보  Tab     툴바 이동  F6     단축키 도움말  ?\n"
    L"이미지 또는 타일 크기  + / −     보기 모드 순환  0\n"
    L"원래 크기  1     세로 / 가로 / 비율 채우기  2 / 3 / 4\n"
    L"회전  Q / W     초기화  R     좌우 / 상하 반전  [ / ]\n"
    L"투명 배경  B     확대 보간  I\n"
    L"Immich 검색  Ctrl+F     새로 고침  F5     상위 목록  Backspace\n"
    L"Esc  전체화면에서 바로 닫기 · 일반 창에서는 확대 초기화 또는 뒤로";
enum class PanDrag { none, left, middle };
constexpr UINT qualityPaintMessage = WM_APP + 2, panMessage = WM_APP + 11;
constexpr UINT imageSavedMessage = WM_APP + 4, copyReadyMessage = WM_APP + 12;
constexpr UINT_PTR cacheTrimTimer = 4, gpuIdleTimer = 5;
constexpr UINT immichBrowseMessage = WM_APP + 9, immichActionMessage = WM_APP + 10;
enum class RemoteView { none, photos, albums, photo };
enum class OriginalAction { none, save, crop, copy };
constexpr int barHeight = ui::metrics::toolbarRow;
constexpr int navigationWidth = ui::metrics::toolbarButton;
constexpr int tileButtonWidth = 2 * ui::metrics::toolbarButton;
constexpr int viewButtonWidth = 108;
constexpr int sourceTabWidth = 82, collectionTabWidth = 78;
constexpr int openWidth = ui::metrics::toolbarButton;
constexpr int optionsWidth = 34;
constexpr int toolbarInset = ui::space::sm;
constexpr const wchar_t* modeNames[]{L"원래 크기", L"세로 채우기", L"가로 채우기", L"비율 채우기"};
constexpr const wchar_t* backgroundNames[]{L"테마", L"흰색", L"회색", L"검은색"};
constexpr COLORREF backgroundColors[]{0, RGB(255, 255, 255), RGB(128, 128, 128), RGB(0, 0, 0)};
constexpr DWORD customBackground = static_cast<DWORD>(std::size(backgroundNames));

struct BackgroundDialog {
    ui::DialogAppearance appearance;
    ui::ColorPicker picker;
    COLORREF value;

    static INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<BackgroundDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (message == WM_INITDIALOG) {
            self = reinterpret_cast<BackgroundDialog*>(lp);
            SetWindowLongPtrW(dialog, DWLP_USER, lp);
            self->appearance.apply(dialog, GetDpiForWindow(dialog));
            auto& picker = self->picker;
            if (!picker.create(dialog, dialog, self->appearance.core, 500, nullptr, nullptr, false, false)) {
                EndDialog(dialog, -1);
                return TRUE;
            }
            picker.set_live_input(true);
            const auto c = self->value;
            picker.set_color(0xff000000u | RGB(GetBValue(c), GetGValue(c), GetRValue(c)));
            picker.add_quick_colors();
            self->layout(dialog);
            SetFocus(picker.text_field());
            SendMessageW(picker.text_field(), EM_SETSEL, 0, -1);
            return FALSE;
        }
        if (!self) return FALSE;
        if (message == WM_DPICHANGED) {
            self->appearance.apply(dialog, HIWORD(wp));
            self->picker.refresh_style();
        }
        if (message == WM_SIZE && self->picker.window()) self->layout(dialog);
        if (message == WM_COMMAND && LOWORD(wp) == IDOK) {
            if (!self->picker.has_valid_hex()) {
                SetFocus(self->picker.text_field());
                MessageBeep(MB_ICONWARNING);
                return TRUE;
            }
            const auto c = self->picker.color();
            self->value = RGB(GetBValue(c), GetGValue(c), GetRValue(c));
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }

    void layout(HWND dialog) {
        const auto& theme = appearance.core;
        RECT area{};
        GetClientRect(dialog, &area);
        const int margin = theme.px(ui::space::md);
        InflateRect(&area, -margin, -margin);
        const HWND actions[]{GetDlgItem(dialog, IDOK), GetDlgItem(dialog, IDCANCEL)};
        ui::layout_dialog_actions(theme, area, {}, actions);
        area.bottom -= theme.px(ui::metrics::dialogActionHeight + ui::space::sm);
        picker.place(area);
    }
};

constexpr const wchar_t* filterNames[]{L"최근접 (픽셀 유지)", L"선형", L"고품질 큐빅", L"AMD FSR 1",
                                        L"ArtCNN 2배", L"SPANV2 4배"};
constexpr wchar_t viewKey[] = L"FW3 ImageView\\View";
constexpr wchar_t captureKey[] = L"FW3 ImageView\\Capture";
constexpr wchar_t captureGridValue[] = L"GridPercentTenths";
constexpr wchar_t modeValue[] = L"Mode", filterValue[] = L"Filter", fullscreenValue[] = L"Fullscreen";

DWORD read_view_setting(const wchar_t* key, const wchar_t* name, DWORD fallback, DWORD maximum) noexcept {
    const auto value = ui::read_setting(key, name, fallback);
    return value <= maximum ? value : fallback;
}

bool save_view_setting(const wchar_t* name, DWORD value, const wchar_t* subkey = viewKey) noexcept {
    return ui::write_setting(subkey, name, value);
}

LRESULT CALLBACK canvas_procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) { ValidateRect(hwnd, nullptr); return 0; }
    return DefWindowProcW(hwnd, message, wp, lp);
}

fs::path pick_file(HWND owner) {
    struct Apartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    const auto require = [](HRESULT result) {
        if (FAILED(result)) throw Error{L"파일 선택 창을 열 수 없습니다."};
    };
    require(apartment.result);
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    require(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    constexpr GUID stateId{0x1f96cfb0, 0x60bf, 0x4cb7, {0x9d, 0x34, 0xfe, 0x8e, 0x13, 0xeb, 0xd9, 0x28}};
    require(dialog->SetClientGuid(stateId));
    FILEOPENDIALOGOPTIONS options{};
    require(dialog->GetOptions(&options));
    require(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST |
                              FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT));
    constexpr COMDLG_FILTERSPEC types[] = {
        {L"이미지 및 압축 파일", L"*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.bmp;*.dib;*.gif;*.tif;*.tiff;*.ico;"
          L"*.jxr;*.wdp;*.webp;*.heic;*.heif;*.avif;*.zip;*.cbz;*.7z;*.rar;*.zip.*;*.7z.*;*.z??;*.z???"},
        {L"모든 파일", L"*.*"},
    };
    require(dialog->SetFileTypes(static_cast<UINT>(std::size(types)), types));
    const auto shown = dialog->Show(owner);
    Microsoft::WRL::ComPtr<IShellItem> item;
    const auto selected = SUCCEEDED(shown) ? dialog->GetResult(&item) : shown;
    dialog->ClearClientData();
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    require(selected);
    PWSTR value = nullptr;
    const auto name = item->GetDisplayName(SIGDN_FILESYSPATH, &value);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(value, CoTaskMemFree);
    require(name);
    return fs::path(path.get());
}

ui::Theme system_theme() {
    DWORD light = 1, bytes = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    return light ? ui::Theme::light : ui::Theme::dark;
}

ui::SaveDialogConfig capture_profile() {
    auto config = image_save_dialog();
    config.settingsKey = captureKey;
    config.title = L"캡처 저장 설정";
    config.profileOnly = true;
    return config;
}

fs::path pictures_folder() {
    PWSTR folder = nullptr;
    const auto status = SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &folder);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(folder, CoTaskMemFree);
    return SUCCEEDED(status) ? fs::path(path.get()) : fs::path{};
}

bool recycle_file(const fs::path& path) {
    struct Apartment {
        HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } apartment;
    if (FAILED(apartment.status)) return false;
    const auto attributes = GetFileAttributesW(long_path(path).c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    using Microsoft::WRL::ComPtr;
    ComPtr<IShellItem> item, parent, bin, recycled;
    ComPtr<ITransferSource> transfer;
    return SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
        SUCCEEDED(item->GetParent(&parent)) &&
        SUCCEEDED(parent->BindToHandler(nullptr, BHID_Transfer, IID_PPV_ARGS(&transfer))) &&
        SUCCEEDED(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, nullptr, IID_PPV_ARGS(&bin))) &&
        SUCCEEDED(transfer->RecycleItem(item.Get(), bin.Get(), TSF_NORMAL, &recycled)) && recycled;
}

constexpr UINT followMessage = WM_APP + 87, progressMessage = WM_APP + 88, statusMessage = WM_APP + 89;
constexpr UINT activateFollowMessage = WM_APP + 90;
constexpr UINT_PTR generationTimer = 77;
struct GenerationStatus {
    std::wstring stage;
    ULONGLONG elapsed=0, received=0;
    int percent=-2;
};
constexpr UINT previewMessage=WM_APP+91;
struct GenerationPreview {
    BITMAPINFO bitmap{};
    std::vector<DWORD> pixels;
    bool decode(IWICImagingFactory* factory,std::vector<BYTE>& bytes){
        using Microsoft::WRL::ComPtr;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT w=0,h=0;
        if(!factory||bytes.empty()||FAILED(factory->CreateStream(&stream))||
           FAILED(stream->InitializeFromMemory(bytes.data(),DWORD(bytes.size())))||
           FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder))||
           FAILED(decoder->GetFrame(0,&frame))||FAILED(frame->GetSize(&w,&h))||!w||!h||w>2048||h>2048||
           FAILED(factory->CreateFormatConverter(&converter))||
           FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGR,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))return false;
        bitmap.bmiHeader={sizeof(BITMAPINFOHEADER),LONG(w),-LONG(h),1,32,BI_RGB};
        pixels.resize(w*h);
        return SUCCEEDED(converter->CopyPixels(nullptr,w*4,w*h*4,reinterpret_cast<BYTE*>(pixels.data())));
    }
    void draw(HDC dc,RECT area,COLORREF background)const{
        int w=bitmap.bmiHeader.biWidth,h=-bitmap.bmiHeader.biHeight;
        double scale=std::min(double(area.right)/w,double(area.bottom)/h);
        int dx=int(w*scale),dy=int(h*scale),x=(area.right-dx)/2,y=(area.bottom-dy)/2;
        int saved=SaveDC(dc);
        SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
        StretchDIBits(dc,x,y,dx,dy,0,0,w,h,pixels.data(),&bitmap,DIB_RGB_COLORS,SRCCOPY);
        ExcludeClipRect(dc,x,y,x+dx,y+dy);ui::fill(dc,area,background);
        RestoreDC(dc,saved);
    }
};
struct FollowState {
    GenerationPreview preview;
    std::mutex mutex;
    HWND launcher{};
    fs::path latest;
    GenerationStatus status;
};

class Window {
    HWND hwnd, previous = nullptr, next = nullptr, openButton = nullptr, openHome = nullptr, saveButton = nullptr,
        optionsButton = nullptr, gpuCanvas = nullptr, viewButton = nullptr, smaller = nullptr, larger = nullptr;
    HWND backButton = nullptr, clearFilter = nullptr, remoteFilter = nullptr, remoteRefresh = nullptr;
    HWND localTab = nullptr, remoteTab = nullptr, photosTab = nullptr, albumsTab = nullptr;
    ui::Context core;
    ui::ToolbarLayout toolbarLayout;
    ui::RegionCapture capture;
    Loader loader;
    FolderView folder;
    std::shared_ptr<ArchiveJob> job;
    std::shared_ptr<Image> image;
    GpuView gpu;
    NeuralView neural;
    ViewGeometry view;
    ViewGeometry captureInitialView;
    HWND toast = nullptr;
    HWND imageInfo = nullptr;
    bool imageInfoEnabled = false;
    RECT imageInfoBounds{};
    std::wstring imageInfoText;
    HWND shortcutHelp = nullptr;
    bool shortcutHelpEnabled = false;
    std::wstring toastCategory, toastValue;
    static constexpr int toastRadius = 6;
    wchar_t rotationText[24]{};
    ULONGLONG toastUntil = 0;
    SIZE toastSize{};
    UINT toastDpi = 0;
    WINDOWPLACEMENT windowedPlacement{sizeof(WINDOWPLACEMENT)};
    LONG_PTR windowedStyle = 0;
    bool fullscreen = false, revealBar = false;
    int generation = -1;
    GenerationStatus details;
    GenerationPreview generationPreview;
    ui::detail::PaintBuffer statusBuffer;
    ULONGLONG elapsedTenths=0;
    struct StatusLayout {
        RECT strip, elapsed, percent, stage, step, track;
    };
    StatusLayout status_layout() const {
        RECT s{};GetClientRect(hwnd,&s);s.top=s.bottom-progress_height();
        const bool full=!details.stage.empty();
        const LONG right=std::max(0L,s.right-core.px(full?10:64));
        auto slot=[&](int a,int b){return RECT{core.px(a),s.top,core.px(b),s.bottom};};
        return {s,slot(35,67),full?slot(95,119):RECT{right,s.top,s.right,s.bottom},
                slot(149,257),slot(187,208),
                {std::min(right,LONG(core.px(full?266:10))),s.top+core.px(8),right,s.top+core.px(14)}};
    }
    static LONG filled(const RECT& track,int percent){
        return track.left+MulDiv(track.right-track.left,percent,100);
    }
    static bool sampling(const std::wstring& stage){
        return stage.starts_with(L"샘플링 ") && stage.find(L" / ",4)!=std::wstring::npos;
    }
    void refresh_clock(){
        if(details.stage.empty())return;
        const auto time=(details.elapsed+(generation==100?0:GetTickCount64()-details.received))/100;
        if(time==elapsedTenths)return;
        elapsedTenths=time;
        const auto r=status_layout().elapsed;
        InvalidateRect(hwnd,&r,FALSE);
    }
    void paint_status(HDC target,const RECT& dirty){
        const auto r=status_layout();
        RECT part{};
        if(!IntersectRect(&part,&dirty,&r.strip))return;
        const auto& p=core.colors();
        // Buffer the caption separately, even when a 4K+ progress track is invalid.
        RECT caption=r.strip;
        if(!details.stage.empty())caption.right=r.track.left;
        else caption.left=r.track.right;
        RECT clip{};
        if(IntersectRect(&clip,&part,&caption)&&RectVisible(target,&clip)){
            statusBuffer.draw(target,clip,[&](HDC dc){
                ui::fill(dc,clip,p.surface);
                auto label=[&](RECT box,const wchar_t* text,UINT align=DT_LEFT){
                    if(RectVisible(target,&box))
                        core.text(dc,box,text,ui::Type::caption,p.text,align|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
                };
                auto slot=[&](int a,int b){return RECT{core.px(a),caption.top,core.px(b),caption.bottom};};
                wchar_t value[32];
                if(details.stage.empty()){
                    swprintf_s(value,L"%d%%",generation);
                    label(r.percent,value,DT_CENTER);
                    return;
                }
                label(slot(10,35),L"생성");
                if(elapsedTenths>=10000)swprintf_s(value,L"%llu",elapsedTenths/10);
                else swprintf_s(value,L"%llu.%llu",elapsedTenths/10,elapsedTenths%10);
                label(r.elapsed,value,DT_RIGHT);
                label(slot(67,95),L"초   ·");
                swprintf_s(value,L"%d",generation);
                label(r.percent,value,DT_RIGHT);
                label(slot(119,149),L"%   ·");
                if(sampling(details.stage)){
                    const auto sep=details.stage.find(L" / ",4);
                    label(slot(149,187),L"샘플링");
                    label(r.step,details.stage.substr(4,sep-4).c_str(),DT_RIGHT);
                    label(slot(208,257),details.stage.c_str()+sep);
                }else label(r.stage,details.stage.c_str());
            });
        }
        RECT bar=r.strip;
        if(details.stage.empty())bar.right=caption.left;
        else bar.left=caption.right;
        if(!IntersectRect(&clip,&part,&bar))return;
        // Never clear the track before painting its new fill.
        RECT margins[4]={{bar.left,bar.top,bar.right,r.track.top},
            {bar.left,r.track.bottom,bar.right,bar.bottom},
            {bar.left,r.track.top,r.track.left,r.track.bottom},
            {r.track.right,r.track.top,bar.right,r.track.bottom}};
        for(auto box:margins)if(!IsRectEmpty(&box))ui::fill(target,box,p.surface);
        const auto x=filled(r.track,generation);
        if(x>r.track.left)ui::fill(target,{r.track.left,r.track.top,x,r.track.bottom},p.accent);
        if(x<r.track.right)ui::fill(target,{x,r.track.top,r.track.right,r.track.bottom},p.line);
    }
    int progress_height() const {return generation < 0 ? 0 : core.px(22);}
    void reveal(bool on) {
        if(on==revealBar)return;
        revealBar=on;
        if(on)SetTimer(hwnd, 76, 140, nullptr);else KillTimer(hwnd,76);
        layout();update_visibility();repaint_view();
    }
    POINT dragPoint{};
    PanDrag panDrag = PanDrag::none;
    bool gpuVisible = false, panQueued = false;
    HDC bitmapDc = nullptr;
    // Hold at most one composited frame. Avoid allocating for one-off resizes and navigation.
    struct DisplayFrame {
        HDC dc{};
        HBITMAP surface{};
        std::weak_ptr<Image> source;
        DrawRegion region{};
        SIZE size{};
        COLORREF background{}, canvas{};
        int quality = 0;

        void release() {
            if (dc) DeleteDC(dc);
            if (surface) DeleteObject(surface);
            dc = nullptr;
            surface = nullptr;
            source.reset();
        }
        ~DisplayFrame() { release(); }
    } frame;
    ULONG_PTR gdiplus = 0;
    std::wstring source, filename, nextAfterRecycle;
    fs::path documentPath;
    std::shared_ptr<Archive> gallery;
    uint32_t entryIndex = 0;
    std::thread saveThread, copyThread;
    std::atomic<bool> stopCopy{false};
    std::unique_ptr<copy_pixels::Prepared> preparedCopy;
    DWORD copySequence = 0;
    bool copyPrepared = false;
    bool captureSaving = false;
    DWORD alphaBackground = 1;
    COLORREF customColor = CLR_INVALID;
    UINT captureGridTenths = 50;
    const wchar_t* error = nullptr;
    uint64_t document = 0, serial = 0;
    size_t page = 0, shownPage = 0, count = 0;
    ULONGLONG lastNavigation = 0, navigationUntil = 0;
    SIZE decodeBounds{};
    bool pending = false, catalog = false, archive = false;
    int wheel = 0;
    RemoteView remoteView = RemoteView::none;
    RemoteView lastRemoteGrid = RemoteView::photos;
    Target localTabTarget;
    std::shared_ptr<const immich::Profile> remoteProfile;
    immich::Query remoteQuery;
    std::vector<immich::Album> remoteAlbums;
    std::vector<immich::Asset> remotePhotos;
    std::unordered_set<std::wstring> remoteIds;
    std::shared_ptr<const immich::Original> remoteOriginal;
    std::wstring remoteAlbumName, remoteDate, remoteCursor;
    unsigned remoteNext = 0;
    bool remoteLoading = false, remoteFailed = false, remoteAdvance = false, remoteActionBusy = false;
    bool originalRejected = false, remoteDirect = false, remoteActualRequested = false;
    OriginalAction afterOriginal = OriginalAction::none;
    immich::Worker remoteBrowse, remoteAction;

    bool toolbar_visible() const { return !fullscreen || revealBar || folder.active(); }
    RECT toolbar_area() const {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        rect.bottom = std::max(0L, rect.bottom - progress_height());
        rect.top = toolbar_visible() ?
            std::max(0L, rect.bottom - core.px(barHeight * static_cast<int>(toolbarLayout.rows()))) : rect.bottom;
        return rect;
    }
    RECT viewport() const {
        RECT rect{};
        GetClientRect(hwnd, &rect);
        if (!feed || folder.active()) rect.bottom = toolbar_area().top;
        return rect;
    }
    RECT canvas_output() const {
        auto rect = viewport();
        rect.bottom = std::min(rect.bottom, toolbar_area().top);
        return rect;
    }
    bool can_go_back() const {
        return remoteView == RemoteView::photo || (remoteView == RemoteView::photos && !remoteQuery.album.empty());
    }
    void go_back() {
        if (remoteView == RemoteView::photo) back_to_remote();
        else if (can_go_back()) select_remote_view(true);
    }
    bool filtered() const {
        return !remoteQuery.name.empty() || !remoteQuery.smart.empty() || !remoteQuery.from.empty() ||
               !remoteQuery.through.empty() || remoteQuery.favorites || !remoteQuery.city.empty() ||
               !remoteQuery.person.empty();
    }
    void clear_filter() {
        if (remoteView != RemoteView::photos || !filtered()) return;
        immich::Query clean;
        clean.album = remoteQuery.album;
        remoteQuery = std::move(clean);
        start_remote_grid(RemoteView::photos);
    }
    RECT gallery_header() const {
        auto rect = viewport();
        rect.bottom = std::min(rect.bottom, LONG(core.px(62)));
        return rect;
    }
    void paint_gallery_header(HDC dc, RECT dirty) const {
        const auto header = gallery_header();
        RECT clip{};
        if (!IntersectRect(&clip, &header, &dirty)) return;
        const auto& colors = core.colors();
        ui::fill(dc, header, colors.surface);
        ui::fill(dc, {0, header.bottom - core.px(1), header.right, header.bottom}, colors.line);
        const int inset = core.px(ui::space::lg);
        const bool albums = remoteView == RemoteView::albums;
        const wchar_t* title = albums ? L"Immich 앨범" :
            remoteAlbumName.empty() ? L"Immich 사진" : remoteAlbumName.c_str();
        const auto countLabel = std::to_wstring(folder.count()) + (albums ? L"개 앨범" : L"장의 사진");
        std::wstring status = remoteFailed ? L"목록을 불러오지 못했습니다 · 새로 고침으로 다시 시도" :
            remoteLoading ? countLabel + L" · 불러오는 중…" :
            remoteNext ? countLabel + L" · 아래로 스크롤해 더 보기" : countLabel;
        if (!albums && filtered() && !remoteFailed) {
            std::wstring criteria;
            if (remoteQuery.favorites) criteria += L" · 즐겨찾기";
            if (!remoteQuery.name.empty()) criteria += L" · 파일명 " + remoteQuery.name;
            if (!remoteQuery.smart.empty()) criteria += L" · 자연어 " + remoteQuery.smart;
            if (!remoteQuery.city.empty()) criteria += L" · " + remoteQuery.city;
            if (!remoteQuery.person.empty()) criteria += L" · " + remoteQuery.person;
            if (!remoteQuery.from.empty() || !remoteQuery.through.empty())
                criteria += L" · " + remoteQuery.from + L" ~ " + remoteQuery.through;
            status = countLabel + criteria + (remoteLoading ? L" · 불러오는 중…" : L"");
        }
        core.text(dc, {inset, core.px(7), header.right - inset, core.px(33)}, title, ui::Type::title, colors.text);
        core.text(dc, {inset, core.px(33), header.right - inset, header.bottom - core.px(5)},
                  status.c_str(), ui::Type::caption, remoteFailed ? colors.error : colors.muted);
    }
    COLORREF picture_background() const {
        if (!image || !image->alpha || !alphaBackground) return core.colors().canvas;
        return alphaBackground == customBackground ? customColor : backgroundColors[alphaBackground];
    }
    RECT start_panel(RECT area) const {
        const int margin = core.px(ui::space::lg);
        const int width = std::min(core.px(400), std::max(0, int(area.right) - 2 * margin));
        const int height = core.px(146);
        const int left = (area.right - width) / 2;
        const int top = (area.bottom - height) / 2;
        return {left, top, left + width, top + height};
    }
    SIZE bounds() const {
        const auto rect = viewport();
        return {std::max(1L, rect.right), std::max(1L, rect.bottom)};
    }
    void update_buttons() {
        if ((!count || !page) && GetFocus() == previous) SetFocus(hwnd);
        const bool more = remoteView == RemoteView::photo && remoteNext && !remoteFailed;
        if ((!count || (page + 1 >= count && !more)) && GetFocus() == next) SetFocus(hwnd);
        EnableWindow(previous, count && page > 0);
        EnableWindow(next, count && (page + 1 < count || more));
        EnableWindow(saveButton, !folder.active() && image && !saveThread.joinable());
        if (folder.active()) {
            if ((!folder.can_resize(-1) && GetFocus() == smaller) ||
                (!folder.can_resize(1) && GetFocus() == larger)) SetFocus(hwnd);
            EnableWindow(smaller, folder.can_resize(-1));
            EnableWindow(larger, folder.can_resize(1));
        }
    }
    void update_theme(UINT dpi) {
        if (core.update_resources(dpi, system_theme())) {
            core.set_font(previous, ui::Type::strong);
            core.set_font(next, ui::Type::strong);
            core.set_font(openButton, ui::Type::strong);
            core.set_font(openHome, ui::Type::strong);
            core.set_font(saveButton, ui::Type::strong);
            core.set_font(optionsButton, ui::Type::strong);
            core.release_previous_fonts();
            for (const auto button : {previous, next, openButton, openHome, saveButton, optionsButton, viewButton,
                                      smaller, larger, backButton, clearFilter, remoteFilter, remoteRefresh, localTab, remoteTab, photosTab, albumsTab})
                InvalidateRect(button, nullptr, FALSE);
        }
        core.apply_window_theme(hwnd);
        folder.theme_changed();
        if (toast) {
            toastDpi = 0;
            layout_toast();
            InvalidateRect(toast, nullptr, FALSE);
        }
        if (imageInfo) InvalidateRect(imageInfo, nullptr, FALSE);
        if (shortcutHelp) InvalidateRect(shortcutHelp, nullptr, FALSE);
    }
    void layout_toast(bool show = false) {
        if (!toast || (!show && !toastUntil)) return;
        const auto area = viewport();
        const int margin = core.px(ui::space::lg);
        const int width = std::min(core.px(feed && toastValue.size()>20?640:218), int(area.right) - 2 * margin);
        const int height = core.px(55);
        if (width <= 0 || area.bottom < height + 2 * margin) {
            ShowWindow(toast, SW_HIDE);
            return;
        }
        if (toastSize.cx != width || toastSize.cy != height || toastDpi != core.dpi()) {
            const int diameter = 2 * core.px(toastRadius);
            const auto region = core.high_contrast() ? nullptr :
                CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter);
            if (!SetWindowRgn(toast, region, FALSE) && region) DeleteObject(region);
            toastSize = {width, height};
            toastDpi = core.dpi();
        }
        SetWindowPos(toast, HWND_TOP, area.right - width - margin, margin, width, height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    void show_toast(const wchar_t* category, const wchar_t* value) {
        if (!toast) {
            toast = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_CLIPSIBLINGS | SS_OWNERDRAW, 0, 0, 0, 0, hwnd,
                                  reinterpret_cast<HMENU>(INT_PTR(toastId)), GetModuleHandleW(nullptr), nullptr);
            if (!toast) return;
        }
        toastCategory = category;
        toastValue = value;
        const auto name = toastCategory + L" · " + toastValue;
        SetWindowTextW(toast, name.c_str());
        toastUntil = GetTickCount64() + toastDuration;
        layout_toast(true);
        InvalidateRect(toast, nullptr, FALSE);
        if (IsWindowVisible(toast)) NotifyWinEvent(EVENT_SYSTEM_ALERT, toast, OBJID_WINDOW, CHILDID_SELF);
        SetTimer(hwnd, toastTimer, toastDuration, nullptr);
    }
    void draw_toast(const DRAWITEMSTRUCT& item) const {
        const auto& c = core.colors();
        const auto dc = item.hDC;
        const auto r = item.rcItem;
        const bool contrast = core.high_contrast();
        ui::fill(dc, r, c.surface);
        ui::detail::rounded_face(dc, r, core, c.surface, contrast ? c.border : c.line,
                                 core.px(toastRadius), contrast ? core.px(1) : 1);
        ui::fill(dc, {core.px(13), core.px(14), core.px(15), r.bottom - core.px(14)}, c.accent);
        const int left = core.px(25), right = r.right - core.px(12);
        core.text(dc, {left, core.px(7), right, core.px(27)}, toastCategory.c_str(), ui::Type::caption, c.muted);
        core.text(dc, {left, core.px(25), right, core.px(48)}, toastValue.c_str(), ui::Type::strong, c.text);
    }
    bool can_show_image_info() const {
        return image && !folder.active() && !capture.active() && generationPreview.pixels.empty();
    }
    void format_image_info(wchar_t (&summary)[96]) const {
        const auto scale = view.scale(bounds(), *image) * 100.0;
        const auto* prefix = remoteView == RemoteView::photo && !remoteOriginal ? L"미리보기 " : L"";
        swprintf_s(summary, L"%ls%u × %u px   ·   %.1f%%", prefix, image->sourceWidth, image->sourceHeight, scale);
    }
    void update_image_info() {
        if (!imageInfo) return;
        const auto area = viewport();
        const int margin = core.px(ui::space::md), height = core.px(55);
        const int width = std::min(core.px(304), int(area.right) - 2 * margin);
        if (!imageInfoEnabled || !can_show_image_info() || width <= 0 || area.bottom < height + 2 * margin) {
            if (IsWindowVisible(imageInfo)) ShowWindow(imageInfo, SW_HIDE);
            return;
        }
        const RECT panel{margin, margin, margin + width, margin + height};
        if (!IsWindowVisible(imageInfo) || !EqualRect(&panel, &imageInfoBounds)) {
            SetWindowPos(imageInfo, HWND_TOP, panel.left, panel.top, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            imageInfoBounds = panel;
        }
        wchar_t summary[96]{};
        format_image_info(summary);
        auto text = filename + L"\n" + summary;
        if (text != imageInfoText) {
            imageInfoText = std::move(text);
            SetWindowTextW(imageInfo, imageInfoText.c_str());
            InvalidateRect(imageInfo, nullptr, FALSE);
        }
    }
    void draw_image_info(const DRAWITEMSTRUCT& item) const {
        const auto& palette = core.colors();
        const auto area = item.rcItem;
        ui::fill(item.hDC, area, palette.surface);
        ui::frame(item.hDC, area, core.high_contrast() ? palette.border : palette.line, core.px(1));
        if (!can_show_image_info()) return;
        wchar_t summary[96]{};
        format_image_info(summary);
        const int inset = core.px(ui::space::md);
        core.text(item.hDC, {inset, core.px(5), area.right - inset, core.px(28)},
                  filename.c_str(), ui::Type::strong, palette.text);
        core.text(item.hDC, {inset, core.px(28), area.right - inset, core.px(49)},
                  summary, ui::Type::caption, palette.muted);
    }
    void layout_shortcut_help() {
        if (!shortcutHelp) return;
        const auto area = viewport();
        const int margin = core.px(ui::space::md);
        const int width = std::min(core.px(448), int(area.right) - 2 * margin);
        if (!shortcutHelpEnabled || capture.active() || width <= 2 * margin || area.bottom <= 2 * margin) {
            ShowWindow(shortcutHelp, SW_HIDE);
            return;
        }
        RECT text{0, 0, width - 2 * margin, 0};
        if (const auto dc = GetDC(hwnd)) {
            const auto font = SelectObject(dc, core.font(ui::Type::body));
            DrawTextW(dc, shortcutText, -1, &text, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, font);
            ReleaseDC(hwnd, dc);
        }
        const int height = std::min(int(area.bottom) - 2 * margin, int(text.bottom) + 2 * margin);
        SetWindowPos(shortcutHelp, HWND_TOP, area.right - width - margin, margin, width, height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    void draw_shortcut_help(const DRAWITEMSTRUCT& item) const {
        const auto& palette = core.colors();
        ui::fill(item.hDC, item.rcItem, palette.surface);
        ui::frame(item.hDC, item.rcItem, core.high_contrast() ? palette.border : palette.line, core.px(1));
        auto text = item.rcItem;
        const int inset = core.px(ui::space::md);
        InflateRect(&text, -inset, -inset);
        core.text(item.hDC, text, shortcutText, ui::Type::body, palette.text, DT_WORDBREAK | DT_NOPREFIX);
    }
    void update_visibility() {
        const bool tiles = folder.active(), toolbar = toolbar_visible();
        const bool documentOpen = tiles || !source.empty();
        const bool remote = remoteView != RemoteView::none;
        const bool albums = remote && (remoteView == RemoteView::albums || !remoteQuery.album.empty());
        ShowWindow(openButton, toolbar ? SW_SHOWNA : SW_HIDE);
        ShowWindow(openHome, documentOpen || generation>=0 ? SW_HIDE : SW_SHOWNA);
        ShowWindow(saveButton, toolbar ? SW_SHOWNA : SW_HIDE);
        ShowWindow(optionsButton, toolbar ? SW_SHOWNA : SW_HIDE);
        ShowWindow(viewButton, toolbar && !remote ? SW_SHOWNA : SW_HIDE);
        ShowWindow(localTab, toolbar ? SW_SHOWNA : SW_HIDE);
        ShowWindow(remoteTab, toolbar ? SW_SHOWNA : SW_HIDE);
        ShowWindow(photosTab, toolbar && remote ? SW_SHOWNA : SW_HIDE);
        ShowWindow(albumsTab, toolbar && remote ? SW_SHOWNA : SW_HIDE);
        SendMessageW(localTab, BM_SETCHECK, remote ? BST_UNCHECKED : BST_CHECKED, 0);
        SendMessageW(remoteTab, BM_SETCHECK, remote ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(photosTab, BM_SETCHECK, remote && !albums ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(albumsTab, BM_SETCHECK, albums ? BST_CHECKED : BST_UNCHECKED, 0);
        ShowWindow(previous, toolbar && documentOpen && !tiles ? SW_SHOWNA : SW_HIDE);
        ShowWindow(next, toolbar && documentOpen && !tiles ? SW_SHOWNA : SW_HIDE);
        ShowWindow(smaller, toolbar && tiles ? SW_SHOWNA : SW_HIDE);
        ShowWindow(larger, toolbar && tiles ? SW_SHOWNA : SW_HIDE);
        ShowWindow(backButton, toolbar && can_go_back() ? SW_SHOWNA : SW_HIDE);
        ShowWindow(clearFilter, toolbar && remoteView == RemoteView::photos && filtered() ? SW_SHOWNA : SW_HIDE);
        ShowWindow(remoteFilter, toolbar && remoteView == RemoteView::photos ? SW_SHOWNA : SW_HIDE);
        ShowWindow(remoteRefresh, toolbar && remoteView != RemoteView::none ? SW_SHOWNA : SW_HIDE);
    }
    void layout(bool placeToolbar = true) {
        RECT client{};
        GetClientRect(hwnd, &client);
        constexpr int buttonTop = (barHeight - ui::metrics::toolbarButton) / 2;
        const int right = int(client.right) - core.px(toolbarInset);
        const int optionsLeft = right - core.px(optionsWidth);
        const int left = core.px(ui::space::sm);
        const int button = core.px(openWidth);
        const int gap = core.px(ui::space::xs);
        const int refreshLeft = optionsLeft - (remoteView != RemoteView::none ? gap + button : 0);
        if (placeToolbar) {
            if (!toolbar_visible()) toolbarLayout.place({}, {});
            else {
                const int rowTop = static_cast<int>(client.bottom) - progress_height() - core.px(barHeight);
                const int nameWidth = std::clamp(core.dip(client.right) - 205, 112, 230);
                const RECT row{left + 2 * button + 2 * gap, rowTop + core.px(buttonTop),
                               refreshLeft - gap, rowTop + core.px(buttonTop + ui::metrics::toolbarButton)};
                using Group = ui::ToolbarLayout::Group;
                const bool contentOpen = folder.active() || !source.empty();
                const Group info{{nullptr, nameWidth}, {nullptr, 70}};
                const Group tiles{{smaller, tileButtonWidth}, {larger, tileButtonWidth}};
                const Group pages{{previous, navigationWidth}, {next, navigationWidth}};
                const Group sources{{localTab, sourceTabWidth}, {remoteTab, sourceTabWidth}};
                const Group search{{remoteFilter, openWidth}};
                const Group activeSearch{{remoteFilter, openWidth}, {clearFilter, openWidth}};
                const Group local{{viewButton, viewButtonWidth}};
                const Group library{{photosTab, collectionTabWidth}, {albumsTab, collectionTabWidth}};
                const Group nested{{backButton, openWidth}, {photosTab, collectionTabWidth}, {albumsTab, collectionTabWidth}};
                toolbarLayout.place(row, {
                    contentOpen && !(folder.active() && remoteView != RemoteView::none) ? info : Group{},
                    folder.active() ? tiles : contentOpen ? pages : Group{},
                    sources,
                    remoteView == RemoteView::photos ? (filtered() ? activeSearch : search) : Group{},
                    remoteView == RemoteView::none ? local : can_go_back() ? nested : library
                }, left, right, true);
            }
        }
        const auto content = viewport();
        const auto toolbar = toolbar_area();
        const int start = toolbar.top + core.px(buttonTop);
        const int bottom = start + core.px(ui::metrics::toolbarButton);
        ui::place(openButton, {left, start, left + button, bottom});
        ui::place(saveButton, {left + button + gap, start, left + 2 * button + gap, bottom});
        ui::place(optionsButton, {optionsLeft, start, right, bottom});
        ui::place(remoteRefresh, {refreshLeft, start, refreshLeft + button, bottom});
        if (gpuCanvas) ui::place(gpuCanvas, canvas_output());
        if (folder.active()) {
            auto grid = content;
            if (remoteView != RemoteView::none) grid.top = gallery_header().bottom;
            folder.layout(grid);
        }
        layout_toast();
        layout_shortcut_help();
        if (source.empty() && !folder.active()) {
            const auto panel = start_panel(content);
            const int width = core.px(120);
            const int panelLeft = (panel.left + panel.right - width) / 2;
            const int top = panel.top + core.px(27);
            ui::place(openHome, {panelLeft, top, panelLeft + width, top + core.px(38)});
            return;
        }
    }
    void submit_page(int direction, bool preview) {
        decodeBounds = bounds();
        pending = true;
        loader.submit(Request{document, ++serial, decodeBounds, page, direction, {}, {}, {}, preview});
    }
    void request(size_t index, int direction, bool repeated = false) {
        if (index >= count || index == page) return;
        if (remoteView == RemoteView::photo) {
            page = index;
            display_remote_photo();
            return;
        }
        const auto now = GetTickCount64();
        const bool rapid = repeated || pending || (lastNavigation && now - lastNavigation < navigationDelay);
        lastNavigation = now;
        if (rapid) {
            navigationUntil = now + navigationDelay;
            SetTimer(hwnd, navigationTimer, navigationDelay, nullptr);
        }
        neural.cancel();
        view.reset_image();
        page = index;
        submit_page(direction, rapid);
        update_buttons();
    }
    void navigate(int direction, size_t steps = 1, bool repeated = false) {
        if (!count) return;
        if (remoteView == RemoteView::photo && direction > 0 && page + 1 == count && remoteNext && !remoteFailed) {
            remoteAdvance = true;
            load_remote_page();
            return;
        }
        const size_t index = direction < 0 ? page - std::min(page, steps) : page + std::min(count - page - 1, steps);
        request(index, direction, repeated || steps > 1);
    }
    void refresh() {
        const auto area = bounds();
        if (remoteView == RemoteView::photo) {
            if (image && !pending && !remoteOriginal && !originalRejected && !IsIconic(hwnd)) {
                const auto scale = view.scale(area, *image);
                if (view.mode == FitMode::actual || image->sourceWidth * scale > image->width * 1.12 ||
                    image->sourceHeight * scale > image->height * 1.12) request_original();
            }
            return;
        }
        if (!catalog || pending || navigationUntil || !image || image->preview || IsIconic(hwnd)) return;
        const double width = image->sourceWidth, height = image->sourceHeight;
        const double scale = std::min({1.0, view.scale(area, *image), 8192 / width, 8192 / height,
                                       std::sqrt(12000000.0 / (width * height))});
        const SIZE needed{std::max(1L, std::lround(width * scale)), std::max(1L, std::lround(height * scale))};
        // A slightly undersized fit decode still loses lines at actual size.
        const double threshold = view.scale(area, *image) >= 1.0 ? 1.0 : 1.12;
        if ((needed.cx > image->width * threshold || needed.cy > image->height * threshold) &&
            (needed.cx > decodeBounds.cx || needed.cy > decodeBounds.cy)) {
            decodeBounds = needed;
            pending = true;
            loader.submit(Request{document, ++serial, decodeBounds, page, 0, {}, {}, {}});
        }
    }
    void repaint_view() {
        if (image && !capture.active()) view.limit(bounds(), *image);
        SetTimer(hwnd, resizeTimer, 120, nullptr);
        if (gpuVisible) refresh_picture();
        else InvalidateRect(hwnd, nullptr, FALSE);
    }
    void magnify(POINT point, double factor) {
        if (!image) return;
        const auto area = bounds();
        double limit = 64.0;
        if (capture.active()) {
            const auto minimum = std::max(0.25, captureGridTenths * 0.00125);
            limit = std::max(limit, area.cx * minimum / (view.scale(area, *image) / view.zoom));
        }
        view.magnify(area, *image, point, factor, !capture.active(), limit);
        repaint_view();
    }
    void center_zoom(bool enlarge) {
        const auto area = bounds();
        magnify({area.cx / 2, area.cy / 2}, enlarge ? 1.25 : 0.8);
    }
    void begin_pan(POINT point, PanDrag button) {
        const auto area = canvas_output();
        if (!image || captureSaving || panDrag != PanDrag::none || GetCapture() == hwnd ||
            !PtInRect(&area, point) || (!capture.active() && !view.can_pan(bounds(), *image))) return;
        SetFocus(hwnd);
        dragPoint = point;
        panDrag = button;
        SetCapture(hwnd);
        SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    }
    void move_pan(POINT point) {
        if (!image || (point.x == dragPoint.x && point.y == dragPoint.y)) return;
        view.panX += point.x - dragPoint.x;
        view.panY += point.y - dragPoint.y;
        dragPoint = point;
        if (!capture.active()) view.limit(bounds(), *image);
        if (!gpuVisible) InvalidateRect(hwnd, nullptr, FALSE);
        else if (!panQueued) {
            panQueued = PostMessageW(hwnd, panMessage, 0, 0) != FALSE;
            if (!panQueued) refresh_picture(false);
        }
    }
    void end_pan() {
        if (panDrag == PanDrag::none) return;
        panDrag = PanDrag::none;
        if (GetCapture() == hwnd) ReleaseCapture();
    }
    void rotate_image(bool clockwise) {
        if (!image) return;
        const int steps = GetKeyState(VK_CONTROL) < 0 ? 1 : GetKeyState(VK_SHIFT) < 0 ? 2 : 10;
        view.rotate(clockwise ? steps : -steps);
        repaint_view();
        if (view.halfDegrees)
            swprintf_s(rotationText, L"%+.1f°", view.halfDegrees / 2.0);
        else wcscpy_s(rotationText, L"0°");
        show_toast(L"이미지 회전", rotationText);
    }
    void flip_image(bool horizontal) {
        if (!image || captureSaving) return;
        end_pan();
        if (capture.active()) capture.reflect_selection(capture_plane().image, horizontal);
        auto& flip = horizontal ? view.flipX : view.flipY;
        flip = !flip;
        repaint_view();
    }
    void set_mode(FitMode mode) {
        const bool saved = save_view_setting(modeValue, static_cast<DWORD>(mode));
        remoteActualRequested = remoteView == RemoteView::photo && mode == FitMode::actual;
        view.mode = mode;
        view.reset();
        repaint_view();
        show_toast(saved ? L"보기 모드" : L"보기 모드 · 저장 실패", modeNames[static_cast<size_t>(mode)]);
    }
    void choose_background() {
        const auto initial = customColor != CLR_INVALID ? customColor :
            (alphaBackground ? backgroundColors[alphaBackground] : core.colors().canvas);
        BackgroundDialog dialog{ui::DialogAppearance(core.theme()), {}, initial};
        const auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(305), hwnd,
            BackgroundDialog::procedure, reinterpret_cast<LPARAM>(&dialog));
        if (result == IDOK) {
            customColor = dialog.value;
            set_alpha_background(customBackground);
        } else if (result == -1) show_toast(L"투명 배경", L"색상 선택기를 열 수 없습니다.");
    }
    void set_alpha_background(DWORD color) {
        alphaBackground = color;
        const bool saved = (color != customBackground ||
            fw3::data::write(L"FW3 ImageView", L"TransparencyColor", &customColor, sizeof(customColor))) &&
            fw3::data::write(L"FW3 ImageView", L"TransparencyBackground", &color, sizeof(color));
        refresh_picture();
        show_toast(saved ? L"투명 배경" : L"투명 배경 · 저장 실패", color == customBackground ? L"사용자 지정" : backgroundNames[color]);
    }
    void set_filter(Filter filter) {
        const bool saved = save_view_setting(filterValue, static_cast<DWORD>(filter));
        if (view.filter != filter) neural.cancel(!neural_filter(filter));
        view.filter = filter;
        repaint_view();
        show_toast(saved ? L"확대 보간" : L"확대 보간 · 저장 실패", filterNames[static_cast<size_t>(filter)]);
    }
    void fill_monitor(const RECT& monitor) {
        SetWindowPos(hwnd, HWND_TOP, monitor.left, monitor.top, monitor.right - monitor.left,
                     monitor.bottom - monitor.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
    }
    void toggle_fullscreen(bool save = true) {
        revealBar=false;KillTimer(hwnd,76);
        const bool visible = IsWindowVisible(hwnd) != FALSE;
        if (!fullscreen) {
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (!GetWindowPlacement(hwnd, &windowedPlacement) ||
                !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
            windowedStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
            if (!visible) {
                windowedStyle |= WS_VISIBLE;
                windowedPlacement.showCmd = SW_SHOWNORMAL;
            }
            fullscreen = true;
            const auto frameStyle = static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW | (visible ? 0 : WS_VISIBLE));
            SetWindowLongPtrW(hwnd, GWL_STYLE, windowedStyle & ~frameStyle);
            fill_monitor(monitor.rcMonitor);
        } else {
            fullscreen = false;
            SetWindowLongPtrW(hwnd, GWL_STYLE, windowedStyle);
            SetWindowPlacement(hwnd, &windowedPlacement);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        }
        end_pan();
        if (visible) SetFocus(hwnd);
        update_visibility();
        layout();
        repaint_view();
        if (save && !save_view_setting(fullscreenValue, fullscreen ? 1 : 0))
            show_toast(L"전체화면 · 저장 실패", fullscreen ? L"켜짐" : L"꺼짐");
    }
    void file_association(bool enable) {
        try {
            if (!enable) {
                unregister_associations(HKEY_CURRENT_USER);
                SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
                return;
            }
            const auto executable = viewer_executable(false);
            const bool installed = has_installed_associations(executable);
            if (!installed) {
                register_associations(HKEY_CURRENT_USER, executable);
                SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
            }
            const auto* settings = installed && !has_associations(HKEY_CURRENT_USER)
                ? L"ms-settings:defaultapps?registeredAppMachine=FW3%20ImageView"
                : L"ms-settings:defaultapps?registeredAppUser=FW3%20ImageView";
            const auto opened = ShellExecuteW(hwnd, L"open", settings, nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(opened) <= 32)
                ShellExecuteW(hwnd, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
        } catch (const Error& failure) {
            MessageBoxW(hwnd, failure.message, L"FW3 ImageView", MB_OK | MB_ICONERROR);
        }
    }
    void shortcuts() {
        MessageBoxW(hwnd, shortcutText, L"FW3 ImageView · 단축키", MB_OK);
    }
    void reset_rotation() {
        if (!image) return;
        view.reset_rotation();
        repaint_view();
        show_toast(L"이미지 회전", L"회전 초기화 · 0°");
    }
    void options_menu(const POINT* point = nullptr) {
        const auto menu = CreatePopupMenu();
        const auto filters = CreatePopupMenu(), backgrounds = CreatePopupMenu(), fit = CreatePopupMenu();
        const auto captureMenu = CreatePopupMenu(), remote = CreatePopupMenu(), files = CreatePopupMenu();
        const auto transform = image ? CreatePopupMenu() : nullptr;
        if (!menu || !filters || !backgrounds || !fit || !captureMenu || !remote || !files || (image && !transform)) {
            for (auto handle : {menu, filters, backgrounds, fit, captureMenu, remote, files, transform})
                if (handle) DestroyMenu(handle);
            return;
        }
        const auto submenu = [menu](HMENU child, const wchar_t* label) {
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(child), label);
        };
        AppendMenuW(menu, MF_STRING, pickFolderId, L"폴더 열기…\tCtrl+Shift+O");
        if (can_go_back()) AppendMenuW(menu, MF_STRING, backId, L"상위 목록으로\tBackspace");
        if (image) {
            AppendMenuW(menu, MF_STRING | (saveThread.joinable() ? MF_GRAYED : 0), saveId, L"다른 이름으로 저장…\tCtrl+S");
            AppendMenuW(menu, MF_STRING, copyId, L"이미지 복사\tCtrl+C");
            AppendMenuW(menu, MF_STRING | (saveThread.joinable() ? MF_GRAYED : 0), captureId, L"영역 캡처\tS");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (fullscreen ? MF_CHECKED : 0), fullscreenId, L"전체화면\tF11");
        if (folder.active()) {
            AppendMenuW(menu, MF_STRING | (folder.can_resize(1) ? 0 : MF_GRAYED), largerId, L"타일 크게\t+");
            AppendMenuW(menu, MF_STRING | (folder.can_resize(-1) ? 0 : MF_GRAYED), smallerId, L"타일 작게\t−");
        } else if (image) {
            AppendMenuW(menu, MF_STRING, zoomInId, L"확대\t+");
            AppendMenuW(menu, MF_STRING, zoomOutId, L"축소\t−");
            AppendMenuW(transform, MF_STRING, rotateLeftId, L"왼쪽으로 회전\tQ");
            AppendMenuW(transform, MF_STRING, rotateRightId, L"오른쪽으로 회전\tW");
            AppendMenuW(transform, MF_STRING, resetRotationId, L"회전 초기화\tR");
            AppendMenuW(transform, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(transform, MF_STRING | (view.flipX ? MF_CHECKED : 0), flipXId, L"좌우 반전\t[");
            AppendMenuW(transform, MF_STRING | (view.flipY ? MF_CHECKED : 0), flipYId, L"상하 반전\t]");
            submenu(transform, L"회전 및 반전");
        }
        AppendMenuW(fit, MF_STRING, actualId, L"원래 크기\t1");
        AppendMenuW(fit, MF_STRING, verticalId, L"세로 채우기\t2");
        AppendMenuW(fit, MF_STRING, horizontalId, L"가로 채우기\t3");
        AppendMenuW(fit, MF_STRING, proportionalId, L"비율 채우기\t4");
        CheckMenuRadioItem(fit, actualId, proportionalId, actualId + static_cast<UINT>(view.mode), MF_BYCOMMAND);
        submenu(fit, L"보기 모드\t0");
        const auto lastFilter = static_cast<UINT>(std::size(filterNames) - 1);
        for (UINT i = lastFilter + 1; i > 0; --i)
            AppendMenuW(filters, MF_STRING, nearestId + i - 1, filterNames[i - 1]);
        CheckMenuRadioItem(filters, 0, lastFilter, lastFilter - static_cast<UINT>(view.filter), MF_BYPOSITION);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(filters), L"확대 보간\tI");
        for (UINT i = 0; i < std::size(backgroundNames); ++i)
            AppendMenuW(backgrounds, MF_STRING, backgroundId + i, backgroundNames[i]);
        AppendMenuW(backgrounds, MF_STRING, backgroundId + customBackground, L"사용자 지정 색상…");
        CheckMenuRadioItem(backgrounds, backgroundId, backgroundId + customBackground,
                           backgroundId + alphaBackground, MF_BYCOMMAND);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(backgrounds), L"투명 배경\tB");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(captureMenu, MF_STRING, captureOptionsId, L"저장 설정…");
        AppendMenuW(captureMenu, MF_STRING, captureGridId, L"픽셀 격자…");
        submenu(captureMenu, L"캡처 설정");
        const auto enabled = MF_STRING | (remoteActionBusy ? MF_GRAYED : 0);
        if (remoteView != RemoteView::none) {
            if (remoteView == RemoteView::photos) {
                AppendMenuW(remote, MF_STRING, remoteFilterId, L"검색 및 필터…\tCtrl+F");
                if (filtered()) AppendMenuW(remote, MF_STRING, clearFilterId, L"검색 조건 지우기");
            }
            if (remoteView == RemoteView::photo && page < remotePhotos.size()) {
                AppendMenuW(remote, enabled, remoteOriginalId, L"원본 다운로드…");
                AppendMenuW(remote, enabled, remoteFavoriteId,
                            remotePhotos[page].favorite ? L"즐겨찾기 해제\tShift+F" : L"즐겨찾기에 추가\tShift+F");
                AppendMenuW(remote, enabled, remoteAddId, L"앨범에 추가…");
            }
            AppendMenuW(remote, enabled, remoteUploadId, L"사진 업로드…");
            AppendMenuW(remote, MF_STRING, remoteRefreshId, L"새로 고침\tF5");
            AppendMenuW(remote, MF_SEPARATOR, 0, nullptr);
        }
        AppendMenuW(remote, enabled, remoteLoginId, L"로그인…");
        AppendMenuW(remote, enabled, remoteSettingsId, L"API 키 설정…");
        if (remoteProfile && remoteProfile->session) AppendMenuW(remote, enabled, remoteLogoutId, L"로그아웃");
        submenu(remote, L"Immich");
        AppendMenuW(files, MF_STRING, registerId, L"Windows 기본 앱 설정…");
        if (has_associations(HKEY_CURRENT_USER))
            AppendMenuW(files, MF_STRING, unregisterId, L"사용자 파일 연결 등록 해제");
        submenu(files, L"Windows 파일 연결");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, shortcutsId, L"단축키 안내\tF1");
        RECT anchor{};
        GetWindowRect(optionsButton, &anchor);
        using Icon = ui::ToolIcon;
        const std::initializer_list<ui::MenuIcon> icons{
            {backgroundId + customBackground, Icon::palette},
            {pickFolderId, Icon::folder}, {backId, Icon::up}, {saveId, Icon::saveAs}, {copyId, Icon::clipboard},
            {captureId, Icon::crop}, {zoomInId, Icon::zoomIn}, {zoomOutId, Icon::zoomOut},
            {largerId, Icon::zoomIn}, {smallerId, Icon::zoomOut}, {shortcutsId, Icon::help},
            {rotateLeftId, Icon::rotateLeft}, {rotateRightId, Icon::rotateRight}, {resetRotationId, Icon::restore},
            {remoteFilterId, Icon::filter}, {remoteOriginalId, Icon::download}, {remoteUploadId, Icon::upload},
            {remoteFavoriteId, Icon::heart}, {remoteRefreshId, Icon::refresh}
        };
        const auto selected = point ? ui::track_popup_menu(core, menu, TPM_LEFTALIGN, point->x, point->y, hwnd, icons)
            : ui::track_popup_menu(core, menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, anchor.right, anchor.top, hwnd, icons, optionsButton);
        DestroyMenu(menu);
        if (selected == shortcutsId) shortcuts();
        else if (selected == pickFolderId) choose_folder(true);
        else if (selected == copyId) copy_current();
        else if (selected == saveId) choose_save();
        else if (selected == backId) go_back();
        else if (selected == remoteFilterId) filter_remote();
        else if (selected == clearFilterId) clear_filter();
        else if (selected == remoteRefreshId) refresh_remote();
        else if (selected == rotateLeftId || selected == rotateRightId) rotate_image(selected == rotateRightId);
        else if (selected == flipXId || selected == flipYId) flip_image(selected == flipXId);
        else if (selected == resetRotationId) reset_rotation();
        else if (selected == largerId || selected == smallerId) change_tile_size(selected == largerId ? 1 : -1);
        else if (selected == captureId) begin_capture();
        else if (selected == captureOptionsId) capture_options();
        else if (selected == captureGridId) capture_grid_options();
        else if (selected >= actualId && selected <= proportionalId) set_mode(static_cast<FitMode>(selected - actualId));
        else if (selected >= nearestId && selected <= spanv2Id) set_filter(static_cast<Filter>(selected - nearestId));
        else if (selected == backgroundId + customBackground) choose_background();
        else if (selected >= backgroundId && selected < backgroundId + std::size(backgroundNames))
            set_alpha_background(selected - backgroundId);
        else if (selected == fullscreenId) toggle_fullscreen();
        else if (selected == zoomInId || selected == zoomOutId) center_zoom(selected == zoomInId);
        else if (selected == registerId || selected == unregisterId) file_association(selected == registerId);
        else if (selected == remoteSettingsId) configure_remote();
        else if (selected == remoteLoginId) login_remote();
        else if (selected == remoteLogoutId) logout_remote();
        else if (selected == remoteOriginalId) download_remote();
        else if (selected == remoteFavoriteId) favorite_remote();
        else if (selected == remoteAddId) add_remote_to_album();
        else if (selected == remoteUploadId) upload_remote();
    }
    void show_gpu(bool visible) {
        if (!gpuCanvas || visible == gpuVisible) return;
        gpuVisible = visible;
        ShowWindow(gpuCanvas, visible ? SW_SHOWNA : SW_HIDE);
        if (visible) KillTimer(hwnd, gpuIdleTimer);
        else {
            // Keep the swap chain and upload warm across short zoom/fit cycles.
            if (!SetTimer(hwnd, gpuIdleTimer, 5000, nullptr)) gpu.release();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    bool paint_gpu(RECT area, DrawRegion region, ViewTransform transform, COLORREF background) {
        if (navigationUntil || image->preview) return false;
        const auto output = canvas_output();
        if (IsRectEmpty(&output)) return false;
        const bool automatic = !transform.active() && view.mode == FitMode::proportional && view.zoom == 1.0;
        if (automatic && view.scale({area.right, area.bottom}, *image) <= 1.0) {
            if (neural_filter(view.filter)) neural.cancel();
            return false;
        }
        if (!gpu.prepare(hwnd, qualityPaintMessage)) return false;
        if (!gpuCanvas) {
            gpuCanvas = CreateWindowExW(0, gpuClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, output.right, output.bottom,
                                       hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
            if (!gpuCanvas) return false;
            SetWindowPos(gpuCanvas, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        frame.release();
        show_gpu(true);
        auto picture = image;
        auto sampling = view.filter;
        if (neural_filter(sampling)) {
            if (const auto upscaled = neural.match(image, sampling, region)) {
                picture = upscaled->image;
                region = upscaled->remap(region);
                sampling = Filter::cubic;
            } else sampling = Filter::fsr;
        }
        return gpu.paint(gpuCanvas, {output.right, output.bottom}, picture, region, transform, sampling, core.colors().canvas, background);
    }
    void update_title(bool announceSelection = false) {
        std::wstring title = L"FW3 ImageView";
        if (remoteView != RemoteView::none) title += L" · Immich" + (remoteView == RemoteView::photo ? L" · " + filename : L"");
        else if (folder.active()) title += L" · " + folder.path().native();
        else if (!source.empty()) {
            title += L" · " + (archive || filename.empty() ? source : filename);
            if (archive && !filename.empty() && filename != source) title += L" · " + filename;
        }
        if (announceSelection && folder.active()) {
            if (const auto index = folder.selected_index()) {
                title += L" · " + std::to_wstring(*index + 1) + L" / " + std::to_wstring(folder.count());
                if (remoteView == RemoteView::photos && *index < remotePhotos.size())
                    title += L" · " + remotePhotos[*index].name;
                else if (remoteView == RemoteView::albums && *index < remoteAlbums.size())
                    title += L" · " + remoteAlbums[*index].name;
                else if (remoteView == RemoteView::none)
                    title += L" · " + folder.selected_path().filename().native();
            }
        }
        SetWindowTextW(hwnd, title.c_str());
    }
    void stop_archive() {
        gallery.reset();
        if (job) job->cancel();
        job.reset();
    }
    void choose_file() {
        try {
            auto path = pick_file(hwnd);
            if (!path.empty()) {
                open(Target{std::move(path), {}});
                SetFocus(hwnd);
            }
        } catch (const Error& failure) {
            MessageBoxW(hwnd, failure.message, L"FW3 ImageView", MB_OK | MB_ICONERROR);
        } catch (...) {
            MessageBoxW(hwnd, L"선택한 파일을 열 수 없습니다.", L"FW3 ImageView", MB_OK | MB_ICONERROR);
        }
    }
    void open_folder(fs::path path, std::wstring initialName = {}) {
        if (remoteView != RemoteView::none) leave_remote();
        if (path.has_relative_path() && !path.has_filename()) path = path.parent_path();
        end_pan();
        capture.end();
        stop_archive();
        loader.cancel();
        neural.cancel();
        frame.release();
        image.reset();
        gpu.release_image();
        show_gpu(false);
        KillTimer(hwnd, navigationTimer);
        KillTimer(hwnd, resizeTimer);
        navigationUntil = 0;
        error = nullptr;
        folder.open(std::move(path), std::move(initialName));
        SetWindowTextW(viewButton, L"폴더 보기");
        update_visibility();
        layout();
        update_title();
        update_buttons();
        SetFocus(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void choose_folder(bool browse) {
        try {
            if (!browse && remoteView == RemoteView::photo) {
                back_to_remote();
                return;
            }
            if (!browse && !archive && !documentPath.empty()) {
                auto name = filename.empty() ? documentPath.filename().wstring() : filename;
                open_folder(documentPath.parent_path(), std::move(name));
            } else {
                fs::path path;
                const auto initial = folder.active() ? folder.path() : documentPath.parent_path();
                const auto result = ui::choose_folder(hwnd, L"이미지 폴더 열기", initial, path);
                if (FAILED(result)) throw Error{L"폴더 선택 창을 열 수 없습니다."};
                if (result == S_OK) open_folder(std::move(path));
            }
        } catch (const Error& failure) {
            MessageBoxW(hwnd, failure.message, L"FW3 ImageView", MB_OK | MB_ICONERROR);
        } catch (...) {
            MessageBoxW(hwnd, L"폴더를 열 수 없습니다.", L"FW3 ImageView", MB_OK | MB_ICONERROR);
        }
    }
    void open_selected_tile() {
        if (remoteView == RemoteView::photos || remoteView == RemoteView::albums) {
            const auto index = folder.selected_index();
            if (!index) return;
            if (remoteView == RemoteView::albums && *index < remoteAlbums.size()) {
                const auto album = remoteAlbums[*index];
                remoteQuery = {};
                remoteQuery.album = album.id;
                remoteAlbumName = album.name;
                start_remote_grid(RemoteView::photos);
            } else if (remoteView == RemoteView::photos && *index < remotePhotos.size()) {
                page = *index;
                display_remote_photo();
            }
            return;
        }
        auto path = folder.selected_path();
        if (!path.empty()) open(Target{std::move(path), {}});
    }
    void change_tile_size(int direction) {
        if (!folder.can_resize(direction)) return;
        folder.set_size(folder.size_index() + direction);
        (void)save_view_setting(L"FolderTileSize", static_cast<DWORD>(folder.size_index()));
        update_buttons();
    }
    void view_menu() {
        if (remoteView != RemoteView::none) return;
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, singleId, L"이미지 보기");
        AppendMenuW(menu, MF_STRING, folderId, L"폴더 보기\tG");
        CheckMenuRadioItem(menu, singleId, folderId, folder.active() ? folderId : singleId, MF_BYCOMMAND);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, pickFolderId, L"폴더 열기…\tCtrl+Shift+O");
        RECT anchor{};
        GetWindowRect(viewButton, &anchor);
        const auto selected = ui::track_popup_menu(core, menu, TPM_LEFTALIGN | TPM_BOTTOMALIGN,
                                                   anchor.left, anchor.top, hwnd, {}, viewButton);
        DestroyMenu(menu);
        if (selected == singleId && folder.active()) {
            if (folder.count()) open_selected_tile();
            else choose_file();
        } else if (selected == folderId && !folder.active()) choose_folder(false);
        else if (selected == pickFolderId) choose_folder(true);
    }

    void clear_remote_image() {
        end_pan();
        capture.end();
        stop_archive();
        loader.cancel();
        neural.cancel();
        ++document;
        ++serial;
        KillTimer(hwnd, navigationTimer);
        KillTimer(hwnd, resizeTimer);
        navigationUntil = 0;
        frame.release();
        image.reset();
        remoteOriginal.reset();
        gpu.release_image();
        show_gpu(false);
        view.reset_image();
        documentPath.clear();
        source.clear();
        filename.clear();
        error = nullptr;
        archive = catalog = pending = originalRejected = false;
        remoteActualRequested = false;
        afterOriginal = OriginalAction::none;
        count = 0;
    }

    void leave_remote() {
        remoteBrowse.cancel();
        clear_remote_image();
        folder.close_remote();
        remoteView = RemoteView::none;
        SetWindowTextW(viewButton, L"이미지 보기");
        remoteDirect = false;
        remotePhotos.clear();
        remoteAlbums.clear();
        remoteIds.clear();
        remoteCursor.clear();
        remoteNext = 0;
        remoteLoading = remoteFailed = remoteAdvance = false;
    }

    void update_source_layout() {
        update_visibility();
        layout();
        update_title();
        update_buttons();
        SetFocus(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void remember_local_tab() {
        if (folder.active()) {
            localTabTarget = {folder.path(), {}, true};
            const auto selected = folder.selected_path();
            if (!selected.empty()) localTabTarget.selection.entry = selected.filename().native();
        } else if (documentPath.empty()) localTabTarget = {};
        else if (archive) {
            localTabTarget = {documentPath, {}};
            localTabTarget.selection.gallery = gallery;
            if (image && shownPage < count) localTabTarget.selection.page = static_cast<uint32_t>(shownPage + 1);
        } else {
            localTabTarget = {filename.empty() ? documentPath : documentPath.parent_path() / filename, {}};
        }
    }

    void select_local_tab() {
        if (remoteView == RemoteView::none) return;
        leave_remote();
        if (localTabTarget.folder) open_folder(localTabTarget.path, localTabTarget.selection.entry);
        else if (!localTabTarget.path.empty()) open(localTabTarget);
        else update_source_layout();
    }

    void select_remote_view(bool albums, bool resume = false) {
        try {
            if (!remoteProfile) {
                const auto profile = immich::active_profile();
                if (!profile) {
                    login_remote();
                    return;
                }
                remoteProfile = std::make_shared<const immich::Profile>(*profile);
            }
            if (!resume) {
                remoteQuery = {};
                remoteAlbumName.clear();
            }
            start_remote_grid(resume ? lastRemoteGrid : albums ? RemoteView::albums : RemoteView::photos);
        } catch (const Error& failure) {
            MessageBoxW(hwnd, failure.message, L"Immich", MB_ICONERROR);
            login_remote();
        }
    }

    void start_remote_grid(RemoteView mode) {
        if (remoteView == RemoteView::none) remember_local_tab();
        leave_remote();
        remoteView = lastRemoteGrid = mode;
        remoteDate.clear();
        folder.open_remote(remoteProfile);
        ui::set_tool_button_active(remoteFilter, filtered());
        const bool albums = mode == RemoteView::albums;
        update_source_layout();
        if (!albums) {
            remoteNext = 1;
            load_remote_page();
            return;
        }
        remoteLoading = true;
        remoteBrowse.submit([this, profile = remoteProfile](const immich::Cancel& cancel) {
            auto items = immich::Client(*profile).albums(cancel);
            return [this, items = std::move(items)]() mutable {
                remoteLoading = false;
                remoteAlbums = std::move(items);
                std::vector<FolderView::RemoteTile> tiles;
                tiles.reserve(remoteAlbums.size());
                for (const auto& album : remoteAlbums)
                    tiles.push_back({album.name, album.cover, {}, std::to_wstring(album.count) + L"개 항목"});
                folder.append_remote(std::move(tiles));
                InvalidateRect(hwnd, nullptr, FALSE);
            };
        }, [this](const wchar_t* message) { remote_list_error(message); });
    }

    void remote_list_error(const wchar_t* message) {
        remoteLoading = false;
        remoteFailed = true;
        remoteAdvance = false;
        folder.remote_status(message);
        if (folder.active()) {
            const auto header = gallery_header();
            InvalidateRect(hwnd, &header, FALSE);
        }
        update_buttons();
        if (folder.count() || remoteView == RemoteView::photo) show_toast(L"Immich", message);
    }

    void load_remote_page() {
        if (remoteLoading || remoteFailed || !remoteNext || (remoteView != RemoteView::photos && remoteView != RemoteView::photo)) return;
        remoteLoading = true;
        if (folder.active()) {
            const auto header = gallery_header();
            InvalidateRect(hwnd, &header, FALSE);
        }
        remoteBrowse.submit([this, profile = remoteProfile, query = remoteQuery, number = remoteNext,
                             cursor = remoteCursor](const immich::Cancel& cancel) mutable {
            immich::Client client(*profile);
            immich::Page result;
            if (query.personId.empty() && !query.person.empty()) {
                if (auto id = client.find_person(query.person, cancel)) query.personId = std::move(*id);
            }
            if (query.person.empty() || !query.personId.empty()) result = client.photos(query, number, cancel, cursor);
            return [this, result = std::move(result), person = std::move(query.personId)]() mutable {
                remoteLoading = false;
                remoteNext = result.next;
                remoteCursor = std::move(result.cursor);
                remoteQuery.personId = std::move(person);
                std::vector<FolderView::RemoteTile> tiles;
                for (auto& asset : result.items) {
                    if (!remoteIds.insert(asset.id).second) continue;
                    std::wstring date = asset.date.substr(0, 10);
                    std::wstring heading;
                    if (date != remoteDate && remoteQuery.smart.empty()) heading = date;
                    remoteDate = std::move(date);
                    tiles.push_back({asset.name, asset.id, std::move(heading), {}, asset.favorite});
                    remotePhotos.push_back(std::move(asset));
                }
                folder.append_remote(std::move(tiles));
                if (remoteView == RemoteView::photo) {
                    count = remotePhotos.size();
                    if (remoteAdvance && page + 1 < count) {
                        remoteAdvance = false;
                        request(page + 1, 1);
                    } else if (remoteAdvance && remoteNext) load_remote_page();
                    else remoteAdvance = false;
                    update_buttons();
                } else if (folder.near_end()) load_remote_page();
                InvalidateRect(hwnd, nullptr, FALSE);
            };
        }, [this](const wchar_t* message) { remote_list_error(message); });
    }

    void back_to_remote() {
        if (remoteView != RemoteView::photo) return;
        if (remoteDirect) {
            select_remote_view(false);
            return;
        }
        clear_remote_image();
        remoteView = RemoteView::photos;
        remoteAdvance = false;
        folder.resume_remote(page);
        update_source_layout();
        if (folder.near_end()) load_remote_page();
    }

    void submit_remote_photo(bool original) {
        decodeBounds = original ? SIZE{8192, 8192} : bounds();
        pending = true;
        loader.submit(Request{.document = document, .serial = ++serial, .bounds = decodeBounds, .page = page,
                              .preview = !original, .remote = remoteProfile, .asset = remotePhotos[page],
                              .remoteCount = remotePhotos.size()});
    }

    void display_remote_photo() {
        clear_remote_image();
        folder.hide();
        remoteView = RemoteView::photo;
        count = remotePhotos.size();
        source = L"Immich";
        filename = remotePhotos[page].name;
        shownPage = page;
        update_source_layout();
        submit_remote_photo(false);
        if (page + 3 >= count) load_remote_page();
    }

    void request_original(OriginalAction action = OriginalAction::none) {
        if (page >= remotePhotos.size()) return;
        if (action != OriginalAction::none) {
            afterOriginal = action;
            show_toast(L"Immich 원본", L"원본을 불러오는 중…");
        }
        if (pending) return;
        originalRejected = false;
        submit_remote_photo(true);
    }

    void receive_remote_photo() {
        for (auto& result : loader.take()) {
            if (result.serial != serial || result.document != document || result.page != page) continue;
            pending = false;
            if (result.image) {
                error = nullptr;
                auto prior = std::move(image);
                image = std::move(result.image);
                remoteOriginal = std::move(result.originalFile);
                if (prior && result.original) view.replace_preview(bounds(), *prior, *image, remoteActualRequested);
                else view.limit(bounds(), *image);
                if (remoteOriginal) {
                    const auto action = std::exchange(afterOriginal, OriginalAction::none);
                    if (action == OriginalAction::save) choose_save();
                    if (action == OriginalAction::crop) begin_capture();
                    if (action == OriginalAction::copy) copy_current(true);
                } else if (afterOriginal != OriginalAction::none || remoteActualRequested) request_original();
                else SetTimer(hwnd, resizeTimer, 120, nullptr);
            } else if (result.original) {
                originalRejected = true;
                const bool requested = afterOriginal != OriginalAction::none || remoteActualRequested;
                afterOriginal = OriginalAction::none;
                if (image) {
                    if (requested) show_toast(L"Immich 원본", result.error ? result.error : L"원본을 표시할 수 없습니다.");
                }
                else error = result.error;
            } else {
                error = result.error;
                request_original();
            }
            update_buttons();
            refresh_picture();
        }
    }

    void run_remote_action(immich::Worker::Job task) {
        if (remoteActionBusy) return;
        remoteAction.submit(std::move(task), [this](const wchar_t* message) {
            remoteActionBusy = false;
            MessageBoxW(hwnd, message, L"Immich", MB_ICONERROR);
        });
        remoteActionBusy = true;
        show_toast(L"Immich", L"서버와 통신 중…");
    }

    void configure_remote() {
        if (remoteActionBusy) return;
        immich::Profile profile;
        try {
            if (auto prior = immich::load_profile()) {
                profile.url = std::move(prior->url);
                if (!prior->session) profile.key = std::move(prior->key);
            }
        } catch (const Error&) {
            // The dialog also replaces profiles that Windows can no longer decrypt.
        }
        if (!immich::edit_profile(hwnd, system_theme(), profile)) return;
        run_remote_action([this, profile = std::move(profile)](const immich::Cancel& cancel) {
            immich::Client(profile).check(cancel);
            if (!cancel()) immich::store_profile(profile);
            return [this, profile] {
                remoteActionBusy = false;
                remoteProfile = std::make_shared<const immich::Profile>(profile);
                select_remote_view(false);
                show_toast(L"Immich", L"연결 및 설정 저장 완료");
            };
        });
    }

    void logout_remote() {
        if (remoteActionBusy || !remoteProfile || !remoteProfile->session) return;
        run_remote_action([this, profile = remoteProfile](const immich::Cancel& cancel) {
            immich::Client(*profile).logout(cancel);
            if (!cancel()) immich::forget_profile(*profile);
            return [this] {
                remoteActionBusy = false;
                remoteProfile.reset();
                if (remoteView != RemoteView::none) {
                    leave_remote();
                    update_source_layout();
                }
                show_toast(L"Immich", L"로그아웃했습니다.");
            };
        });
    }

    void filter_remote() {
        if (remoteView != RemoteView::photos || !immich::edit_query(hwnd, system_theme(), remoteQuery)) return;
        start_remote_grid(RemoteView::photos);
    }

    void refresh_remote() {
        if (remoteView == RemoteView::photo) {
            remoteFailed = false;
            display_remote_photo();
        } else if (remoteView != RemoteView::none) start_remote_grid(remoteView);
    }

    void download_remote() {
        if (remoteActionBusy || page >= remotePhotos.size()) return;
        try {
            const auto asset = remotePhotos[page];
            const auto path = immich::pick_original_destination(hwnd, immich::suggested_name(asset.name));
            if (path.empty()) return;
            run_remote_action([this, profile = remoteProfile, id = asset.id, path](const immich::Cancel& cancel) {
                immich::Client(*profile).download(id, path, true, cancel);
                return [this] {
                    remoteActionBusy = false;
                    show_toast(L"Immich", L"원본 다운로드 완료");
                };
            });
        } catch (const Error& failure) { MessageBoxW(hwnd, failure.message, L"Immich", MB_ICONERROR); }
    }

    void favorite_remote() {
        if (remoteActionBusy || page >= remotePhotos.size()) return;
        const auto asset = remotePhotos[page];
        run_remote_action([this, profile = remoteProfile, asset](const immich::Cancel& cancel) {
            immich::Client(*profile).favorite(asset.id, !asset.favorite, cancel);
            return [this, profile, asset] {
                remoteActionBusy = false;
                if (remoteProfile == profile) {
                    const auto there = std::find_if(remotePhotos.begin(), remotePhotos.end(),
                        [&](const immich::Asset& existing) { return existing.id == asset.id; });
                    if (there != remotePhotos.end()) {
                        there->favorite = !asset.favorite;
                        folder.mark_remote_favorite(static_cast<size_t>(there - remotePhotos.begin()), there->favorite);
                    }
                }
                show_toast(L"Immich", asset.favorite ? L"즐겨찾기 해제" : L"즐겨찾기에 추가됨");
            };
        });
    }

    void add_remote_to_album() {
        if (remoteActionBusy || page >= remotePhotos.size()) return;
        run_remote_action([this, profile = remoteProfile, id = remotePhotos[page].id](const immich::Cancel& cancel) {
            auto albums = immich::Client(*profile).albums(cancel);
            return [this, profile, id, albums = std::move(albums)] {
                remoteActionBusy = false;
                if (albums.empty()) { show_toast(L"Immich", L"사용 가능한 앨범이 없습니다."); return; }
                const auto index = immich::choose_album(hwnd, system_theme(), albums);
                if (!index) return;
                run_remote_action([this, profile, id, album = albums[*index].id](const immich::Cancel& cancel) {
                    immich::Client(*profile).add_to_album(id, album, cancel);
                    return [this] {
                        remoteActionBusy = false;
                        show_toast(L"Immich", L"앨범에 추가됨");
                    };
                });
            };
        });
    }

    void upload_remote() {
        if (remoteActionBusy) return;
        try {
            const auto path = pick_file(hwnd);
            if (path.empty()) return;
            run_remote_action([this, profile = remoteProfile, path](const immich::Cancel& cancel) {
                (void)immich::Client(*profile).upload(path, cancel);
                return [this, profile] {
                    remoteActionBusy = false;
                    if (remoteProfile == profile && remoteView == RemoteView::photos) refresh_remote();
                    show_toast(L"Immich", L"사진 업로드 완료");
                };
            });
        } catch (const Error& failure) { MessageBoxW(hwnd, failure.message, L"Immich", MB_ICONERROR); }
    }

    ImageSaveSource save_source() const {
        if (remoteOriginal) return {remoteOriginal->path()};
        if (gallery) return {documentPath,filename,entryIndex,{.gallery=gallery}};
        return {archive ? documentPath : documentPath.parent_path() / filename,
                archive ? filename : std::wstring{}, entryIndex};
    }
    void start_save(ImageSaveSource input, ui::SaveSelection selected, ui::SaveDialogConfig dialog) {
        saveThread = std::thread([window = hwnd, input = std::move(input), dialog, selected = std::move(selected),
                                  keepOriginal = remoteOriginal] {
            const wchar_t* failure = nullptr;
            bool remembered = true;
            try {
                save_image(input, selected);
                if (!input.crop) remembered = ui::remember_save_file(dialog, selected);
            } catch (const Error& error) {
                failure = error.message;
            } catch (...) {
                failure = L"이미지를 저장할 수 없습니다.";
            }
            PostMessageW(window, imageSavedMessage, remembered, reinterpret_cast<LPARAM>(failure));
        });
        update_buttons();
    }
    void choose_save() {
        if (!image || saveThread.joinable() || capture.active()) return;
        if (remoteView == RemoteView::photo && !remoteOriginal) {
            request_original(OriginalAction::save);
            return;
        }
        try {
            auto input = save_source();
            const auto stem = (remoteOriginal ? immich::suggested_name(filename) : fs::path(filename)).stem();
            ui::SaveSelection selected;
            auto dialog = image_save_dialog();
            dialog.originalSize = {static_cast<LONG>(image->sourceWidth), static_cast<LONG>(image->sourceHeight)};
            dialog.acceleratedResize = true;
            const auto hr = ui::choose_save_file(hwnd, dialog, documentPath.parent_path(),
                                                 stem.c_str(), selected);
            if (hr == S_FALSE) return;
            if (FAILED(hr)) throw Error{L"파일 저장 창을 열 수 없습니다."};
            start_save(std::move(input), std::move(selected), dialog);
        } catch (const Error& error) {
            ui::show_save_error(hwnd, error.message);
        } catch (...) {
            ui::show_save_error(hwnd, L"이미지 저장을 시작할 수 없습니다.");
        }
    }
    void recycle_image() {
        if ((feed && pending) || !image || archive || remoteView == RemoteView::photo || shownPage != page || capture.active() || saveThread.joinable()) return;
        const auto selected = documentPath.parent_path() / filename;
        if (!ui::confirm_recycle(hwnd, filename.c_str())) return;
        if (!recycle_file(selected)) {
            MessageBoxW(hwnd, L"이미지를 휴지통으로 이동할 수 없습니다.", L"FW3 ImageView", MB_OK | MB_ICONERROR);
            return;
        }
        folder.folder_changed(selected.parent_path());
        if (!nextAfterRecycle.empty()) {
            auto nextPath = selected.parent_path() / nextAfterRecycle;
            const auto attributes = GetFileAttributesW(long_path(nextPath).c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
                open(Target{std::move(nextPath), {}});
                return;
            }
        }
        end_pan();
        ++document;
        ++serial;
        source.clear();
        filename.clear();
        nextAfterRecycle.clear();
        documentPath.clear();
        count = page = shownPage = 0;
        wheel = 0;
        pending = catalog = false;
        error = nullptr;
        frame.release();
        image.reset();
        neural.cancel();
        gpu.release();
        if (gpuCanvas) ShowWindow(gpuCanvas, SW_HIDE);
        gpuVisible = false;
        view.reset_image();
        update_title();
        update_buttons();
        update_visibility();
        layout();
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    ui::CapturePlane capture_plane() const {
        const auto area = bounds();
        const auto size = capture_extent({static_cast<LONG>(image->sourceWidth), static_cast<LONG>(image->sourceHeight)},
                                         view.halfDegrees);
        const auto scale = view.scale(area, *image);
        return {viewport(), size, (area.cx - size.cx * scale) / 2 + view.panX,
                (area.cy - size.cy * scale) / 2 + view.panY, scale, captureGridTenths};
    }
    void update_capture() {
        if (!capture.active()) return;
        if (!image || !capture.update(core, capture_plane())) end_capture();
    }
    void begin_capture() {
        if (!image || shownPage != page || capture.active() || saveThread.joinable()) return;
        if (remoteView == RemoteView::photo && !remoteOriginal) {
            request_original(OriginalAction::crop);
            return;
        }
        end_pan();
        if (toast) ShowWindow(toast, SW_HIDE);
        if (imageInfo) ShowWindow(imageInfo, SW_HIDE);
        if (shortcutHelp) ShowWindow(shortcutHelp, SW_HIDE);
        SetFocus(hwnd);
        captureInitialView = view;
        if (capture.begin(hwnd) && capture.update(core, capture_plane())) return;
        capture.end();
        ui::show_save_error(hwnd, L"캡처 화면을 표시할 수 없습니다.");
    }
    void end_capture() {
        end_pan();
        capture.end();
        view = captureInitialView;
        layout_shortcut_help();
        repaint_view();
    }
    void capture_options() {
        try {
            const auto config = capture_profile();
            auto initial = ui::read_save_profile(image_save_dialog()).path;
            if (initial.empty()) initial = pictures_folder();
            ui::SaveSelection chosen;
            const auto hr = ui::choose_save_file(hwnd, config, initial, L"FW3 Capture", chosen);
            if (hr == S_FALSE) return;
            if (FAILED(hr) || !ui::remember_save_file(config, chosen))
                throw Error{L"캡처 저장 설정을 기록할 수 없습니다."};
        } catch (...) {
            ui::show_save_error(hwnd, L"캡처 저장 설정을 기록할 수 없습니다.");
        }
    }
    void capture_grid_options() {
        auto tenths = captureGridTenths;
        const auto status = ui::choose_capture_grid(hwnd, system_theme(), tenths);
        if (status == S_FALSE) return;
        if (FAILED(status) || !save_view_setting(captureGridValue, tenths, captureKey)) {
            ui::show_save_error(hwnd, L"캡처 픽셀 격자 설정을 기록할 수 없습니다.");
            return;
        }
        captureGridTenths = tenths;
    }
    void finish_capture() {
        if (!capture.active() || !image || saveThread.joinable()) return;
        const auto rect = capture.selection();
        if (IsRectEmpty(&rect)) return;
        try {
            const auto config = capture_profile();
            auto chosen = ui::read_save_profile(config);
            if (chosen.path.empty()) chosen = ui::read_save_profile(image_save_dialog());
            if (chosen.path.empty()) chosen.path = pictures_folder();
            if (chosen.path.empty()) chosen.path = documentPath.parent_path();
            const auto folderAttributes = GetFileAttributesW(long_path(chosen.path).c_str());
            const auto format = std::find_if(config.formats.begin(), config.formats.end(),
                [&chosen](const auto& item) { return chosen.format == item.id; });
            if (format == config.formats.end() || folderAttributes == INVALID_FILE_ATTRIBUTES ||
                !(folderAttributes & FILE_ATTRIBUTE_DIRECTORY))
                throw Error{L"캡처 저장 폴더가 없습니다. 옵션에서 저장 폴더를 다시 지정하세요."};

            SYSTEMTIME now{};
            GetLocalTime(&now);
            GUID unique{};
            if (FAILED(CoCreateGuid(&unique))) throw Error{L"캡처 파일 이름을 만들 수 없습니다."};
            wchar_t name[96]{};
            swprintf_s(name, L"FW3 Capture %04u%02u%02u-%02u%02u%02u-%08lx.%ls",
                unsigned(now.wYear), unsigned(now.wMonth), unsigned(now.wDay), unsigned(now.wHour),
                unsigned(now.wMinute), unsigned(now.wSecond), unique.Data1, format->extension);
            chosen.path /= name;
            auto input = save_source();
            input.crop = CaptureCrop{rect, view.halfDegrees, view.flipX, view.flipY};
            start_save(std::move(input), std::move(chosen), config);
            captureSaving = true;
            capture.busy(true);
            update_capture();
        } catch (const Error& error) {
            ui::show_save_error(hwnd, error.message);
        } catch (...) {
            ui::show_save_error(hwnd, L"캡처를 저장할 수 없습니다.");
        }
    }
    void paint_gdi(HDC dc, RECT area, DrawRegion region, COLORREF background) {
        if (!bitmapDc) bitmapDc = CreateCompatibleDC(dc);
        if (!bitmapDc || !region.visible()) {
            ui::fill(dc, area, core.colors().canvas);
            return;
        }
        const int x = static_cast<int>(std::lround(region.left)), y = static_cast<int>(std::lround(region.top));
        const int w = std::max(1, static_cast<int>(std::lround(region.right)) - x);
        const int h = std::max(1, static_cast<int>(std::lround(region.bottom)) - y);
        const int sx = std::clamp(static_cast<int>(std::floor(region.sourceLeft)), 0, image->width - 1);
        const int sy = std::clamp(static_cast<int>(std::floor(region.sourceTop)), 0, image->height - 1);
        const int sw = std::clamp(static_cast<int>(std::ceil(region.sourceRight)) - sx, 1, image->width - sx);
        const int sh = std::clamp(static_cast<int>(std::ceil(region.sourceBottom)) - sy, 1, image->height - sy);
        const auto canvas = core.colors().canvas;
        ui::fill(dc, {0, 0, area.right, y}, canvas);
        ui::fill(dc, {0, y + h, area.right, area.bottom}, canvas);
        ui::fill(dc, {0, y, x, y + h}, canvas);
        ui::fill(dc, {x + w, y, area.right, y + h}, canvas);
        if (image->alpha) ui::fill(dc, {x, y, x + w, y + h}, background);
        const auto old = SelectObject(bitmapDc, image->bitmap);
        if (image->alpha) {
            constexpr BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            AlphaBlend(dc, x, y, w, h, bitmapDc, sx, sy, sw, sh, blend);
        } else if (w == sw && h == sh) {
            BitBlt(dc, x, y, w, h, bitmapDc, sx, sy, SRCCOPY);
        } else {
            SetStretchBltMode(dc, navigationUntil || image->preview || view.filter == Filter::nearest ?
                                  COLORONCOLOR : HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchBlt(dc, x, y, w, h, bitmapDc, sx, sy, sw, sh, SRCCOPY);
        }
        SelectObject(bitmapDc, old);
    }
    void paint_scaled(HDC dc, RECT area, RECT dirty, DrawRegion region, COLORREF background) {
        RECT clip{};
        if (!IntersectRect(&clip, &area, &dirty)) return;
        const bool composite = image->alpha && feed;
        const bool scaled = region.right - region.left != region.sourceRight - region.sourceLeft ||
                            region.bottom - region.top != region.sourceBottom - region.sourceTop;
        if ((!composite && (navigationUntil || image->preview || (!scaled && !image->alpha))) ||
            uint64_t(area.right) * area.bottom > 8ull * 1024 * 1024) {
            frame.release();
            paint_gdi(dc, area, region, background);
            return;
        }
        const int quality = navigationUntil || image->preview || view.filter == Filter::nearest ? COLORONCOLOR : HALFTONE;
        const bool sameSize = frame.size.cx == area.right && frame.size.cy == area.bottom;
        const bool same = sameSize && frame.region == region && frame.background == background &&
                          frame.canvas == core.colors().canvas && frame.quality == quality && frame.source.lock() == image;
        if (!sameSize || (!same && !composite && frame.surface)) frame.release();
        frame.source = image;
        frame.region = region;
        frame.size = {area.right, area.bottom};
        frame.quality = quality;
        frame.background = background;
        frame.canvas = core.colors().canvas;
        if (!same && !composite) {
            paint_gdi(dc, area, region, background);
            return;
        }
        if (!frame.surface) {
            frame.dc = CreateCompatibleDC(dc);
            if (frame.dc) frame.surface = CreateCompatibleBitmap(dc, area.right, area.bottom);
            if (!frame.surface || !SelectObject(frame.dc, frame.surface)) {
                frame.release();
                paint_gdi(dc, area, region, background);
                return;
            }
            paint_gdi(frame.dc, area, region, background);
        } else if (!same) paint_gdi(frame.dc, area, region, background);
        if (!BitBlt(dc, clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top,
                    frame.dc, clip.left, clip.top, SRCCOPY)) {
            frame.release();
            paint_gdi(dc, area, region, background);
        }
    }
    void paint_transformed_cpu(HDC dc, RECT area, DrawRegion region, ViewTransform transform, COLORREF background) {
        using namespace Gdiplus;
        ui::fill(dc, area, core.colors().canvas);
        if (!region.visible()) return;
        if (!gdiplus) {
            const GdiplusStartupInput options;
            if (GdiplusStartup(&gdiplus, &options, nullptr) != Ok) return;
        }
        DIBSECTION dib{};
        if (GetObjectW(image->bitmap, sizeof(dib), &dib) != sizeof(dib) || !dib.dsBm.bmBits) return;
        Bitmap pixels(image->width, image->height, dib.dsBm.bmWidthBytes,
                      image->alpha ? PixelFormat32bppPARGB : PixelFormat32bppRGB,
                      static_cast<BYTE*>(dib.dsBm.bmBits));
        Graphics graphics(dc);
        graphics.SetInterpolationMode(view.filter == Filter::nearest ? InterpolationModeNearestNeighbor :
            view.filter == Filter::linear ? InterpolationModeBilinear : InterpolationModeHighQualityBicubic);
        graphics.SetPixelOffsetMode(PixelOffsetModeHalf);
        const Matrix matrix(float(transform.m11), float(transform.m12), float(transform.m21),
                            float(transform.m22), float(transform.x), float(transform.y));
        graphics.SetTransform(&matrix);
        const RectF dest(float(region.left), float(region.top), float(region.right - region.left),
                         float(region.bottom - region.top));
        if (background != core.colors().canvas) {
            SolidBrush matte(Color(GetRValue(background), GetGValue(background), GetBValue(background)));
            graphics.FillRectangle(&matte, dest);
        }
        graphics.DrawImage(&pixels, dest, float(region.sourceLeft), float(region.sourceTop),
                           float(region.sourceRight - region.sourceLeft), float(region.sourceBottom - region.sourceTop),
                           UnitPixel);
    }
    void refresh_picture(bool redrawFooter = true) {
        if (redrawFooter) update_image_info();
        // A fullscreen swap chain can occupy the entire client area. WS_CLIPCHILDREN
        // then leaves no parent WM_PAINT region, even when a new frame is ready.
        if (gpuVisible && image && !IsIconic(hwnd)) {
            const auto area = viewport();
            const SIZE size{area.right, area.bottom};
            if (size.cx && size.cy) {
                const auto transform = view.transform(size);
                if (!paint_gpu(area, view.region(size, *image, transform), transform, picture_background()))
                    show_gpu(false);
                else {
                    RECT footer{};
                    GetClientRect(hwnd, &footer);
                    footer.top = canvas_output().bottom;
                    if (redrawFooter && footer.bottom > footer.top) InvalidateRect(hwnd, &footer, FALSE);
                    update_capture();
                    return;
                }
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void paint() {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        const auto& palette = core.colors();
        const auto area = viewport();
        const auto toolbar = toolbar_area();
        RECT client{};
        GetClientRect(hwnd, &client);
        const LONG barTop=client.bottom-progress_height();
        if(generation>=0 && paint.rcPaint.bottom>barTop)paint_status(dc,paint.rcPaint);
        if(paint.rcPaint.top>=barTop){EndPaint(hwnd,&paint);return;}
        if (!generationPreview.pixels.empty()&&!folder.active()&&area.right>0&&area.bottom>0){
            show_gpu(false);
            generationPreview.draw(dc,area,palette.canvas);
        } else if (folder.active()) {
            if (remoteView != RemoteView::none) paint_gallery_header(dc, paint.rcPaint);
            folder.paint(dc, paint.rcPaint);
        } else if (image && area.right && area.bottom && paint.rcPaint.top < toolbar.top) {
            const SIZE size{area.right, area.bottom};
            const auto transform = view.transform(size);
            const auto region = view.region(size, *image, transform);
            const auto background = picture_background();
            if (!paint_gpu(area, region, transform, background)) {
                show_gpu(false);
                if (transform.active()) paint_transformed_cpu(dc, area, region, transform, background);
                else paint_scaled(dc, area, paint.rcPaint, region, background);
            }
        } else if (image) {
            // Only the toolbar or progress indicator needs repainting.
        } else if (source.empty() && generation>=0) {
            show_gpu(false);ui::fill(dc,area,palette.canvas);
            core.text(dc,area,L"이미지 생성 중…",ui::Type::body,palette.muted,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        } else if (source.empty()) {
            show_gpu(false);
            ui::fill(dc, area, palette.canvas);
            const auto panel = start_panel(area);
            ui::fill(dc, panel, palette.surface);
            ui::frame(dc, panel, palette.line, core.px(1));
            const int inset = core.px(ui::space::sm);
            const UINT center = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
            core.text(dc, {panel.left + inset, panel.top + core.px(76), panel.right - inset, panel.top + core.px(101)},
                      L"이미지, 압축 파일 또는 폴더를 끌어 놓으세요.", ui::Type::body, palette.text, center);
            core.text(dc, {panel.left + inset, panel.top + core.px(103), panel.right - inset, panel.top + core.px(126)},
                      L"Immich 사진은 아래 Immich 버튼에서 여세요.", ui::Type::caption, palette.muted, center);
        } else {
            show_gpu(false);
            ui::fill(dc, area, palette.canvas);
            const wchar_t* message = error ? error : pending ? L"이미지 읽는 중…" : L"";
            RECT text = area;
            text.left += core.px(ui::space::lg);
            text.right -= core.px(ui::space::lg);
            core.text(dc, text, message, ui::Type::body, error ? palette.error : palette.muted,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        if (!IsRectEmpty(&toolbar) && paint.rcPaint.bottom > toolbar.top && paint.rcPaint.top < toolbar.bottom) {
            ui::paint_toolbar(dc, toolbar, core, {}, true);
            toolbarLayout.paint(dc);
            if (folder.active() && remoteView == RemoteView::none) {
                wchar_t summary[64]{};
                swprintf_s(summary, L"%zu개", folder.count());
                auto name = folder.path().filename().wstring();
                if (name.empty()) name = folder.path().native();
                core.text(dc, toolbarLayout.item(0, 0), name.c_str(), ui::Type::body, palette.text);
                core.text(dc, toolbarLayout.item(0, 1), summary, ui::Type::caption, palette.muted);
            } else if (count) {
                wchar_t index[64]{};
                swprintf_s(index, L"%zu / %zu", shownPage + 1, count);
                core.text(dc, toolbarLayout.item(0, 1), index, ui::Type::caption,
                          palette.muted, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            }
            if (!folder.active()) core.text(dc, toolbarLayout.item(0, 0), filename.c_str(), ui::Type::body, palette.text);
        }
        EndPaint(hwnd, &paint);
        update_image_info();
        update_capture();
    }

public:
    void toggle_shortcut_help() {
        if (capture.active()) return;
        if (!shortcutHelp) {
            shortcutHelp = CreateWindowW(L"STATIC", shortcutText, WS_CHILD | WS_CLIPSIBLINGS | SS_OWNERDRAW,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(INT_PTR(shortcutHelpId)), GetModuleHandleW(nullptr), nullptr);
            if (!shortcutHelp) return;
        }
        shortcutHelpEnabled = !shortcutHelpEnabled;
        layout_shortcut_help();
    }
    bool image_info_tab(bool repeat) {
        if (GetFocus() != hwnd || !can_show_image_info()) return false;
        if (repeat) return true;
        if (!imageInfo) {
            imageInfo = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_CLIPSIBLINGS | SS_OWNERDRAW,
                0, 0, 0, 0, hwnd, reinterpret_cast<HMENU>(INT_PTR(imageInfoId)), GetModuleHandleW(nullptr), nullptr);
            if (!imageInfo) return true;
        }
        imageInfoEnabled = !imageInfoEnabled;
        update_image_info();
        return true;
    }
    std::shared_ptr<FollowState> feed;
    bool studio_key(WPARAM key,bool repeat){
        if(!feed||key>127||!key||!wcschr(L"SFRUI",wchar_t(key)))return false;
        HWND owner{};
        {std::lock_guard guard(feed->mutex);owner=feed->launcher;}
        wchar_t cls[64]{};
        if(!owner||!GetClassNameW(owner,cls,64)||wcscmp(cls,L"FW3WSL2Window"))return false;
        if(repeat)return true;
        if(pending||folder.active()||archive||!image||shownPage!=page||!filename.starts_with(L"FW3_")){
            show_toast(L"이미지 생성",L"저장된 결과를 선택하세요.");return true;
        }
        DWORD pid{};GetWindowThreadProcessId(owner,&pid);
        if(key=='S'&&pid)AllowSetForegroundWindow(pid);
        auto cmd=std::wstring(1,wchar_t(key))+L"|"+filename;
        COPYDATASTRUCT data{0x46573341,DWORD(cmd.size()*sizeof(wchar_t)),cmd.data()};
        DWORD_PTR ok{};
        if(!SendMessageTimeoutW(owner,WM_COPYDATA,WPARAM(hwnd),LPARAM(&data),SMTO_ABORTIFHUNG,500,&ok)||!ok)
            show_toast(L"이미지 생성",L"런처 연결을 확인하세요.");
        return true;
    }
    void set_progress(int value,GenerationStatus status={}){
        // FW3 also sends the legacy percentage before each detailed status.
        // Keep the active caption across that message, including split pipe reads.
        if(value>=0 && status.stage.empty() && !details.stage.empty()){
            if(value==generation)return;
            status=details;
            status.percent=value;
        }
        if(value==generation && status.stage.empty() && details.stage.empty())return;
        bool ticking=!details.stage.empty()&&generation<100;
        const auto priorStatus=std::move(details);
        const int oldValue=generation;
        details=std::move(status);
        bool animate=!details.stage.empty()&&value<100;
        if(animate&&!ticking)SetTimer(hwnd,generationTimer,100,nullptr);
        if(!animate&&ticking)KillTimer(hwnd,generationTimer);
        bool relayout=(generation<0)!=(value<0);
        generation=value;
        if((value<0||value==100||value==0)&&!generationPreview.pixels.empty()){
            generationPreview={};InvalidateRect(hwnd,nullptr,FALSE);
        }
        refresh_clock();
        if(relayout){layout();update_visibility();repaint_view();return;}
        const auto r=status_layout();
        if(priorStatus.stage.empty()!=details.stage.empty()){InvalidateRect(hwnd,&r.strip,FALSE);return;}
        if(value!=oldValue){
            InvalidateRect(hwnd,&r.percent,FALSE);
            RECT delta=r.track;
            delta.left=filled(r.track,std::min(oldValue,value));
            delta.right=filled(r.track,std::max(oldValue,value));
            if(!IsRectEmpty(&delta))InvalidateRect(hwnd,&delta,FALSE);
        }
        if(priorStatus.stage!=details.stage){
            const bool stepOnly=sampling(priorStatus.stage)&&sampling(details.stage)&&
                priorStatus.stage.substr(priorStatus.stage.find(L" / "))==details.stage.substr(details.stage.find(L" / "));
            InvalidateRect(hwnd,stepOnly?&r.step:&r.stage,FALSE);
        }
    }
    void copy_current(bool originalReady = false) {
        if (copyThread.joinable()) {
            show_toast(L"이미지 복사", L"복사 준비 중…");
            return;
        }
        if (!originalReady) copySequence = GetClipboardSequenceNumber();
        if (remoteView == RemoteView::photo && image && !remoteOriginal) {
            request_original(OriginalAction::copy);
            return;
        }
        if (!image || folder.active() || image->preview || pending) {
            show_toast(L"이미지 복사", L"이미지를 먼저 불러오세요.");
            return;
        }
        if (originalReady && copySequence != GetClipboardSequenceNumber()) {
            show_toast(L"이미지 복사", L"다른 복사 작업을 유지했습니다.");
            return;
        }
        try {
            preparedCopy = std::make_unique<copy_pixels::Prepared>();
            copyThread = std::thread([this, hold = image] {
                const auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                copyPrepared = copy_pixels::prepare(*preparedCopy, *hold, stopCopy);
                if (SUCCEEDED(hr)) CoUninitialize();
                if (!stopCopy) PostMessageW(hwnd, copyReadyMessage, 0, 0);
            });
        } catch (...) {
            preparedCopy.reset();
            show_toast(L"이미지 복사", L"복사를 시작할 수 없습니다.");
        }
    }
    explicit Window(HWND window) : hwnd(window), loader(window), folder(window, core), neural(window),
        remoteBrowse(window, immichBrowseMessage), remoteAction(window, immichActionMessage) {}
    ~Window() {
        stopCopy = true;
        if (copyThread.joinable()) copyThread.join();
        stop_archive();
        if (saveThread.joinable()) saveThread.join();
        if (bitmapDc) DeleteDC(bitmapDc);
        if (gdiplus) Gdiplus::GdiplusShutdown(gdiplus);
    }
    int prepare_startup(int show) {
        DWORD color{}, bytes = sizeof(color);
        if (!fw3::data::read(L"FW3 ImageView", L"TransparencyColor", &customColor, bytes) ||
            bytes != sizeof(customColor) || customColor > 0xffffffu) customColor = CLR_INVALID;
        bytes = sizeof(color);
        if (fw3::data::read(L"FW3 ImageView", L"TransparencyBackground", &color, bytes) &&
            bytes == sizeof(color) && (color < customBackground ||
            (color == customBackground && customColor != CLR_INVALID))) alphaBackground = color;
        const auto legacy = read_view_setting(captureKey, L"GridPercent", 5, 100);
        captureGridTenths = read_view_setting(captureKey, captureGridValue, legacy * 10, 1000);
        view.filter = static_cast<Filter>(read_view_setting(viewKey, filterValue, static_cast<DWORD>(view.filter),
                                                            static_cast<DWORD>(std::size(filterNames) - 1)));
        folder.set_size(static_cast<int>(read_view_setting(viewKey, L"FolderTileSize", 2, 4)));
        const bool startFullscreen = read_view_setting(viewKey, fullscreenValue, 0, 1) != 0;
        if (startFullscreen) {
            show = ui::prepare_window(hwnd, viewKey, show);
            toggle_fullscreen(false);
            if (fullscreen && show == SW_SHOWMAXIMIZED) windowedPlacement.showCmd = SW_SHOWMAXIMIZED;
        }
        return fullscreen ? SW_SHOW : show;
    }
    void submit_file(fs::path path, Selection selection, SIZE size) {
        ++document;
        ++serial;
        documentPath = path;
        source = path.filename().wstring();
        if (source.empty()) source = path.native();
        filename = source;
        decodeBounds = size;
        pending = true;
        loader.submit(Request{document, serial, decodeBounds, 0, 0, std::move(path), job, std::move(selection)});
    }

    void open(Target target, bool replaceFrame = false) {
        if (remoteView != RemoteView::none) leave_remote();
        end_pan();
        capture.end();
        auto path = fs::absolute(target.path).lexically_normal();
        if (target.folder) {
            open_folder(std::move(path));
            return;
        }
        const bool updateToolbar = source.empty() || folder.active();
        if (folder.active()) {
            folder.hide();
            SetWindowTextW(viewButton, L"이미지 보기");
        }
        stop_archive();
        nextAfterRecycle.clear();
        count = page = shownPage = 0;
        entryIndex = 0;
        lastNavigation = navigationUntil = 0;
        KillTimer(hwnd, navigationTimer);
        wheel = 0;
        catalog = false;
        neural.cancel();
        if (!replaceFrame || !image) {
            frame.release();
            image.reset();
            gpu.release_image();
        }
        view.reset_image();
        gallery = target.selection.gallery;
        archive = gallery || is_archive(path);
        error = nullptr;
        if (archive && !gallery) job = std::make_shared<ArchiveJob>();
        submit_file(std::move(path), std::move(target.selection), bounds());
        if (updateToolbar) {
            layout();
            update_visibility();
        }
        update_title();
        update_buttons();
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void open_remote_id(std::wstring id) {
        const auto profile = immich::active_profile();
        if (!profile) throw Error{L"ImageView 설정에서 Immich 서버와 API 키를 등록하세요."};
        remoteProfile = std::make_shared<const immich::Profile>(*profile);
        remoteDirect = true;
        remoteView = RemoteView::photo;
        source = L"Immich";
        pending = true;
        update_source_layout();
        remoteBrowse.submit([this, profile = remoteProfile, id = std::move(id)](const immich::Cancel& cancel) {
            auto asset = immich::Client(*profile).info(id, cancel);
            return [this, asset = std::move(asset)]() mutable {
                remotePhotos.push_back(std::move(asset));
                page = 0;
                display_remote_photo();
            };
        }, [this](const wchar_t* message) {
            pending = false;
            error = message;
            InvalidateRect(hwnd, nullptr, FALSE);
        });
    }

    void login_remote(std::wstring initialUrl = {}) {
        if (remoteActionBusy) return;
        auto credentials = std::make_shared<immich::Credentials>();
        credentials->url = std::move(initialUrl);
        if (credentials->url.empty()) {
            try {
                if (const auto prior = immich::load_profile()) credentials->url = prior->url;
            } catch (const Error&) {}
        }
        if (credentials->url.empty()) {
            try { credentials->url = immich::suggested_server(); }
            catch (...) {}
        }
        if (!immich::login_dialog(hwnd, system_theme(), *credentials)) return;
        run_remote_action([this, credentials = std::move(credentials)](const immich::Cancel& cancel) mutable {
            auto profile = immich::Client::login(*credentials, cancel);
            credentials.reset();
            if (!cancel()) immich::store_profile(profile);
            return [this, profile = std::move(profile)] {
                remoteActionBusy = false;
                remoteProfile = std::make_shared<const immich::Profile>(profile);
                select_remote_view(false);
                show_toast(L"Immich", L"로그인 완료");
            };
        });
    }

    LRESULT message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        // Move/resize and menu loops dispatch directly to the window procedure.
        // A missed wakeup here would leave latest populated and block every later frame.
        case activateFollowMessage:
            if(feed){
                if(IsIconic(hwnd))ShowWindow(hwnd,SW_RESTORE);
                SetForegroundWindow(hwnd);
            }
            return 0;
        case progressMessage:
            if(feed && !(wp==102 && generation==100))set_progress(wp > 100 ? -1 : int(wp));
            return 0;
        case statusMessage:
            if(feed){
                GenerationStatus status;
                {std::lock_guard guard(feed->mutex);std::swap(status,feed->status);}
                if(status.percent>=-1){
                    const int percent=status.percent;
                    set_progress(percent,std::move(status));
                }
            }
            return 0;
        case WM_COPYDATA:{
            auto data=reinterpret_cast<const COPYDATASTRUCT*>(lp);
            if(!feed||!data||!data->lpData||data->dwData!=0x46573342||data->cbData>2048)return FALSE;
            {std::lock_guard guard(feed->mutex);if(HWND(wp)!=feed->launcher)return FALSE;}
            std::wstring text(static_cast<const wchar_t*>(data->lpData),data->cbData/sizeof(wchar_t));
            auto cut=text.find(L'|');
            show_toast(text.substr(0,cut).c_str(),text.substr(cut+1).c_str());return TRUE;
        }
        case previewMessage:{
            if(!feed)return 0;
            {std::lock_guard guard(feed->mutex);generationPreview=std::move(feed->preview);feed->preview={};}
            show_gpu(false);InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        case followMessage: {
            generationPreview={};
            if (!feed) return 0;
            fs::path nextFile;
            { std::lock_guard guard(feed->mutex); nextFile.swap(feed->latest); }
            if (!nextFile.empty()) {
                if (IsIconic(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                open(Target{std::move(nextFile), {}, false}, true);
            }
            return 0;
        }
        case WM_CREATE: {
            view.mode = static_cast<FitMode>(read_view_setting(viewKey, modeValue, static_cast<DWORD>(view.mode),
                                                               static_cast<DWORD>(std::size(modeNames) - 1)));
            // Decode in parallel with control creation. Only plain local files
            // take this path. The loader posts results to the UI message loop.
            if (auto* initial = static_cast<Target*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams)) {
                auto path = fs::absolute(initial->path).lexically_normal();
                submit_file(std::move(path), std::move(initial->selection),
                            view.mode == FitMode::actual ? SIZE{8192, 8192} : bounds());
                if (view.mode == FitMode::actual) gpu.prepare(hwnd, qualityPaintMessage);
                *initial = {};
            }
            const auto buttonStyle = WS_CHILD | WS_TABSTOP;
            openButton = CreateWindowW(L"BUTTON", L"파일 열기", buttonStyle | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(openId)), nullptr, nullptr);
            openHome = CreateWindowW(L"BUTTON", L"파일 열기", buttonStyle | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(openId)), nullptr, nullptr);
            optionsButton = CreateWindowW(L"BUTTON", L"옵션", buttonStyle | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(optionsId)), nullptr, nullptr);
            saveButton = CreateWindowW(L"BUTTON", L"다른 이름으로 저장", buttonStyle | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(saveId)), nullptr, nullptr);
            previous = CreateWindowW(L"BUTTON", L"이전", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(prevId)), nullptr, nullptr);
            next = CreateWindowW(L"BUTTON", L"다음", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(nextId)), nullptr, nullptr);
            viewButton = CreateWindowW(L"BUTTON", L"이미지 보기", buttonStyle | WS_VISIBLE, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(viewId)), nullptr, nullptr);
            smaller = CreateWindowW(L"BUTTON", L"작게", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(smallerId)), nullptr, nullptr);
            larger = CreateWindowW(L"BUTTON", L"크게", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(largerId)), nullptr, nullptr);
            backButton = CreateWindowW(L"BUTTON", L"상위 목록으로", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(backId)), nullptr, nullptr);
            clearFilter = CreateWindowW(L"BUTTON", L"검색 조건 지우기", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(clearFilterId)), nullptr, nullptr);
            remoteFilter = CreateWindowW(L"BUTTON", L"Immich 검색 및 필터", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(remoteFilterId)), nullptr, nullptr);
            remoteRefresh = CreateWindowW(L"BUTTON", L"Immich 새로 고침", buttonStyle, 0, 0, 0, 0, hwnd,
                reinterpret_cast<HMENU>(INT_PTR(remoteRefreshId)), nullptr, nullptr);
            const auto tab = [&](const wchar_t* label, int id) {
                return CreateWindowW(L"BUTTON", label, buttonStyle | BS_RADIOBUTTON, 0, 0, 0, 0, hwnd,
                    reinterpret_cast<HMENU>(INT_PTR(id)), nullptr, nullptr);
            };
            localTab = tab(L"로컬", localTabId);
            remoteTab = tab(L"Immich", remoteTabId);
            photosTab = tab(L"사진", remotePhotosId);
            albumsTab = tab(L"앨범", remoteAlbumsId);
            if (!openButton || !openHome || !optionsButton || !saveButton || !previous || !next ||
                !viewButton || !smaller || !larger ||
                !ui::style_button(openHome, ui::Button::primary) ||
                !ui::style_tool_button(openButton, core, ui::ToolIcon::folder, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(saveButton, core, ui::ToolIcon::save, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(optionsButton, core, ui::ToolIcon::settings, ui::ToolLabel::iconMenu) ||
                !ui::style_tool_button(previous, core, ui::ToolIcon::previous, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(next, core, ui::ToolIcon::next, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(viewButton, core, ui::ToolIcon::tiles, ui::ToolLabel::menu) ||
                !ui::style_tool_button(localTab, core, ui::ToolIcon::folder, ui::ToolLabel::segment) ||
                !ui::style_tool_button(remoteTab, core, ui::ToolIcon::network, ui::ToolLabel::segment) ||
                !ui::style_tool_button(photosTab, core, ui::ToolIcon::picture, ui::ToolLabel::segment) ||
                !ui::style_tool_button(albumsTab, core, ui::ToolIcon::tiles, ui::ToolLabel::segment) ||
                !ui::style_tool_button(backButton, core, ui::ToolIcon::up, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(clearFilter, core, ui::ToolIcon::close, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(remoteFilter, core, ui::ToolIcon::filter, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(remoteRefresh, core, ui::ToolIcon::refresh, ui::ToolLabel::iconOnly) ||
                !ui::style_tool_button(smaller, core, ui::ToolIcon::zoomOut) ||
                !ui::style_tool_button(larger, core, ui::ToolIcon::zoomIn)) return -1;
            update_theme(GetDpiForWindow(hwnd));
            toolbarLayout.attach(hwnd, core, viewKey);
            ui::add_tooltip(openButton, L"파일 열기 (Ctrl+O) · 폴더 열기 (Ctrl+Shift+O)");
            ui::add_tooltip(openHome, L"파일 열기 (Ctrl+O)");
            ui::add_tooltip(saveButton, L"다른 이름으로 저장 (Ctrl+S)");
            ui::add_tooltip(previous, L"이전 이미지 (←)");
            ui::add_tooltip(next, L"다음 이미지 (→)");
            ui::add_tooltip(optionsButton, L"옵션 · 단축키 안내 (F1)");
            ui::add_tooltip(viewButton, L"이미지 보기 / 폴더 보기 (G)");
            ui::add_tooltip(localTab, L"로컬 이미지와 폴더");
            ui::add_tooltip(remoteTab, L"Immich 사진 보관함");
            ui::add_tooltip(photosTab, L"Immich 사진");
            ui::add_tooltip(albumsTab, L"Immich 앨범");
            ui::add_tooltip(backButton, L"상위 목록으로 (Backspace)");
            ui::add_tooltip(clearFilter, L"검색 조건 지우기");
            ui::add_tooltip(remoteFilter, L"Immich 검색 및 필터 (Ctrl+F)");
            ui::add_tooltip(remoteRefresh, L"Immich 새로 고침 (F5)");
            ui::add_tooltip(smaller, L"타일 작게 (−)");
            ui::add_tooltip(larger, L"타일 크게 (+)");
            update_visibility();
            update_buttons();
            if (pending) update_title();
            DragAcceptFiles(hwnd, TRUE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            if (fullscreen) break;
            auto& info = *reinterpret_cast<MINMAXINFO*>(lp);
            info.ptMinTrackSize = {core.px(330), core.px(250)};
            return 0;
        }
        case WM_DPICHANGED: {
            update_theme(HIWORD(wp));
            const auto& suggested = *reinterpret_cast<const RECT*>(lp);
            MONITORINFO info{sizeof(MONITORINFO)};
            if (fullscreen && GetMonitorInfoW(MonitorFromRect(&suggested, MONITOR_DEFAULTTONEAREST), &info))
                fill_monitor(info.rcMonitor);
            else ui::apply_dpi_rect(hwnd, suggested);
            layout();
            repaint_view();
            return 0;
        }
        case WM_DISPLAYCHANGE: {
            frame.release();
            if (!fullscreen) break;
            MONITORINFO info{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info))
                fill_monitor(info.rcMonitor);
            return 0;
        }
        case WM_THEMECHANGED:
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            update_theme(GetDpiForWindow(hwnd));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_SIZE:
            layout();
            if (remoteView == RemoteView::photos && folder.near_end()) load_remote_page();
            if (wp != SIZE_MINIMIZED) repaint_view();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case ui::toolbar_rows_changed:
            layout(false);
            repaint_view();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOVE:
            update_capture();
            break;
        case WM_TIMER:
            if (wp == gpuIdleTimer) {
                KillTimer(hwnd, gpuIdleTimer);
                if (!gpuVisible) gpu.release();
                return 0;
            }
            if (wp == cacheTrimTimer) {
                KillTimer(hwnd, cacheTrimTimer);
                loader.trim();
                return 0;
            }
            if(wp==generationTimer){
                if(generation<100&&!IsIconic(hwnd))refresh_clock();
                return 0;
            }
            if(wp==76){
                POINT p{};GetCursorPos(&p);ScreenToClient(hwnd,&p);
                const auto bar = toolbar_area();
                if(!GetCapture() && !IsChild(hwnd, GetFocus()) && (p.x<0 || p.x>=bar.right || p.y<bar.top-core.px(12) ||
                    p.y>=bar.bottom+progress_height()))reveal(false);
                return 0;
            }
            if (wp == toastTimer) {
                const auto now = GetTickCount64();
                if (now < toastUntil) SetTimer(hwnd, toastTimer, static_cast<UINT>(toastUntil - now), nullptr);
                else {
                    KillTimer(hwnd, toastTimer);
                    toastUntil = 0;
                    if (toast) ShowWindow(toast, SW_HIDE);
                }
                return 0;
            }
            if (wp == navigationTimer) {
                const auto now = GetTickCount64();
                if (navigationUntil > now) {
                    SetTimer(hwnd, navigationTimer, static_cast<UINT>(navigationUntil - now), nullptr);
                    return 0;
                }
                KillTimer(hwnd, navigationTimer);
                if (navigationUntil) update_title();
                navigationUntil = 0;
                if (!pending && image && image->preview && shownPage == page) submit_page(0, false);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp != resizeTimer) break;
            KillTimer(hwnd, resizeTimer);
            refresh();
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case immichBrowseMessage: remoteBrowse.collect(); return 0;
        case immichActionMessage: remoteAction.collect(); return 0;
        case folderReadyMessage: {
            const auto countBefore = folder.count();
            folder.collect();
            if (folder.active() && countBefore != folder.count()) {
                const auto area = toolbarLayout.item(0, 1);
                InvalidateRect(hwnd, &area, FALSE);
            }
            return 0;
        }
        case panMessage:
            panQueued = false;
            if (gpuVisible) refresh_picture(false);
            return 0;
        case qualityPaintMessage:
            if (gpu.collect()) {
                if ((!image && !pending) || !SetTimer(hwnd, gpuIdleTimer, 5000, nullptr)) gpu.release();
                else InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case copyReadyMessage: {
            if (!copyThread.joinable()) return 0;
            copyThread.join();
            const bool copied = copyPrepared && preparedCopy->publish(hwnd, copySequence);
            preparedCopy.reset();
            show_toast(L"이미지 복사", copied ? L"클립보드에 복사했습니다." :
                GetClipboardSequenceNumber() != copySequence ? L"다른 복사 작업을 유지했습니다." : L"클립보드를 확인하세요.");
            return 0;
        }
        case imageSavedMessage:
            if (saveThread.joinable()) saveThread.join();
            update_buttons();
            if (captureSaving) {
                captureSaving = false;
                if (!lp) {
                    end_capture();
                    show_toast(L"영역 캡처", L"저장 완료");
                } else {
                    capture.busy(false);
                    update_capture();
                }
            }
            if (lp) ui::show_save_error(hwnd, reinterpret_cast<const wchar_t*>(lp));
            else if (!wp) ui::show_save_error(hwnd, L"이미지는 저장됐지만 다음 저장에 사용할 설정을 기록할 수 없습니다.");
            return 0;
        case neuralMessage:
            if (neural_filter(view.filter) && neural.unavailable(view.filter))
                show_toast(L"확대 보간", L"AI 확대 사용 불가 · FSR 1");
            refresh_picture();
            return 0;
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (item.CtlID == toastId) { draw_toast(item); return TRUE; }
            if (item.CtlID == imageInfoId) { draw_image_info(item); return TRUE; }
            if (item.CtlID == shortcutHelpId) { draw_shortcut_help(item); return TRUE; }
            if (ui::draw_button(core, item)) return TRUE;
            break;
        }
        case WM_COMMAND:
            if (HIWORD(wp) != BN_CLICKED) break;
            if (capture.active()) return 0;
            if (LOWORD(wp) == openId) { choose_file(); return 0; }
            if (LOWORD(wp) == pickFolderId) { choose_folder(true); return 0; }
            if (LOWORD(wp) == saveId) { choose_save(); return 0; }
            if (LOWORD(wp) == captureId) { begin_capture(); return 0; }
            if (LOWORD(wp) == captureOptionsId) { capture_options(); return 0; }
            if (LOWORD(wp) == captureGridId) { capture_grid_options(); return 0; }
            if (LOWORD(wp) == optionsId) { options_menu(); return 0; }
            if (LOWORD(wp) == viewId) { view_menu(); return 0; }
            if (LOWORD(wp) == localTabId) { select_local_tab(); return 0; }
            if (LOWORD(wp) == remoteTabId) {
                if (remoteView == RemoteView::none) select_remote_view(false, true);
                return 0;
            }
            if (remoteView != RemoteView::none && LOWORD(wp) == remotePhotosId) {
                if (remoteQuery.album.empty() && remoteView == RemoteView::photo) back_to_remote();
                else if (!remoteQuery.album.empty() || remoteView == RemoteView::albums) select_remote_view(false);
                return 0;
            }
            if (remoteView != RemoteView::none && LOWORD(wp) == remoteAlbumsId) {
                if (remoteView != RemoteView::albums) select_remote_view(true);
                return 0;
            }
            if (LOWORD(wp) == backId) { go_back(); return 0; }
            if (LOWORD(wp) == clearFilterId) { clear_filter(); return 0; }
            if (LOWORD(wp) == remoteFilterId) { filter_remote(); return 0; }
            if (LOWORD(wp) == remoteRefreshId) { refresh_remote(); return 0; }
            if (folder.active() && (LOWORD(wp) == smallerId || LOWORD(wp) == largerId)) {
                change_tile_size(LOWORD(wp) == largerId ? 1 : -1);
                return 0;
            }
            if (LOWORD(wp) == prevId || LOWORD(wp) == nextId) {
                SetFocus(hwnd);
                navigate(LOWORD(wp) == prevId ? -1 : 1);
                return 0;
            }
            break;
        case WM_LBUTTONDOWN: {
            if (panDrag != PanDrag::none) return 0;
            SetFocus(hwnd);
            if (folder.active()) {
                if (folder.pointer({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) update_title(true);
                return 0;
            }
            if (!image) return 0;
            if (capture.active()) {
                capture.press({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, core, capture_plane());
                update_capture();
                return 0;
            }
            begin_pan({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, PanDrag::left);
            return 0;
        }
        case WM_LBUTTONDBLCLK:
            if (folder.active() && folder.pointer({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) open_selected_tile();
            else if (!folder.active()) return message(WM_LBUTTONDOWN, wp, lp);
            return 0;
        case WM_MBUTTONDOWN:
            begin_pan({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, PanDrag::middle);
            return 0;
        case WM_MOUSEMOVE:
            if(fullscreen&&!toolbar_visible()&&!capture.active()&&panDrag==PanDrag::none &&
               GET_Y_LPARAM(lp)>=toolbar_area().bottom-core.px(10))reveal(true);
            if (panDrag != PanDrag::none) {
                move_pan({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return 0;
            }
            if (capture.active() && image) {
                const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                const auto plane = capture_plane();
                capture.move(point, core, plane);
                (void)capture.cursor(point, core, plane);
                update_capture();
                return 0;
            }
            return 0;
        case WM_LBUTTONUP:
            if (panDrag == PanDrag::middle) return 0;
            if (capture.active() && image) {
                const auto plane = capture_plane();
                if (capture.release({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, core, plane)) finish_capture();
                else update_capture();
                return 0;
            }
            if (panDrag == PanDrag::left) {
                move_pan({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                end_pan();
            }
            return 0;
        case WM_MBUTTONUP:
            if (panDrag == PanDrag::middle) {
                move_pan({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
                end_pan();
            }
            return 0;
        case WM_SETCURSOR:
            if (panDrag != PanDrag::none) {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                return TRUE;
            }
            if (capture.active() && image && LOWORD(lp) == HTCLIENT) {
                POINT point{};
                if (GetCursorPos(&point) && ScreenToClient(hwnd, &point) &&
                    capture.cursor(point, core, capture_plane())) return TRUE;
            }
            break;
        case WM_CAPTURECHANGED:
            panDrag = PanDrag::none;
            if (capture.active()) capture.release_pointer();
            return 0;
        case WM_CANCELMODE:
            end_pan();
            if (capture.active()) capture.release_pointer();
            break;
        case WM_VSCROLL:
            if (folder.scroll_message(reinterpret_cast<HWND>(lp), LOWORD(wp))) {
                if (remoteView == RemoteView::photos && folder.near_end()) load_remote_page();
                return 0;
            }
            break;
        case WM_MOUSEWHEEL: {
            if (folder.active()) {
                folder.wheel(GET_WHEEL_DELTA_WPARAM(wp));
                if (remoteView == RemoteView::photos && folder.near_end()) load_remote_page();
                return 0;
            }
            if (captureSaving) return 0;
            if (capture.active() || (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) {
                POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                ScreenToClient(hwnd, &point);
                const auto area = bounds();
                if (point.y >= area.cy) point = {area.cx / 2, area.cy / 2};
                magnify(point, std::pow(1.25, GET_WHEEL_DELTA_WPARAM(wp) / double(WHEEL_DELTA)));
                return 0;
            }
            wheel += GET_WHEEL_DELTA_WPARAM(wp);
            while (wheel >= WHEEL_DELTA) { navigate(-1); wheel -= WHEEL_DELTA; }
            while (wheel <= -WHEEL_DELTA) { navigate(1); wheel += WHEEL_DELTA; }
            return 0;
        }
        case WM_CONTEXTMENU: {
            if (capture.active() || panDrag != PanDrag::none) return 0;
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (lp == -1) {
                const auto area = viewport();
                point = {area.right / 2, area.bottom / 2};
                ClientToScreen(hwnd, &point);
            } else if (reinterpret_cast<HWND>(wp) != hwnd && reinterpret_cast<HWND>(wp) != gpuCanvas) break;
            options_menu(&point);
            return 0;
        }
        case WM_KEYDOWN: {
            const bool repeat = (lp & (1LL << 30)) != 0;
            if (capture.active()) {
                if (!repeat && (wp == VK_ESCAPE || wp == 'S') && !captureSaving) end_capture();
                else if (!repeat && wp == VK_RETURN) finish_capture();
                else if (!repeat && (wp == VK_OEM_4 || wp == VK_OEM_6)) flip_image(wp == VK_OEM_4);
                return 0;
            }
            if (wp == VK_F6) {
                if (!repeat) {
                    if (IsChild(hwnd, GetFocus())) SetFocus(hwnd);
                    else {
                        if (!toolbar_visible()) reveal(true);
                        SetFocus(openButton);
                    }
                }
                return 0;
            }
            if (wp == VK_F1 || wp == VK_F11 || wp == VK_F5 || wp == VK_BACK ||
                (wp == 'F' && GetKeyState(VK_CONTROL) < 0)) {
                if (repeat) return 0;
                if (wp == VK_F1) shortcuts();
                else if (wp == VK_F11) toggle_fullscreen();
                else if (wp == VK_F5) refresh_remote();
                else if (wp == VK_BACK) go_back();
                else filter_remote();
                return 0;
            }
            if (wp == 'F') {
                if (!repeat) {
                    if (GetKeyState(VK_SHIFT) >= 0) toggle_fullscreen();
                    else if (remoteView == RemoteView::photo) favorite_remote();
                }
                return 0;
            }
            if (wp == 'G') {
                if (!repeat) {
                    if (folder.active()) open_selected_tile();
                    else choose_folder(false);
                }
                return 0;
            }
            if (folder.active()) {
                if (wp == VK_RETURN && !repeat) open_selected_tile();
                else if (wp == VK_ESCAPE && !repeat) {
                    if (fullscreen) PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    else if (can_go_back()) go_back();
                    else PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }
                else if (wp == VK_ADD || wp == VK_OEM_PLUS) change_tile_size(1);
                else if (wp == VK_SUBTRACT || wp == VK_OEM_MINUS) change_tile_size(-1);
                else if (!folder.key(wp)) break;
                else update_title(true);
                if (remoteView == RemoteView::photos && folder.near_end()) load_remote_page();
                return 0;
            }
            const auto steps = std::max<WORD>(1, LOWORD(lp));
            switch (wp) {
            case 'B':
                if (!repeat) set_alpha_background((alphaBackground + 1) % (customBackground + (customColor != CLR_INVALID)));
                return 0;
            case 'S': if (!repeat) begin_capture(); return 0;
            case '0': case VK_NUMPAD0:
                if (!repeat) set_mode(static_cast<FitMode>((static_cast<size_t>(view.mode) + 1) % std::size(modeNames)));
                return 0;
            case '1': case VK_NUMPAD1: if (!repeat) set_mode(FitMode::actual); return 0;
            case '2': case VK_NUMPAD2: if (!repeat) set_mode(FitMode::vertical); return 0;
            case '3': case VK_NUMPAD3: if (!repeat) set_mode(FitMode::horizontal); return 0;
            case '4': case VK_NUMPAD4: if (!repeat) set_mode(FitMode::proportional); return 0;
            case 'I':
                if (!repeat) set_filter(static_cast<Filter>((static_cast<size_t>(view.filter) + std::size(filterNames) - 1) %
                                                           std::size(filterNames)));
                return 0;
            case 'Q': rotate_image(false); return 0;
            case 'W': rotate_image(true); return 0;
            case VK_OEM_4: case VK_OEM_6:
                if (!repeat) flip_image(wp == VK_OEM_4);
                return 0;
            case VK_DELETE: if (!repeat) recycle_image(); return 0;
            case 'R': if (!repeat) reset_rotation(); return 0;
            case VK_ADD: case VK_OEM_PLUS: center_zoom(true); return 0;
            case VK_SUBTRACT: case VK_OEM_MINUS: center_zoom(false); return 0;
            case VK_LEFT: case VK_UP: case VK_PRIOR: navigate(-1, steps, repeat); return 0;
            case VK_RIGHT: case VK_DOWN: case VK_NEXT: case VK_SPACE: navigate(1, steps, repeat); return 0;
            case VK_HOME: if (count && page) request(0, -1); return 0;
            case VK_END: if (count && page + 1 < count) request(count - 1, 1); return 0;
            case VK_ESCAPE:
                if (!repeat) {
                    if (fullscreen) PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    else if (view.zoom != 1.0 || view.panX || view.panY) {
                        end_pan();
                        view.reset();
                        repaint_view();
                    } else if (can_go_back()) go_back();
                    else PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }
                return 0;
            }
            break;
        }
        case WM_DROPFILES: {
            const auto drop = reinterpret_cast<HDROP>(wp);
            const auto length = DragQueryFileW(drop, 0, nullptr, 0);
            std::wstring path(length + 1, L'\0');
            const auto copied = DragQueryFileW(drop, 0, path.data(), length + 1);
            DragFinish(drop);
            if (copied && !capture.active()) {
                const auto attributes = GetFileAttributesW(long_path(path.c_str()).c_str());
                open(Target{path.c_str(), {}, attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)});
            }
            return 0;
        }
        case loadedMessage: {
            if (remoteView == RemoteView::photo) {
                receive_remote_photo();
                return 0;
            }
            if (folder.active()) {
                (void)loader.take();
                return 0;
            }
            bool changed = false, pixelsChanged = false, catalogReady = false;
            for (auto& result : loader.take()) {
                const bool latest = result.serial == serial;
                if (!latest) {
                    const bool advances = (shownPage < result.page && result.page <= page) ||
                                          (page <= result.page && result.page < shownPage);
                    if (!navigationUntil || result.document != document || !result.navigation ||
                        !result.image || !advances) continue;
                } else {
                    page = result.page;
                    count = result.count;
                    catalogReady |= result.catalog;
                    catalog |= result.catalog || archive;
                    if (!result.catalog) pending = false;
                    update_buttons();
                }
                const bool keepPreview = !result.image && image && image->preview && shownPage == result.page;
                const bool receivedPreview = result.image && result.image->preview;
                shownPage = result.page;
                nextAfterRecycle = std::move(result.neighbor);
                if (!result.catalog && !keepPreview) {
                    pixelsChanged = true;
                    image = std::move(result.image);
                    entryIndex = result.entryIndex;
                    error = result.error;
                    const bool titleChanged = filename != result.name;
                    filename = std::move(result.name);
                    if (titleChanged && !navigationUntil) update_title();
                }
                if (image && !capture.active()) view.limit(bounds(), *image);
                if (latest && receivedPreview && !navigationUntil)
                    SetTimer(hwnd, navigationTimer, USER_TIMER_MINIMUM, nullptr);
                changed = true;
            }
            if (!changed) return 0;
            if (count > 1) SetTimer(hwnd, cacheTrimTimer, 8000, nullptr);
            // The monitor and restored client size can differ from WM_CREATE.
            // Recheck even if catalog and first pixels arrived in the same batch.
            if (catalogReady) refresh();
            if (!pixelsChanged) {
                const auto footer = toolbar_area();
                InvalidateRect(hwnd, &footer, FALSE);
                return 0;
            }
            if (!navigationUntil && (fullscreen || view.mode != FitMode::proportional || view.zoom != 1.0 ||
                                    view.halfDegrees))
                SetTimer(hwnd, resizeTimer, 120, nullptr);
            refresh_picture();
            return 0;
        }
        case WM_DESTROY:
            stopCopy = true;
            capture.end();
            stop_archive();
            PostQuitMessage(error ? 1 : 0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        window = new (std::nothrow) Window(hwnd);
        if (!window) return FALSE;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete window;
        return DefWindowProcW(hwnd, message, wp, lp);
    }
    try { return window ? window->message(message, wp, lp) : DefWindowProcW(hwnd, message, wp, lp); }
    catch (...) { return message == WM_CREATE ? -1 : 0; }
}
}

// Only the dedicated CLI process consumes its inherited pipe. No polling or global window lookup.
static void read_follow(HWND hwnd, fs::path folder, std::shared_ptr<FollowState> state) noexcept {
    try {
        struct Apartment {
            HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
            ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
        } apartment;
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        std::vector<BYTE> jpeg;
        char buf[4096];
        std::string line;
        auto update=[&](GenerationStatus status){
            std::lock_guard guard(state->mutex);
            const bool notify=state->status.percent==-2;
            state->status=std::move(status);
            if(notify)PostMessageW(hwnd,statusMessage,0,0);
        };
        DWORD got;
        while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buf, sizeof(buf), &got, nullptr) && got) {
            for (DWORD i = 0; i < got; ++i) {
                if (buf[i] != '\n') {
                    if (line.size() >= 2048) return;
                    line += buf[i];
                    continue;
                }
                if (line.ends_with('\r')) line.pop_back();
                if(line.starts_with("@preview ")||line.starts_with("@preview+ ")){
                    if(line[8]==' ')jpeg.clear();
                    auto start=line.find(' ')+1;
                    if((line.size()-start)%2||jpeg.size()+line.size()/2>525312)jpeg.clear();
                    else for(size_t j=start;j<line.size();j+=2){
                        unsigned int byte=0;
                        auto p=line.data()+j;
                        auto result=std::from_chars(p,p+2,byte,16);
                        if(result.ptr!=p+2||result.ec!=std::errc{}){jpeg.clear();break;}
                        jpeg.push_back(BYTE(byte));
                    }
                    line.clear();continue;
                }
                if(line=="@preview-end"){
                    if(!factory&&SUCCEEDED(apartment.result))
                        CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory));
                    GenerationPreview frame;
                    if(frame.decode(factory.Get(),jpeg)){
                        std::lock_guard guard(state->mutex);
                        bool notify=state->preview.pixels.empty();
                        state->preview=std::move(frame);
                        if(notify)PostMessageW(hwnd,previewMessage,0,0);
                    }
                    jpeg.clear();line.clear();continue;
                }
                if(line=="@activate"){
                    PostMessageW(hwnd,activateFollowMessage,0,0);
                    line.clear();continue;
                }
                if(line.starts_with("@owner ")){
                    uintptr_t id{};
                    auto end=line.data()+line.size();
                    auto [next,ec]=std::from_chars(line.data()+7,end,id);
                    if(ec==std::errc{} && next==end){
                        std::lock_guard guard(state->mutex);
                        state->launcher=reinterpret_cast<HWND>(id);
                    }
                    line.clear();
                    continue;
                }
                if(line.starts_with("@status ")){
                    GenerationStatus status;
                    const char* cursor=line.data()+8;
                    auto end=line.data()+line.size();
                    auto field=[&](auto& value){
                        auto [next,ec]=std::from_chars(cursor,end,value);
                        if(ec!=std::errc{}||next==end||*next!=' ')return false;
                        cursor=next+1;
                        return true;
                    };
                    wchar_t text[96];
                    if(field(status.percent)&&status.percent>=0&&status.percent<=100&&field(status.elapsed)&&status.elapsed<86400000){
                        int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,cursor,int(end-cursor),text,96);
                        if(n>0 && std::none_of(text,text+n,[](wchar_t c){return c<32;})){
                            status.stage.assign(text,n);
                            status.received=GetTickCount64();
                            update(std::move(status));
                        }
                    }
                    line.clear();continue;
                }
                if(line.starts_with("@progress ")){
                    const auto value=line.substr(10);
                    if(!value.empty()&&value.size()<=3&&value.find_first_not_of("0123456789")==value.npos)
                        update({{},0,0,std::min(100,std::stoi(value))});
                    line.clear();continue;
                }
                if(line=="@idle"){update({{},0,0,-1});line.clear();continue;}
                std::wstring name(line.size(), 0);
                name.resize(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(),
                    int(line.size()), name.data(), int(name.size())));
                line.clear();
                if (name.empty() || name.find_first_of(L"/\\:") != name.npos || name.find(L'\0') != name.npos ||
                    _wcsicmp(fs::path(name).extension().c_str(), L".png")) continue;
                auto path = folder / name;
                std::error_code ec;
                if (!fs::is_regular_file(path, ec)) continue;
                std::lock_guard guard(state->mutex);
                bool notify = state->latest.empty();
                state->latest = std::move(path);
                if (notify && !PostMessageW(hwnd, followMessage, 0, 0)) return;
            }
        }
    } catch (...) {}
    PostMessageW(hwnd,progressMessage,102,0);
}

int run_viewer(HINSTANCE instance, int show, Target target, ImmichStartup remote, bool follow) {
    const auto folder = follow ? (target.folder?target.path:target.path.parent_path()) : fs::path{};
    const bool waiting=follow&&target.folder;
    if(waiting)target={};
    (void)ui::enable_per_monitor_dpi();
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.style = CS_DBLCLKS;
    type.lpfnWndProc = procedure;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    type.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    type.lpszClassName = windowClass;
    if (!RegisterClassExW(&type)) return 1;
    WNDCLASSEXW canvas{};
    canvas.cbSize = sizeof(canvas);
    canvas.lpfnWndProc = canvas_procedure;
    canvas.hInstance = instance;
    canvas.lpszClassName = gpuClass;
    if (!RegisterClassExW(&canvas)) return 1;

    const auto dpi = GetDpiForSystem();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int width = std::min(ui::scale(1000, dpi), int(work.right - work.left));
    const int height = std::min(ui::scale(720, dpi), int(work.bottom - work.top));
    const auto hwnd = CreateWindowExW(0, windowClass, L"FW3 ImageView", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        work.left + (work.right - work.left - width) / 2, work.top + (work.bottom - work.top - height) / 2,
        width, height, nullptr, nullptr, instance,
        !follow && !target.selection.gallery && remote.photo.empty() && !target.path.empty() && !target.folder && !is_archive(target.path)
            ? &target : nullptr);
    if (!hwnd) return 1;
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (follow) window->feed = std::make_shared<FollowState>();
    show = window->prepare_startup(show);
    if(waiting)window->set_progress(0);
    if (!remote.photo.empty() || !target.path.empty()) {
        try {
            if (!remote.photo.empty()) window->open_remote_id(std::move(remote.photo));
            else window->open(std::move(target));
        } catch (const Error& failure) {
            MessageBoxW(hwnd, failure.message, L"FW3 ImageView", MB_OK | MB_ICONERROR);
            DestroyWindow(hwnd);
            return 1;
        } catch (...) {
            MessageBoxW(hwnd, L"파일 경로를 열 수 없습니다.", L"FW3 ImageView", MB_OK | MB_ICONERROR);
            DestroyWindow(hwnd);
            return 1;
        }
    }
    ui::show_window(hwnd, viewKey, show);
    if (follow) {
        std::thread(read_follow, hwnd, folder, window->feed).detach();
    }
    if (!remote.loginUrl.empty()) window->login_remote(std::move(remote.loginUrl));
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if(follow && message.message==WM_KEYDOWN && (message.hwnd==hwnd || IsChild(hwnd,message.hwnd)) &&
           GetKeyState(VK_CONTROL)>=0 && GetKeyState(VK_MENU)>=0 &&
           ((message.wParam=='F') == (GetKeyState(VK_SHIFT)<0)) &&
           window->studio_key(message.wParam,(message.lParam&(1LL<<30))!=0))continue;
        if (message.message == WM_CHAR && message.wParam == L'?' &&
            (message.hwnd == hwnd || IsChild(hwnd, message.hwnd))) {
            if (!(message.lParam & (1LL << 30))) window->toggle_shortcut_help();
            continue;
        }
        if(follow && message.message==WM_KEYDOWN && message.wParam==VK_SPACE &&
           (message.hwnd==hwnd || IsChild(hwnd,message.hwnd)) &&
           GetKeyState(VK_CONTROL)>=0 && GetKeyState(VK_MENU)>=0 && GetKeyState(VK_SHIFT)>=0){
            HWND owner{};
            {std::lock_guard guard(window->feed->mutex);owner=window->feed->launcher;}
            wchar_t name[64]{};
            if(owner && GetClassNameW(owner,name,64) && !wcscmp(name,L"FW3WSL2Window")){
                if(!(message.lParam&(1LL<<30))){
                    DWORD pid{};
                    GetWindowThreadProcessId(owner,&pid);
                    if(pid)AllowSetForegroundWindow(pid);
                    PostMessageW(owner,WM_APP+57,GetCurrentProcessId(),0);
                }
                continue;
            }
        }
        if(message.message==WM_KEYDOWN&&message.wParam=='C'&&GetKeyState(VK_CONTROL)<0&&
            (message.hwnd==hwnd||IsChild(hwnd,message.hwnd))){
            if(!(message.lParam&(1LL<<30)))window->copy_current();
            continue;
        }
        if (message.message == WM_KEYDOWN && (message.wParam == 'O' || message.wParam == 'S') &&
            GetKeyState(VK_CONTROL) < 0) {
            if (!(message.lParam & (1LL << 30)))
                SendMessageW(hwnd, WM_COMMAND, message.wParam == 'O' ? (GetKeyState(VK_SHIFT) < 0 ? pickFolderId : openId) : saveId, 0);
            continue;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN &&
            IsChild(hwnd, message.hwnd) && IsWindowEnabled(message.hwnd) && IsWindowVisible(message.hwnd)) {
            wchar_t typeName[16]{};
            if (GetClassNameW(message.hwnd, typeName, 16) && !_wcsicmp(typeName, L"BUTTON")) {
                if (!(message.lParam & (1LL << 30))) SendMessageW(message.hwnd, BM_CLICK, 0, 0);
                continue;
            }
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_TAB) {
            if ((message.hwnd == hwnd || IsChild(hwnd, message.hwnd)) &&
                GetKeyState(VK_SHIFT) >= 0 && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0 &&
                window->image_info_tab((message.lParam & (1LL << 30)) != 0)) continue;
            if (IsDialogMessageW(hwnd, &message)) continue;
        }
        if (message.message == WM_KEYDOWN && message.hwnd != hwnd &&
            (message.wParam == VK_F6 || message.wParam == VK_F1 || message.wParam == VK_F5 || message.wParam == VK_F11 ||
             message.wParam == VK_BACK || message.wParam == '4' || message.wParam == VK_LEFT || message.wParam == VK_RIGHT || message.wParam == VK_UP ||
             message.wParam == VK_DOWN || message.wParam == VK_PRIOR || message.wParam == VK_NEXT ||
             message.wParam == VK_HOME || message.wParam == VK_END || message.wParam == VK_ESCAPE ||
             message.wParam == VK_DELETE ||
             message.wParam == '0' || message.wParam == '1' || message.wParam == '2' ||
             message.wParam == '3' || message.wParam == 'F' || message.wParam == 'G' || message.wParam == 'I' ||
             message.wParam == 'Q' || message.wParam == 'W' || message.wParam == 'R' ||
             message.wParam == 'S' || message.wParam == 'B' ||
             message.wParam == VK_OEM_4 || message.wParam == VK_OEM_6 ||
             (message.wParam >= VK_NUMPAD0 && message.wParam <= VK_NUMPAD4) ||
             message.wParam == VK_ADD || message.wParam == VK_OEM_PLUS ||
             message.wParam == VK_SUBTRACT || message.wParam == VK_OEM_MINUS)) {
            // Let the focused control handle navigation keys it explicitly claims.
            if (message.wParam >= VK_END && message.wParam <= VK_DOWN &&
                (SendMessageW(message.hwnd,WM_GETDLGCODE,message.wParam,
                              reinterpret_cast<LPARAM>(&message)) & DLGC_WANTMESSAGE)) {
                DispatchMessageW(&message);
                continue;
            }
            SendMessageW(hwnd, message.message, message.wParam, message.lParam);
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
}
