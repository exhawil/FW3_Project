#include "Fw3DocumentUi.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <memory>

#pragma comment(lib,"comdlg32.lib")

namespace fw3::ui {

Theme system_theme() noexcept {
    DWORD light = 1;
    DWORD bytes = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    return light ? Theme::light : Theme::dark;
}

Theme read_theme(const wchar_t* settingsKey) noexcept {
    const auto value = read_setting(settingsKey, L"Theme", MAXDWORD);
    return value == MAXDWORD ? system_theme() : value ? Theme::dark : Theme::light;
}

bool write_theme(const wchar_t* settingsKey, Theme theme) noexcept {
    return write_setting(settingsKey, L"Theme", theme == Theme::dark ? 1 : 0);
}

bool choose_font_family(HWND owner,LOGFONTW& font) noexcept {
    CHOOSEFONTW chooser{sizeof(chooser)};
    chooser.hwndOwner = owner;
    chooser.lpLogFont = &font;
    chooser.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_NOSCRIPTSEL |
        CF_NOSTYLESEL | CF_NOSIZESEL | CF_NOVERTFONTS;
    return ChooseFontW(&chooser) != FALSE;
}

UnsavedChanges choose_unsaved_changes(HWND owner,const wchar_t* title,const wchar_t* prompt,
                                     const wchar_t* saveLabel) noexcept {
    constexpr int save = 100, discard = 101;
    const TASKDIALOG_BUTTON buttons[]{
        {save,saveLabel},{discard,L"저장 안 함"}
    };
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle = title;
    dialog.pszMainInstruction = prompt;
    dialog.cButtons = static_cast<UINT>(std::size(buttons));
    dialog.pButtons = buttons;
    dialog.nDefaultButton = save;
    int selected = IDCANCEL;
    if (FAILED(TaskDialogIndirect(&dialog,&selected,nullptr,nullptr))) return UnsavedChanges::cancel;
    if (selected == save) return UnsavedChanges::save;
    if (selected == discard) return UnsavedChanges::discard;
    return UnsavedChanges::cancel;
}

HWND FindReplaceDialog::show(HWND owner,bool replace) {
    if (window_) {
        if (replacing_ == replace) {
            SetActiveWindow(window_);
            return window_;
        }
        SendMessageW(window_,WM_CLOSE,0,0);
    }
    const auto flags = request_.Flags & (FR_MATCHCASE | FR_WHOLEWORD);
    request_ = {sizeof(request_)};
    request_.hwndOwner = owner;
    request_.Flags = flags | FR_DOWN | FR_HIDEUPDOWN;
    request_.lpstrFindWhat = find_.data();
    request_.lpstrReplaceWith = replace_.data();
    request_.wFindWhatLen = static_cast<WORD>(find_.size());
    request_.wReplaceWithLen = static_cast<WORD>(replace_.size());
    window_ = replace ? ReplaceTextW(&request_) : FindTextW(&request_);
    replacing_ = replace;
    return window_;
}

UINT FindReplaceDialog::notification() noexcept {
    static const auto message = RegisterWindowMessageW(FINDMSGSTRINGW);
    return message;
}

const FINDREPLACEW* FindReplaceDialog::receive(LPARAM message) noexcept {
    if (message != reinterpret_cast<LPARAM>(&request_)) return nullptr;
    if (request_.Flags & FR_DIALOGTERM) {
        window_ = nullptr;
        return nullptr;
    }
    return &request_;
}

DocumentFontStyle document_font_style(bool monospaced, bool strong) noexcept {
    if (!monospaced)
        return strong ? DocumentFontStyle{L"Segoe UI", FW_SEMIBOLD} : DocumentFontStyle{L"Segoe UI Semilight", 350};

    static constexpr wchar_t semilight[] = L"Cascadia Mono SemiLight";
    static const bool hasSemilight = [] {
        const auto dc = GetDC(nullptr);
        if (!dc) return false;
        LOGFONTW query{};
        query.lfCharSet = DEFAULT_CHARSET;
        lstrcpyW(query.lfFaceName, semilight);
        bool found = false;
        EnumFontFamiliesExW(dc, &query, [](const LOGFONTW* font, const TEXTMETRICW*, DWORD type, LPARAM data) -> int {
            if (!(type & TRUETYPE_FONTTYPE) || font->lfWeight != 350) return TRUE;
            *reinterpret_cast<bool*>(data) = true;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&found), 0);
        ReleaseDC(nullptr, dc);
        return found;
    }();
    if (!hasSemilight) return {L"Consolas", strong ? FW_BOLD : FW_NORMAL};
    return strong ? DocumentFontStyle{L"Cascadia Mono", FW_BOLD} : DocumentFontStyle{semilight, 350};
}

HFONT create_document_font(const Context& ui, bool monospaced, bool bold,
                           bool italic, bool strike, unsigned heading, int bodySize) noexcept {
    LOGFONTW font{};
    if (!GetObjectW(ui.font(), sizeof(font), &font)) return nullptr;
    const auto style = document_font_style(monospaced, bold || heading);
    lstrcpynW(font.lfFaceName, style.face, LF_FACESIZE);
    if (monospaced) font.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    int size = metrics::bodyText;
    if (heading) {
        constexpr int headingSizes[]{metrics::titleText + 4, metrics::titleText,
                                     metrics::titleText - 2, metrics::bodyText + 2,
                                     metrics::bodyText + 1, metrics::bodyText};
        size = headingSizes[heading <= 6 ? heading - 1 : 5];
    }
    font.lfHeight = -ui.px(MulDiv(size, bodySize, metrics::bodyText));
    font.lfWeight = style.weight;
    font.lfItalic = italic;
    font.lfStrikeOut = strike;
    font.lfQuality = document_font_quality;
    return CreateFontIndirectW(&font);
}

COLORREF document_color(const Context& ui, SyntaxColor color, SyntaxPalette palette) noexcept {
    const auto& c = ui.colors();
    if (ui.high_contrast()) return c.text;
    const bool dark = ui.theme() == Theme::dark;
    if (palette == SyntaxPalette::cpp) {
        switch (color) {
        case SyntaxColor::string: return dark ? RGB(125, 233, 125) : RGB(19, 111, 51);
        case SyntaxColor::number: return dark ? RGB(91, 205, 255) : RGB(0, 99, 154);
        case SyntaxColor::keyword: return dark ? RGB(255, 120, 125) : RGB(168, 39, 63);
        case SyntaxColor::type: return dark ? RGB(189, 141, 255) : RGB(106, 58, 164);
        case SyntaxColor::identifier: return dark ? RGB(255, 166, 96) : RGB(152, 73, 19);
        case SyntaxColor::punctuation: return dark ? RGB(166, 174, 183) : RGB(84, 93, 104);
        default: break;
        }
    }
    const auto mix = [](COLORREF a, COLORREF b, int weight) {
        const auto channel = [weight](int x, int y) { return (x * weight + y * (100 - weight)) / 100; };
        return RGB(channel(GetRValue(a), GetRValue(b)), channel(GetGValue(a), GetGValue(b)),
                   channel(GetBValue(a), GetBValue(b)));
    };
    switch (color) {
    case SyntaxColor::comment: return c.muted;
    case SyntaxColor::string: return c.positive;
    case SyntaxColor::number: return mix(c.accent, c.positive, 60);
    case SyntaxColor::keyword: return c.accent;
    case SyntaxColor::identifier: return mix(c.accent, c.text, 55);
    case SyntaxColor::punctuation: return mix(c.muted, c.text, 60);
    case SyntaxColor::error: return c.error;
    default: return dark ? RGB(232, 232, 232) : c.text;
    }
}

static HRESULT choose_files(HWND owner,const GUID& client,std::vector<std::filesystem::path>& paths,
                            const wchar_t* title,const wchar_t* filter,const wchar_t* pattern,bool multiple) {
    struct Apartment {
        HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    if (FAILED(apartment.result)) return apartment.result;
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    auto result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(result)) return result;
    if (title && FAILED(result = dialog->SetTitle(title))) return result;
    if (filter && pattern) {
        const COMDLG_FILTERSPEC type{filter, pattern};
        if (FAILED(result = dialog->SetFileTypes(1, &type))) return result;
    }
    FILEOPENDIALOGOPTIONS options{};
    if (FAILED(result = dialog->SetClientGuid(client)) || FAILED(result = dialog->GetOptions(&options)) ||
        FAILED(result = dialog->SetOptions(options | (multiple?FOS_ALLOWMULTISELECT:0) | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST |
                                         FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR))) return result;
    result = dialog->Show(owner);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return S_FALSE;
    if (FAILED(result)) return result;
    Microsoft::WRL::ComPtr<IShellItemArray> items;
    DWORD count{};
    if(FAILED(result=dialog->GetResults(&items))||FAILED(result=items->GetCount(&count))) return result;
    if(!count) return S_FALSE;
    std::vector<std::filesystem::path> selected;
    selected.reserve(count);
    for(DWORD i=0;i<count;++i) {
        Microsoft::WRL::ComPtr<IShellItem> item;
        if(FAILED(result=items->GetItemAt(i,&item))) return result;
        PWSTR value=nullptr;
        result=item->GetDisplayName(SIGDN_FILESYSPATH,&value);
        const std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> name(value,CoTaskMemFree);
        if(FAILED(result)) return result;
        selected.emplace_back(name.get());
    }
    paths=std::move(selected);
    return S_OK;
}

HRESULT choose_open_file(HWND owner,const GUID& client,std::filesystem::path& path,
                         const wchar_t* title,const wchar_t* filter,const wchar_t* pattern) {
    std::vector<std::filesystem::path> paths;
    const auto result=choose_files(owner,client,paths,title,filter,pattern,false);
    if(result==S_OK) path=std::move(paths.front());
    return result;
}

HRESULT choose_open_files(HWND owner,const GUID& client,std::vector<std::filesystem::path>& paths,
                          const wchar_t* title,const wchar_t* filter,const wchar_t* pattern) {
    return choose_files(owner,client,paths,title,filter,pattern,true);
}


COLORREF annotation_color(unsigned index) noexcept {
    constexpr COLORREF colors[]{RGB(255, 222, 77), RGB(96, 232, 151), RGB(255, 133, 187), RGB(102, 200, 255)};
    return colors[index % std::size(colors)];
}

std::optional<size_t> choose_number(HWND owner,Theme theme,size_t current,size_t last,
                                   const wchar_t* title,const wchar_t* label,const wchar_t* action) {
    struct Dialog {
        DialogAppearance appearance;
        size_t current, last;
        const wchar_t *title,*caption,*action;
        std::optional<size_t> answer;
        HWND label{}, edit{}, ok{}, cancel{};
        Dialog(Theme theme,size_t current,size_t last,const wchar_t* title,const wchar_t* caption,const wchar_t* action)
            : appearance(theme),current(current),last(last),title(title),caption(caption),action(action) {}

        void configure(HWND window, UINT dpi) {
            appearance.apply(window, dpi);
            const auto& ui = appearance.core;
            style_dialog_field(edit, ui);
            place(label, ui.rect(14, 12, 264, 33));
            place(edit, ui.rect(14, 37, 264, 63));
            place(ok, ui.rect(100, 77, 178, 107));
            place(cancel, ui.rect(186, 77, 264, 107));
        }

        static INT_PTR CALLBACK callback(HWND window, UINT message, WPARAM wp, LPARAM lp) {
            auto* state = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window, DWLP_USER));
            if (message == WM_INITDIALOG) {
                state = reinterpret_cast<Dialog*>(lp);
                SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
                SetWindowTextW(window,state->title);
                const auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style, INT_PTR id) {
                    return CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0,
                        window, reinterpret_cast<HMENU>(id), nullptr, nullptr);
                };
                const auto hint = std::wstring(state->caption)+L" (1–"+
                                  std::to_wstring(state->last) + L")";
                state->label = child(L"STATIC", hint.c_str(), 0, -1);
                const auto value = std::to_wstring(state->current);
                state->edit = child(L"EDIT", value.c_str(), WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL, 100);
                state->ok = child(L"BUTTON",state->action,WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK);
                state->cancel = child(L"BUTTON", L"취소", WS_TABSTOP, IDCANCEL);
                if (!state->label || !state->edit || !state->ok || !state->cancel) {
                    EndDialog(window, IDCANCEL);
                    return TRUE;
                }
                const auto dpi = GetDpiForWindow(window);
                const auto size = window_size(window, dpi, 278, 121);
                RECT parent{};
                GetWindowRect(GetParent(window), &parent);
                SetWindowPos(window, nullptr, (parent.left + parent.right - size.cx) / 2,
                             (parent.top + parent.bottom - size.cy) / 2, size.cx, size.cy,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                state->configure(window, dpi);
                SendMessageW(state->edit, EM_SETLIMITTEXT, 10, 0);
                SendMessageW(window, DM_SETDEFID, IDOK, 0);
                SetFocus(state->edit);
                SendMessageW(state->edit, EM_SETSEL, 0, -1);
                return FALSE;
            }
            if (message == WM_DPICHANGED && state) {
                apply_dpi_rect(window, *reinterpret_cast<const RECT*>(lp));
                state->configure(window, HIWORD(wp));
                return TRUE;
            }
            if (message == WM_COMMAND && state) {
                if (LOWORD(wp) == IDCANCEL) {
                    EndDialog(window, IDCANCEL);
                    return TRUE;
                }
                if (LOWORD(wp) == IDOK) {
                    wchar_t input[12]{};
                    GetWindowTextW(state->edit, input, static_cast<int>(std::size(input)));
                    wchar_t* end{};
                    const auto value = wcstoull(input, &end, 10);
                    if (end != input && !*end && value && value <= state->last) {
                        state->answer = static_cast<size_t>(value);
                        EndDialog(window, IDOK);
                    } else {
                        MessageBeep(MB_ICONWARNING);
                        SetFocus(state->edit);
                        SendMessageW(state->edit, EM_SETSEL, 0, -1);
                    }
                    return TRUE;
                }
            }
            return FALSE;
        }
    } state(theme,current,last,title,label,action);
