#include "audio_tools.hpp"
#include "seek_dialog.hpp"
#include "Fw3MediaToolbar.hpp"

#include <array>
#include <cmath>
#include <iterator>
#include <string_view>

namespace fw3::media {
namespace {

std::optional<double> parse_time(std::wstring_view text) noexcept {
    constexpr std::wstring_view whitespace = L" \t";
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::wstring_view::npos) return std::nullopt;
    text = text.substr(first, text.find_last_not_of(whitespace) - first + 1);
    const auto fractionAt = text.find(L'.');
    double fraction = 0;
    if (fractionAt != std::wstring_view::npos) {
        const auto digits = text.substr(fractionAt + 1);
        if (digits.empty() || digits.size() > 3) return std::nullopt;
        unsigned numerator = 0;
        unsigned denominator = 1;
        for (const wchar_t digit : digits) {
            if (digit < L'0' || digit > L'9') return std::nullopt;
            numerator = numerator * 10 + digit - L'0';
            denominator *= 10;
        }
        fraction = static_cast<double>(numerator) / denominator;
        text = text.substr(0, fractionAt);
    }

    std::array<unsigned long long, 3> fields{};
    size_t count = 0;
    for (;;) {
        const auto separator = text.find(L':');
        const auto field = text.substr(0, separator);
        if (field.empty() || field.size() > 9 || count == fields.size()) return std::nullopt;
        auto& value = fields[count++];
        for (const wchar_t digit : field) {
            if (digit < L'0' || digit > L'9') return std::nullopt;
            value = value * 10 + digit - L'0';
        }
        if (separator == std::wstring_view::npos) break;
        text.remove_prefix(separator + 1);
    }

    unsigned long long seconds = fields[0];
    for (size_t index = 1; index < count; ++index) {
        if (fields[index] >= 60) return std::nullopt;
        seconds = seconds * 60 + fields[index];
    }
    return static_cast<double>(seconds) + fraction;
}

struct SeekDialog {
    ui::DialogAppearance appearance;
    double current;
    double duration;
};

INT_PTR CALLBACK seek_dialog(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto& dialog = *reinterpret_cast<SeekDialog*>(lp);
        SetWindowLongPtrW(window, DWLP_USER, lp);
        dialog.appearance.apply(window, GetDpiForWindow(window));
        (void)ui::style_button(GetDlgItem(window, IDOK), ui::Button::primary);
        (void)ui::style_button(GetDlgItem(window, IDCANCEL), ui::Button::secondary);
        const HWND field = GetDlgItem(window, IDC_SEEK_TIME);
        wchar_t time[24]{};
        ui::format_media_time(time, std::isfinite(dialog.current) ? dialog.current : 0);
        SetWindowTextW(field, time);
        SendMessageW(field, EM_SETLIMITTEXT, 27, 0);
        SendMessageW(window, DM_SETDEFID, IDOK, 0);
        SetFocus(field);
        SendMessageW(field, EM_SETSEL, 0, -1);
        return FALSE;
    }

    auto* state = reinterpret_cast<SeekDialog*>(GetWindowLongPtrW(window, DWLP_USER));
    if (!state) return FALSE;
    if (message == WM_DRAWITEM)
        return ui::draw_button(state->appearance.core, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if (message != WM_COMMAND) return FALSE;

    auto& dialog = *state;
    if (LOWORD(wp) == IDCANCEL) {
        EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (LOWORD(wp) == IDC_SEEK_TIME && HIWORD(wp) == EN_CHANGE) {
        SetDlgItemTextW(window, IDC_SEEK_ERROR, L"");
        return TRUE;
    }
    if (LOWORD(wp) != IDOK) return FALSE;
    wchar_t input[32]{};
    GetDlgItemTextW(window, IDC_SEEK_TIME, input, static_cast<int>(std::size(input)));
    const auto target = parse_time(input);
    if (!target || *target > dialog.duration) {
        SetDlgItemTextW(window, IDC_SEEK_ERROR, target ? L"영상 길이 안의 시각을 입력하세요." : L"시각 형식을 확인하세요.");
        const HWND field = GetDlgItem(window, IDC_SEEK_TIME);
        SetFocus(field);
        SendMessageW(field, EM_SETSEL, 0, -1);
        return TRUE;
    }
    dialog.current = *target;
    EndDialog(window, IDOK);
    return TRUE;
}

} // namespace

std::optional<double> choose_seek_time(HWND owner, HINSTANCE instance, ui::Theme theme,
                                       double current, double duration) {
    SeekDialog dialog{ui::DialogAppearance(theme, IDC_SEEK_ERROR), current, duration};
    const auto result = DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_SEEK_TIME), owner,
                                        seek_dialog, reinterpret_cast<LPARAM>(&dialog));
    if (result != IDOK) return std::nullopt;
    return dialog.current;
}

