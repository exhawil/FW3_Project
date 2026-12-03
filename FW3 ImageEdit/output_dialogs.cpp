#include "output_dialogs.hpp"
#include "document.hpp"
#include "resource.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <objbase.h>

namespace edit {
namespace {
namespace ui=fw3::ui;
constexpr UINT_PTR previewTimer=1;
constexpr SIZE previewSize{416,180};

struct PreviewResult {
    unsigned generation{};
    ExportPreview preview;
};
struct PreviewState {
    std::atomic<unsigned> generation{};
    std::atomic<std::shared_ptr<PreviewResult>> result;
};
struct PreviewRequest {
    std::shared_ptr<PreviewState> state;
    unsigned generation{};
    std::filesystem::path path;
    std::shared_ptr<Image> source;
    ExportPreset preset;
};
void CALLBACK preview_worker(PTP_CALLBACK_INSTANCE,void* raw) {
    std::unique_ptr<PreviewRequest> job(static_cast<PreviewRequest*>(raw));
    auto& state=*job->state;
    if(state.generation!=job->generation) return;
    auto result=std::make_shared<PreviewResult>();
    result->generation=job->generation;
    try {
        Apartment com(COINIT_MULTITHREADED);
        if(!job->source) result->preview.image=fit_preview(composite(open_document(job->path)),previewSize);
        else if(job->preset.format==Format::jpeg) result->preview=jpeg_preview(job->source,job->preset,previewSize);
        else {
            const auto scale=std::min({1.,double(previewSize.cx)/job->preset.width,double(previewSize.cy)/job->preset.height});
            result->preview.image=resize_export(job->source,{std::max(1L,LONG(std::lround(job->preset.width*scale))),
                std::max(1L,LONG(std::lround(job->preset.height*scale)))});
        }
    } catch(...) {}
    if(state.generation==job->generation) state.result.store(std::move(result));
}

struct OutputDialog {
    ui::DialogAppearance appearance;
    std::shared_ptr<PreviewState> state=std::make_shared<PreviewState>();
    std::shared_ptr<Image> displayed,source;
    std::vector<std::filesystem::path> candidates;
    std::optional<ExportPreset> exportChoice;
    size_t recoveryChoice{};
    bool queued{},setting{};
    explicit OutputDialog(ui::Theme theme):appearance(theme) {}
};
std::wstring recovery_name(const std::filesystem::path& path) {
    const auto name=path.stem().wstring();
    const auto dash=name.find(L'-'),guid=name.rfind(L'{');
    if(dash==name.npos||guid==name.npos||guid<=dash+1) return L"제목 없음";
    auto label=name.substr(dash+1,guid-dash-1);
    if(label.ends_with(L' ')) label.pop_back();
    return label;
}

void queue_preview(HWND window,OutputDialog& dialog) {
    ++dialog.state->generation;
    dialog.displayed.reset();
    dialog.queued=true;
    InvalidateRect(GetDlgItem(window,ID_OUTPUT_PREVIEW),nullptr,FALSE);
    SetDlgItemTextW(window,ID_OUTPUT_STATUS,L"미리보기 준비 중…");
    SetTimer(window,previewTimer,140,nullptr);
}

std::optional<ExportPreset> export_fields(HWND window) {
    BOOL w{},h{},q{};
    ExportPreset value;
    value.width=int(GetDlgItemInt(window,ID_WIDTH,&w,FALSE));
    value.height=int(GetDlgItemInt(window,ID_HEIGHT,&h,FALSE));
    value.quality=int(GetDlgItemInt(window,ID_EXPORT_QUALITY,&q,FALSE));
    const int format=int(SendDlgItemMessageW(window,ID_EXPORT_FORMAT,CB_GETCURSEL,0,0));
    if(!w||!h||!size_valid(value.width,value.height)||format<0||format>3) return {};
    value.format=Format(format+1);
    if(value.format!=Format::jpeg) value.quality=defaultJpegQuality;
    else if(!q||value.quality<0||value.quality>100) return {};
    return value;
}

void set_export_fields(HWND window,OutputDialog& dialog,ExportPreset preset) {
    dialog.setting=true;
    SetDlgItemInt(window,ID_WIDTH,preset.width,FALSE);
    SetDlgItemInt(window,ID_HEIGHT,preset.height,FALSE);
    SetDlgItemInt(window,ID_EXPORT_QUALITY,preset.quality,FALSE);
    SendDlgItemMessageW(window,ID_EXPORT_FORMAT,CB_SETCURSEL,unsigned(preset.format)-1,0);
    EnableWindow(GetDlgItem(window,ID_EXPORT_QUALITY),preset.format==Format::jpeg);
    dialog.setting=false;
    queue_preview(window,dialog);
}

void paint_preview(const DRAWITEMSTRUCT& item,const OutputDialog& dialog) {
    const auto frame=item.rcItem;
    const auto& context=dialog.appearance.core;
    ui::fill(item.hDC,frame,context.colors().canvas);
    const auto& preview=dialog.displayed;
    if(!preview) return;
    const auto scale=std::min(double(frame.right-frame.left)/preview->width,
        double(frame.bottom-frame.top)/preview->height);
    const int w=int(preview->width*scale),h=int(preview->height*scale);
    BITMAPINFO info{};
    info.bmiHeader={sizeof(BITMAPINFOHEADER),preview->width,-preview->height,1,32,BI_RGB};
    const auto* pixels=preview->pixels.get();
    std::vector<Pixel> opaque;
    if(std::any_of(pixels,pixels+preview->count(),[](Pixel value){return (value>>24)!=255;})) {
        opaque.resize(preview->count());
        for(int y=0;y<preview->height;++y) for(int x=0;x<preview->width;++x) {
            const auto index=size_t(y)*preview->width+x;
            const auto color=pixels[index];
            const auto alpha=color>>24;
            const unsigned checker=(x/8+y/8)%2?199:233;
            Pixel result=0xff000000u;
            for(unsigned shift=0;shift<24;shift+=8)
                result|=(((color>>shift&255)*alpha+checker*(255-alpha)+127)/255)<<shift;
            opaque[index]=result;
        }
        pixels=opaque.data();
    }
    SetStretchBltMode(item.hDC,HALFTONE);
    StretchDIBits(item.hDC,(frame.left+frame.right-w)/2,(frame.top+frame.bottom-h)/2,w,h,
        0,0,preview->width,preview->height,pixels,&info,DIB_RGB_COLORS,SRCCOPY);
}

INT_PTR CALLBACK output_dialog(HWND window,UINT msg,WPARAM wp,LPARAM lp) {
    auto* dialog=reinterpret_cast<OutputDialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if(msg==WM_INITDIALOG) {
        dialog=reinterpret_cast<OutputDialog*>(lp);
        SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(dialog));
        dialog->appearance.apply(window,GetDpiForWindow(window));
        if(dialog->source) {
            for(const auto* name:{L"PNG",L"JPEG",L"BMP",L"TIFF"})
                SendDlgItemMessageW(window,ID_EXPORT_FORMAT,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
            for(const auto* name:{L"프리셋 1",L"프리셋 2",L"프리셋 3"})
                SendDlgItemMessageW(window,ID_EXPORT_PRESET,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
            SendDlgItemMessageW(window,ID_EXPORT_PRESET,CB_SETCURSEL,0,0);
            const auto& core=dialog->appearance.core;
            ui::style_dialog_number(GetDlgItem(window,ID_WIDTH),core,L"px",1,maxSide);
            ui::style_dialog_number(GetDlgItem(window,ID_HEIGHT),core,L"px",1,maxSide);
            ui::style_dialog_number(GetDlgItem(window,ID_EXPORT_QUALITY),core,L"%",0,100);
            const auto width=GetDlgItem(window,ID_WIDTH);
            ui::match_dialog_combo_height(GetDlgItem(window,ID_EXPORT_FORMAT),width);
            ui::match_dialog_combo_height(GetDlgItem(window,ID_EXPORT_PRESET),width);
            set_export_fields(window,*dialog,read_export_preset(1).value_or(
                ExportPreset{dialog->source->width,dialog->source->height}));
        } else {
            for(const auto& file:dialog->candidates) {
                const auto label=recovery_label(file);
                SendDlgItemMessageW(window,ID_RECOVERY_LIST,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            }
            SendDlgItemMessageW(window,ID_RECOVERY_LIST,LB_SETCURSEL,0,0);
            queue_preview(window,*dialog);
        }
        return TRUE;
    }
    if(!dialog) return FALSE;
    if(msg==WM_DRAWITEM&&wp==ID_OUTPUT_PREVIEW) {
        paint_preview(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp),*dialog);
        return TRUE;
    }
    if(msg==WM_TIMER&&wp==previewTimer) {
        if(std::exchange(dialog->queued,false)) {
            auto job=std::make_unique<PreviewRequest>();
            job->state=dialog->state;
            job->generation=dialog->state->generation;
            if(dialog->source) {
                const auto preset=export_fields(window);
                if(!preset) {
                    SetDlgItemTextW(window,ID_OUTPUT_STATUS,L"크기와 화질을 확인하세요.");
                    KillTimer(window,previewTimer);
                    return TRUE;
                }
                job->source=dialog->source;job->preset=*preset;
            } else {
                const auto index=SendDlgItemMessageW(window,ID_RECOVERY_LIST,LB_GETCURSEL,0,0);
                if(index<0||size_t(index)>=dialog->candidates.size()) {KillTimer(window,previewTimer);return TRUE;}
                job->path=dialog->candidates[index];
            }
            if(TrySubmitThreadpoolCallback(preview_worker,job.get(),nullptr)) job.release();
            else {SetDlgItemTextW(window,ID_OUTPUT_STATUS,L"미리보기를 시작하지 못했습니다.");KillTimer(window,previewTimer);}
        } else if(const auto done=dialog->state->result.exchange(nullptr);done&&done->generation==dialog->state->generation) {
            dialog->displayed=done->preview.image;
            const auto text=done->preview.bytes?std::to_wstring(done->preview.bytes)+L" 바이트":
                dialog->displayed?L"":L"미리보기를 열 수 없습니다.";
            SetDlgItemTextW(window,ID_OUTPUT_STATUS,text.c_str());
            InvalidateRect(GetDlgItem(window,ID_OUTPUT_PREVIEW),nullptr,FALSE);
            KillTimer(window,previewTimer);
        }
        return TRUE;
    }
    if(msg!=WM_COMMAND||dialog->setting) return FALSE;
    const auto id=LOWORD(wp),notice=HIWORD(wp);
    if(id==IDCANCEL) {++dialog->state->generation;EndDialog(window,IDCANCEL);return TRUE;}
    if(!dialog->source) {
        if(id==ID_RECOVERY_LIST&&notice==LBN_SELCHANGE) queue_preview(window,*dialog);
        else if(id==IDOK||(id==ID_RECOVERY_LIST&&notice==LBN_DBLCLK)) {
            const auto index=SendDlgItemMessageW(window,ID_RECOVERY_LIST,LB_GETCURSEL,0,0);
            if(index>=0&&size_t(index)<dialog->candidates.size()) {
                dialog->recoveryChoice=size_t(index);
                ++dialog->state->generation;
                EndDialog(window,IDOK);
            }
        } else return FALSE;
        return TRUE;
    }
    if(id==ID_EXPORT_PRESET&&notice==CBN_SELCHANGE) {
        const auto slot=SendDlgItemMessageW(window,ID_EXPORT_PRESET,CB_GETCURSEL,0,0);
        if(const auto preset=read_export_preset(unsigned(slot+1))) set_export_fields(window,*dialog,*preset);
        else SetDlgItemTextW(window,ID_OUTPUT_STATUS,L"이 슬롯에 저장된 설정이 없습니다.");
        return TRUE;
    }
    if(id==ID_EXPORT_SAVE_PRESET||id==IDOK) {
        const auto preset=export_fields(window);
        if(!preset) {SetDlgItemTextW(window,ID_OUTPUT_STATUS,L"크기와 화질을 확인하세요.");return TRUE;}
        if(id==ID_EXPORT_SAVE_PRESET) {
            const auto slot=SendDlgItemMessageW(window,ID_EXPORT_PRESET,CB_GETCURSEL,0,0);
            SetDlgItemTextW(window,ID_OUTPUT_STATUS,write_export_preset(unsigned(slot+1),*preset)?
                L"프리셋을 저장했습니다.":L"프리셋을 저장하지 못했습니다.");
        } else {
            dialog->exportChoice=*preset;
            ++dialog->state->generation;
            EndDialog(window,IDOK);
        }
        return TRUE;
    }
    if(id==ID_EXPORT_FORMAT&&notice==CBN_SELCHANGE) {
        const auto format=SendDlgItemMessageW(window,ID_EXPORT_FORMAT,CB_GETCURSEL,0,0);
        EnableWindow(GetDlgItem(window,ID_EXPORT_QUALITY),format==int(Format::jpeg)-1);
        queue_preview(window,*dialog);
        return TRUE;
    }
    if(notice==EN_CHANGE&&(id==ID_WIDTH||id==ID_HEIGHT||id==ID_EXPORT_QUALITY)) {
        queue_preview(window,*dialog);
        return TRUE;
    }
    return FALSE;
}
}

std::wstring recovery_label(const std::filesystem::path& path) {
    auto label=recovery_name(path);
    WIN32_FILE_ATTRIBUTE_DATA file{};
    FILETIME local{};
    SYSTEMTIME time{};
    if(GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&file)&&
       FileTimeToLocalFileTime(&file.ftLastWriteTime,&local)&&FileTimeToSystemTime(&local,&time)) {
        wchar_t stamp[40]{};
        swprintf_s(stamp,L"  ·  %04u-%02u-%02u %02u:%02u",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute);
        label+=stamp;
    }
    return label;
}

std::optional<ExportPreset> choose_export(HWND owner,ui::Theme theme,std::shared_ptr<Image> image) {
    OutputDialog dialog(theme);
    dialog.source=std::move(image);
    DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_EXPORT_PREVIEW),owner,output_dialog,
        reinterpret_cast<LPARAM>(&dialog));
    return dialog.exportChoice;
}

std::optional<std::filesystem::path> choose_recovery(HWND owner,ui::Theme theme,
    std::vector<std::filesystem::path> candidates) {
    OutputDialog dialog(theme);
    std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b) {
        return recovery_name(a)<recovery_name(b);
    });
    dialog.candidates=std::move(candidates);
    if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_RECOVERY_LIST),owner,output_dialog,
        reinterpret_cast<LPARAM>(&dialog))!=IDOK) return {};
    return std::move(dialog.candidates[dialog.recoveryChoice]);
}
}