#pragma pack(push, 2)
    struct Template {
        DLGTEMPLATE dialog;
        WORD menu{}, type{}, title{};
    };
#pragma pack(pop)
    alignas(DWORD) const Template form{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 0, 0, 130, 70}};
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &form.dialog, owner, Dialog::callback,
                            reinterpret_cast<LPARAM>(&state));
    return state.answer;
}

std::optional<size_t> choose_line_number(HWND owner,Theme theme,size_t current,size_t last,bool page) {
    return choose_number(owner,theme,current,last,page?L"페이지로 이동":L"줄 번호로 이동",
        page?L"페이지 번호":L"원본 줄 번호",L"이동");
}

namespace {
struct TableGrid {
    static constexpr int count = 8, first = 120, pitch = 27, tile = 23, margin = 10, top = 36;
    static constexpr int width = margin*2+(count-1)*pitch+tile, height = top+(count-1)*pitch+tile+margin;
    Context context;
    HWND anchor, caption{}, dialog{};
    Theme theme;
    std::array<HWND,count*count> cells{};
    int column{}, row{};

    void preview(int newColumn,int newRow) noexcept {
        column = newColumn;
        row = newRow;
        wchar_t label[36]{};
        swprintf_s(label,L"%d열 × %d행",column+1,row+1);
        SetWindowTextW(caption,label);
        for (int y = 0; y < count; ++y) for (int x = 0; x < count; ++x)
            set_tool_button_active(cells[y*count+x],x <= column && y <= row);
    }