namespace {
struct LayerDialog {
    ui::DialogAppearance appearance;
    Layer value;
    EditMode mode;
    std::function<void(const Layer&,bool)> listen;
    bool ready{};
};
struct Field { double Layer::*member; double low,high; };
constexpr Field fields[]={
    {&Layer::in,0,1e8},{&Layer::out,0,1e8},{&Layer::offset,0,86400},{&Layer::balance,-100,100},
    {&Layer::gain,-60,24},{&Layer::tempo,.5,2},{&Layer::pitch,-12,12},{&Layer::fadeInSec,0,86400},
    {&Layer::fadeOutSec,0,86400},{&Layer::bass,-12,12},{&Layer::treble,-12,12},{&Layer::echo,0,80},
    {&Layer::compressor,0,20}
};
INT_PTR CALLBACK layer_dialog(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg==WM_INITDIALOG) SetWindowLongPtrW(w,DWLP_USER,lp);
    auto* d=reinterpret_cast<LayerDialog*>(GetWindowLongPtrW(w,DWLP_USER));
    if (!d) return FALSE;
    auto& l=d->value;
    const bool gap=d->mode==EditMode::silence;
    const bool compact=gap || d->mode==EditMode::range;
    if (msg==WM_INITDIALOG) {
        d->appearance.apply(w,GetDpiForWindow(w));
        (void)ui::style_button(GetDlgItem(w,IDOK),ui::Button::primary);
        (void)ui::style_button(GetDlgItem(w,IDCANCEL),ui::Button::secondary);
        if (!d->listen) ShowWindow(GetDlgItem(w,IDC_FX_PLAY),SW_HIDE);
        if (gap) {
            SetWindowTextW(w,L"무음 삽입");
            SetDlgItemTextW(w,550,L"삽입 시각 (초)");
            SetDlgItemTextW(w,551,L"길이 (초)");
        } else if (compact) SetWindowTextW(w,L"구간 선택");
        else if (d->mode==EditMode::effects) SetWindowTextW(w,L"구간 효과");
        for (int i=0;i<int(std::size(fields));++i) {
            const HWND field=GetDlgItem(w,IDC_FX_FIRST+i);
            if ((compact && i>=2) || (d->mode==EditMode::effects && (i==2 || i==3))) {
                ShowWindow(field,SW_HIDE);
                ShowWindow(GetDlgItem(w,550+i),SW_HIDE);
                continue;
            }
            wchar_t buf[40]{};
            swprintf_s(buf,L"%.3f",l.*fields[i].member);
            SetWindowTextW(field,buf);
            SendMessageW(field,EM_SETLIMITTEXT,29,0);
        }
        if (compact) {
            ShowWindow(GetDlgItem(w,IDC_FX_NOISE),SW_HIDE);
            ShowWindow(GetDlgItem(w,IDC_FX_REVERSE),SW_HIDE);
            RECT shift{0,0,0,114};
            MapDialogRect(w,&shift);
            for (int id : {IDC_FX_ERROR,IDOK,IDCANCEL}) {
                HWND item=GetDlgItem(w,id);
                RECT box{};
                GetWindowRect(item,&box);
                MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&box),2);
                SetWindowPos(item,nullptr,box.left,box.top-shift.bottom,0,0,SWP_NOSIZE|SWP_NOZORDER);
            }
            RECT box{};
            GetWindowRect(w,&box);
            SetWindowPos(w,nullptr,0,0,box.right-box.left,box.bottom-box.top-shift.bottom,SWP_NOMOVE|SWP_NOZORDER);
        }
        CheckDlgButton(w,IDC_FX_NOISE,l.noise?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(w,IDC_FX_REVERSE,l.reverse?BST_CHECKED:BST_UNCHECKED);
        d->ready=true;
        SetDlgItemTextW(w,IDC_FX_ERROR,d->listen ? L"재생 중 값을 바꾸면 즉시 들립니다. 취소하면 원래 설정으로 돌아갑니다." : compact ? L"초 또는 분:초.밀리초 형식으로 입력하세요." : L"페이드 길이는 속도 변경 후의 길이를 기준으로 합니다.");
        return TRUE;
    }
    if (msg==WM_DRAWITEM) return ui::draw_button(d->appearance.core,*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    const bool preview=msg==WM_TIMER && wp==31;
    if (msg!=WM_COMMAND && !preview) return FALSE;
    if (d->listen && d->ready && msg==WM_COMMAND && (HIWORD(wp)==EN_CHANGE ||
        LOWORD(wp)==IDC_FX_NOISE || LOWORD(wp)==IDC_FX_REVERSE)) {
        SetTimer(w,31,45,nullptr);
        return TRUE;
    }
    if (LOWORD(wp)==IDCANCEL) { EndDialog(w,IDCANCEL); return TRUE; }
    if (!preview && LOWORD(wp)!=IDC_FX_PLAY && LOWORD(wp)!=IDOK) return FALSE;
    KillTimer(w,31);
    const auto fail=[&](int i,const wchar_t* error){
        if (preview) return TRUE;
        SetDlgItemTextW(w,IDC_FX_ERROR,error);
        SetFocus(GetDlgItem(w,IDC_FX_FIRST+i));
        SendDlgItemMessageW(w,IDC_FX_FIRST+i,EM_SETSEL,0,-1);
        return TRUE;
    };
    for (int i=0;i<int(std::size(fields));++i) {
        if (!IsWindowVisible(GetDlgItem(w,IDC_FX_FIRST+i))) continue;
        wchar_t buf[32]{};
        GetDlgItemTextW(w,IDC_FX_FIRST+i,buf,32);
        wchar_t* end{};
        double value=wcstod(buf,&end);
        if (i<3) value=parse_time(buf).value_or(-1);
        else if (end==buf || *end) return fail(i,L"숫자를 입력하세요.");
        const auto& f=fields[i];
        if (!std::isfinite(value) || value<f.low || value>f.high || (i==12 && value>0 && value<1))
            return fail(i,L"표시된 범위 안의 값을 입력하세요.");
        l.*f.member=value;
    }
    if (std::abs(l.in-l.duration)<.00051) l.in=l.duration;
    if (!gap && std::abs(l.out-l.duration)<.00051) l.out=l.duration;
    if (l.in>l.duration || (!gap && (l.out>l.duration || l.out-l.in<.004999)))
        return fail(0,L"원본 안에서 0.005초 이상 선택하세요.");
    if (gap && (l.out<.005 || l.out>3600)) return fail(1,L"무음 길이는 0.005~3600초입니다.");
    if (!compact && l.fadeInSec+l.fadeOutSec>l.length()+1e-8)
        return fail(7,L"두 페이드의 합이 트랙 길이를 초과합니다.");
    l.noise=IsDlgButtonChecked(w,IDC_FX_NOISE)==BST_CHECKED;
    l.reverse=IsDlgButtonChecked(w,IDC_FX_REVERSE)==BST_CHECKED;
    if (d->listen && (preview || LOWORD(wp)==IDC_FX_PLAY)) {
        d->listen(l,!preview);
        return TRUE;
    }
    EndDialog(w,IDOK);
    return TRUE;
}
}
bool change_layer(HWND owner,HINSTANCE instance,ui::Theme theme,Layer& layer,EditMode mode,
                  std::function<void(const Layer&,bool)> listen) {
    LayerDialog dialog{ui::DialogAppearance(theme,IDC_FX_ERROR),layer,mode,std::move(listen)};
    if (DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_LAYER),owner,layer_dialog,reinterpret_cast<LPARAM>(&dialog))!=IDOK)
        return false;
    layer=std::move(dialog.value);
    return true;
}