    void confirm(int index) const noexcept { EndDialog(dialog,first+index); }

    static LRESULT CALLBACK cell_proc(HWND cell,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) noexcept {
        auto& grid = *reinterpret_cast<TableGrid*>(ref);
        const auto index = GetDlgCtrlID(cell)-first;
        if (message == WM_NCDESTROY) RemoveWindowSubclass(cell,cell_proc,id);
        if ((message == WM_MOUSEMOVE || message == WM_SETFOCUS) &&
            (grid.column != index%count || grid.row != index/count)) grid.preview(index%count,index/count);
        if (message == WM_GETDLGCODE)
            return DefSubclassProc(cell,message,wp,lp) | DLGC_WANTARROWS | (wp == VK_RETURN ? DLGC_WANTMESSAGE : 0);
        if (message == WM_KEYDOWN) {
            int x = grid.column, y = grid.row;
            switch (wp) {
            case VK_LEFT: --x; break;
            case VK_RIGHT: ++x; break;
            case VK_UP: --y; break;
            case VK_DOWN: ++y; break;
            case VK_RETURN: grid.confirm(y*count+x); return 0;
            default: return DefSubclassProc(cell,message,wp,lp);
            }
            x = std::clamp(x,0,count-1);
            y = std::clamp(y,0,count-1);
            grid.preview(x,y);
            SetFocus(grid.cells[y*count+x]);
            return 0;
        }
        return DefSubclassProc(cell,message,wp,lp);
    }