namespace {
struct VisualDialog {
    ui::DialogAppearance appearance;
    Layer clip;
    std::function<void(const Layer&,bool)> listen;
    bool ready{};
};
constexpr const wchar_t* filters[]={L"원본",L"흑백",L"세피아",L"따뜻하게",L"차갑게",L"반전",L"흐리게",L"선명하게",L"좌우 반전",nullptr};
constexpr const wchar_t* transitions[]={L"없음",L"페이드",L"왼쪽 이동",L"오른쪽 이동",L"아래 이동",L"확대·축소",L"닦아내기",nullptr};
constexpr const wchar_t* shapes[]={L"없음",L"사각형",L"둥근 상자",L"타원",L"테두리",nullptr};
constexpr const wchar_t* colors[]={L"흰색",L"검정",L"민트",L"파랑",L"노랑",L"빨강",L"보라",L"주황",nullptr};
const wchar_t* const* choices(int i){
    switch(i){
    case 5:return filters;
    case 9:case 10:return transitions;
    case 12:return shapes;
    case 13:case 22:return colors;
    default:return nullptr;
    }
}
INT_PTR CALLBACK visual_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_INITDIALOG)SetWindowLongPtrW(w,DWLP_USER,lp);
    auto* d=reinterpret_cast<VisualDialog*>(GetWindowLongPtrW(w,DWLP_USER));
    if(!d)return FALSE;
    const int id=LOWORD(wp);
    const bool init=msg==WM_INITDIALOG;
    if(init||(msg==WM_COMMAND&&id==IDC_RESET)){
        d->ready=false;
        if(init){
            d->appearance.apply(w,GetDpiForWindow(w));
            for(int key:{IDOK,IDCANCEL,IDC_RESET,IDC_FX_PLAY})
                (void)ui::style_button(GetDlgItem(w,key),key==IDOK?ui::Button::primary:ui::Button::secondary);
            SendDlgItemMessageW(w,IDC_TITLE,EM_SETLIMITTEXT,512,0);
            RECT r{};GetWindowRect(GetParent(w),&r);
            RECT size{};GetWindowRect(w,&size);
            MONITORINFO m{};m.cbSize=sizeof(m);
            if(GetMonitorInfoW(MonitorFromWindow(GetParent(w),MONITOR_DEFAULTTONEAREST),&m)){
                const auto a=m.rcWork;
                SetWindowPos(w,nullptr,std::clamp(r.left+12,a.left,std::max(a.left,a.right-size.right+size.left)),
                    std::clamp(r.top+36,a.top,std::max(a.top,a.bottom-size.bottom+size.top)),0,0,SWP_NOSIZE|SWP_NOZORDER);
            }
            if(d->clip.titleOnly){
                SetWindowTextW(w,L"텍스트 및 도형 레이어");
                for(int k=5;k<=8;++k)EnableWindow(GetDlgItem(w,IDC_VISUAL+k),FALSE);
            }
        }else d->clip.visual={};
        SetDlgItemTextW(w,IDC_TITLE,d->clip.visual.text.c_str());
        int i=0;
        for(auto p:d->clip.visual.fields()){
            if(auto list=choices(i)){
                if(init)for(;*list;++list)SendDlgItemMessageW(w,IDC_VISUAL+i,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(*list));
                SendDlgItemMessageW(w,IDC_VISUAL+i,CB_SETCURSEL,*p,0);
            }else SetDlgItemInt(w,IDC_VISUAL+i,UINT(*p),TRUE);
            ++i;
        }
        d->ready=true;
        if(!init)d->listen(d->clip,false);
        if(init&&d->clip.titleOnly){SetFocus(GetDlgItem(w,IDC_TITLE));return FALSE;}
        SetDlgItemTextW(w,IDC_FX_ERROR,L"좌표는 화면 비율입니다. 전환을 겹치려면 아래 트랙에 영상을 배치하세요.");
        return TRUE;
    }
    if(msg==WM_DRAWITEM)return ui::draw_button(d->appearance.core,*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if(!d->ready)return FALSE;
    if(msg==WM_COMMAND&&id==IDCANCEL){EndDialog(w,IDCANCEL);return TRUE;}
    if(msg==WM_COMMAND&&(HIWORD(wp)==EN_CHANGE||HIWORD(wp)==CBN_SELCHANGE)){
        SetTimer(w,42,40,nullptr);return TRUE;
    }
    if(!(msg==WM_TIMER&&wp==42)&&!(msg==WM_COMMAND&&(id==IDOK||id==IDC_FX_PLAY)))return FALSE;
    KillTimer(w,42);
    Visual v;
    int i=0;
    for(auto p:v.fields()){
        BOOL ok=TRUE;
        if(choices(i))*p=int(SendDlgItemMessageW(w,IDC_VISUAL+i,CB_GETCURSEL,0,0));
        else{
            wchar_t buf[32]{};GetDlgItemTextW(w,IDC_VISUAL+i,buf,32);
            wchar_t* end{};*p=wcstol(buf,&end,10);ok=end!=buf&&!*end;
        }
        auto& b=Visual::bounds[i];
        if(!ok||*p<b[0]||*p>b[1]){
            wchar_t hint[128]{};
            swprintf_s(hint,L"%d ~ %d 사이의 정수를 입력하세요.",b[0],b[1]);
            SetDlgItemTextW(w,IDC_FX_ERROR,hint);
            if(msg==WM_COMMAND)SetFocus(GetDlgItem(w,IDC_VISUAL+i));
            return TRUE;
        }
        ++i;
    }
    wchar_t text[513]{};GetDlgItemTextW(w,IDC_TITLE,text,513);v.text=text;
    if(d->clip.titleOnly&&v.text.empty()&&!v.shape&&id==IDOK){
        SetDlgItemTextW(w,IDC_FX_ERROR,L"텍스트를 입력하거나 도형을 선택하세요.");SetFocus(GetDlgItem(w,IDC_TITLE));return TRUE;
    }
    d->clip.visual=std::move(v);
    SetDlgItemTextW(w,IDC_FX_ERROR,L"시작·종료 전환은 클립의 양끝에 적용됩니다.");
    if(msg==WM_COMMAND&&id==IDOK)EndDialog(w,IDOK);
    else d->listen(d->clip,id==IDC_FX_PLAY);
    return TRUE;
}
}
bool change_visual(HWND owner,HINSTANCE instance,ui::Theme theme,Layer& layer,std::function<void(const Layer&,bool)> listen){
    VisualDialog d{ui::DialogAppearance(theme),layer,std::move(listen)};
    if(DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_VISUAL),owner,visual_proc,reinterpret_cast<LPARAM>(&d))!=IDOK)return false;
    layer=std::move(d.clip);return true;
}
namespace {
struct EncodeDialog{
    ui::DialogAppearance appearance;
    AudioJob& job;
    Picture original;
    bool audio,canCopy;
};
INT_PTR CALLBACK encoding_proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_INITDIALOG)SetWindowLongPtrW(w,DWLP_USER,lp);
    auto* d=reinterpret_cast<EncodeDialog*>(GetWindowLongPtrW(w,DWLP_USER));
    if(!d)return FALSE;
    if(msg==WM_DRAWITEM)return ui::draw_button(d->appearance.core,*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
    if(msg==WM_INITDIALOG){
        d->appearance.apply(w,GetDpiForWindow(w));
        (void)ui::style_button(GetDlgItem(w,IDOK),ui::Button::primary);
        (void)ui::style_button(GetDlgItem(w,IDCANCEL),ui::Button::secondary);
        auto fill=[&](int i,int selected,std::initializer_list<const wchar_t*> items){
            for(auto text:items)if(text)SendDlgItemMessageW(w,IDC_ENCODING+i,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
            SendDlgItemMessageW(w,IDC_ENCODING+i,CB_SETCURSEL,selected,0);
        };
        fill(0,0,{L"H.264 / AVC",L"H.265 / HEVC",L"AV1",d->canCopy?L"원본 영상 복사 (무손실)":nullptr});
        fill(1,0,{L"자동 선택",L"NVIDIA NVENC",L"Intel Quick Sync",L"CPU (소프트웨어)"});
        fill(2,0,{L"원본 크기",L"480p",L"720p",L"1080p",L"1440p",L"2160p (4K)"});
        fill(3,0,{L"원본 프레임률",L"24 fps",L"25 fps",L"30 fps",L"50 fps",L"60 fps"});
        fill(4,1,{L"최고 화질",L"고화질",L"표준",L"용량 우선"});
        fill(5,0,{L"최대 속도",L"균형"});
        if(d->audio)fill(6,1,{L"AAC 320 kbps",L"AAC 256 kbps",L"AAC 192 kbps",L"AAC 128 kbps"});
        else{fill(6,0,{L"오디오 없음"});EnableWindow(GetDlgItem(w,677),FALSE);}
    }else if(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL){EndDialog(w,IDCANCEL);return TRUE;}
    else if(msg==WM_COMMAND&&LOWORD(wp)==IDOK){EndDialog(w,IDOK);return TRUE;}
    else if(msg!=WM_COMMAND||HIWORD(wp)!=CBN_SELCHANGE)return FALSE;
    auto index=[&](int i){return int(SendDlgItemMessageW(w,IDC_ENCODING+i,CB_GETCURSEL,0,0));};
    auto& e=d->job.encoding;
    constexpr int heights[]={0,480,720,1080,1440,2160},rates[]={0,24,25,30,50,60},audio[]={320,256,192,128};
    e.copy=index(0)==3;e.codec=e.copy?0:index(0);e.device=index(1);
    e.shortEdge=e.copy?0:heights[index(2)];e.fps=e.copy?0:rates[index(3)];
    e.quality=index(4);e.fast=index(5)==0;e.audio=audio[index(6)];
    for(int i=1;i<6;++i)EnableWindow(GetDlgItem(w,IDC_ENCODING+i),!e.copy);
    auto pic=e.output(d->original);
    wchar_t summary[120]{};
    swprintf_s(summary,L"%d × %d   ·   %.3g fps   ·   %.2f초",pic.width,pic.height,pic.fps,mix_duration(d->job.layers));
    SetDlgItemTextW(w,678,summary);
    SetDlgItemTextW(w,679,e.copy?L"영상은 그대로 복사하고 편집한 오디오만 인코딩합니다.":
        e.device?L"화면 비율을 유지합니다. 프레임률 변경 시 보간은 적용되지 않습니다.":L"자동 선택 순서   NVIDIA → Intel → CPU");
    return TRUE;
}
}
bool choose_encoding(HWND owner,HINSTANCE instance,ui::Theme theme,AudioJob& job){
    EncodeDialog d{ui::DialogAppearance(theme),job,{1920,1080,30,0},false,direct_video(job.layers)!=nullptr};
    for(auto& l:job.layers)if(l.picture&&!l.titleOnly){d.original=l.picture;break;}
    for(auto& l:job.layers)if(l.pcm)d.audio=true;
    return DialogBoxParamW(instance,MAKEINTRESOURCEW(IDD_ENCODING),owner,encoding_proc,reinterpret_cast<LPARAM>(&d))==IDOK;
}

} // namespace fw3::media