    bool configure(UINT dpi,const RECT* suggested = nullptr) noexcept {
        if (!context.update_resources(dpi,theme)) return false;
        context.apply_window_theme(dialog);
        const auto size = window_size(dialog,dpi,width,height);
        RECT reference{};
        if (suggested) reference = *suggested;
        else GetWindowRect(anchor,&reference);
        LONG left = reference.left, windowTop = suggested ? reference.top : reference.bottom;
        MONITORINFO info{sizeof(info)};
        if (GetMonitorInfoW(MonitorFromRect(&reference,MONITOR_DEFAULTTONEAREST),&info)) {
            const auto& work = info.rcWork;
            if (!suggested && windowTop+size.cy > work.bottom) windowTop = reference.top-size.cy;
            left = std::clamp(left,work.left,std::max(work.left,work.right-size.cx));
            windowTop = std::clamp(windowTop,work.top,std::max(work.top,work.bottom-size.cy));
        }
        SetWindowPos(dialog,nullptr,left,windowTop,size.cx,size.cy,SWP_NOZORDER | SWP_NOACTIVATE);
        context.set_font(caption,Type::strong);
        place(caption,context.rect(margin,7,width-margin,top-4));
        for (int index = 0; index < static_cast<int>(cells.size()); ++index) {
            const auto cell = cells[index];
            const int x = margin+(index%count)*pitch, y = top+(index/count)*pitch;
            place(cell,context.rect(x,y,x+tile,y+tile));
            (void)style_tool_button(cell,context,ToolIcon::none,ToolLabel::gridCell);
        }
        context.release_previous_fonts();
        return true;
    }

    bool create() noexcept {
        SetWindowTextW(dialog,L"표 삽입");
        SetDialogDpiChangeBehavior(dialog,DDC_DISABLE_ALL,DDC_DISABLE_ALL);
        caption = CreateWindowExW(0,WC_STATICW,L"",WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE | SS_NOPREFIX,
            0,0,0,0,dialog,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!caption) return false;
        for (int index = 0; index < static_cast<int>(cells.size()); ++index) {
            wchar_t label[36]{};
            swprintf_s(label,L"%d열 × %d행",index%count+1,index/count+1);
            const auto cell = CreateWindowExW(0,WC_BUTTONW,label,WS_CHILD | WS_VISIBLE | (index == 0 ? WS_TABSTOP : 0),
                0,0,0,0,dialog,reinterpret_cast<HMENU>(INT_PTR(first+index)),GetModuleHandleW(nullptr),nullptr);
            if (!cell || !SetWindowSubclass(cell,cell_proc,1,reinterpret_cast<DWORD_PTR>(this))) return false;
            cells[index] = cell;
        }
        if (!configure(GetDpiForWindow(dialog))) return false;
        preview(0,0);
        SetFocus(cells.front());
        return true;
    }

    static INT_PTR CALLBACK procedure(HWND window,UINT message,WPARAM wp,LPARAM lp) noexcept {
        auto* grid = reinterpret_cast<TableGrid*>(GetWindowLongPtrW(window,DWLP_USER));
        if (message == WM_INITDIALOG) {
            grid = reinterpret_cast<TableGrid*>(lp);
            grid->dialog = window;
            SetWindowLongPtrW(window,DWLP_USER,reinterpret_cast<LONG_PTR>(grid));
            if (!grid->create()) EndDialog(window,IDCANCEL);
            return FALSE;
        }
        if (!grid) return FALSE;
        if (message == WM_DPICHANGED) {
            (void)grid->configure(HIWORD(wp),reinterpret_cast<const RECT*>(lp));
            return TRUE;
        }
        if (message == WM_COMMAND) {
            const auto id = LOWORD(wp);
            if (id >= first && id < first+count*count && HIWORD(wp) == BN_CLICKED) {
                grid->confirm(id-first);
                return TRUE;
            }
            if (id == IDOK) { grid->confirm(grid->row*count+grid->column); return TRUE; }
        }
        if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            EndDialog(window,IDCANCEL);
            return TRUE;
        }
        if (message == WM_ERASEBKGND) {
            RECT area{};
            GetClientRect(window,&area);
            fill(reinterpret_cast<HDC>(wp),area,grid->context.colors().surface);
            return TRUE;
        }
        if (message == WM_CTLCOLORSTATIC)
            return reinterpret_cast<INT_PTR>(edit_colors(grid->context,reinterpret_cast<HDC>(wp)));
        return FALSE;
    }
};
}

std::optional<TableSize> choose_table_size(HWND owner,HWND anchor,Theme theme) {
#pragma pack(push, 2)
    struct Template { DLGTEMPLATE dialog; WORD menu{}, type{}, title{}; };
#pragma pack(pop)
    alignas(DWORD) const Template form{{WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | DS_MODALFRAME,
        0,0,0,0,1,1}};
    TableGrid grid{{},anchor,{}, {},theme};
    const auto picked = DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,owner,
        TableGrid::procedure,reinterpret_cast<LPARAM>(&grid));
    if (picked < TableGrid::first || picked >= TableGrid::first+TableGrid::count*TableGrid::count)
        return std::nullopt;
    const auto index = static_cast<unsigned>(picked-TableGrid::first);
    return TableSize{index%TableGrid::count+1,index/TableGrid::count+1};
}

} // namespace fw3::ui
