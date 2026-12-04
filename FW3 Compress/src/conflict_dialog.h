#include "ui.h"

constexpr int yesToAll = 302;
constexpr int noToAll = 303;
struct ConflictDialog {
    const wchar_t* message;
    ui::DialogAppearance appearance{compress_ui::saved_theme()};
};

static INT_PTR CALLBACK commonInputsDialog(HWND dialog,UINT message,WPARAM key,LPARAM data) {
    auto* options=reinterpret_cast<ConflictDialog*>(GetWindowLongPtrW(dialog,DWLP_USER));
    switch(message) {
    case WM_INITDIALOG:
        options=reinterpret_cast<ConflictDialog*>(data);
        SetWindowLongPtrW(dialog,DWLP_USER,data);
        options->appearance.apply(dialog,GetDpiForWindow(dialog));
        SetDlgItemTextW(dialog,301,options->message);
        for(const auto id:{IDYES,IDNO,IDCANCEL})
            (void)ui::style_button(GetDlgItem(dialog,id),id==IDNO?ui::Button::primary:ui::Button::secondary);
        SendMessageW(dialog,DM_SETDEFID,IDNO,0);
        SetFocus(GetDlgItem(dialog,IDNO));
        SetTimer(dialog,1,150,nullptr);
        return FALSE;
    case WM_DRAWITEM:
        if(options && ui::draw_button(options->appearance.core,*reinterpret_cast<DRAWITEMSTRUCT*>(data)))return TRUE;
        break;
    case WM_TIMER:
        if(cancelled())EndDialog(dialog,IDCANCEL);
        return TRUE;
    case WM_COMMAND:
        if(LOWORD(key)==IDYES || LOWORD(key)==IDNO || LOWORD(key)==IDCANCEL) {
            EndDialog(dialog,LOWORD(key));
            return TRUE;
        }
        break;
    case WM_CLOSE:EndDialog(dialog,IDCANCEL);return TRUE;
    }
    if(options)compress_ui::apply_dialog_dpi(options->appearance,dialog,message,key);
    return FALSE;
}

static INT_PTR CALLBACK conflictDialog(HWND dialog, UINT message, WPARAM key, LPARAM data) {
    auto* options=reinterpret_cast<ConflictDialog*>(GetWindowLongPtrW(dialog,DWLP_USER));
    switch (message) {
    case WM_INITDIALOG: {
        options=reinterpret_cast<ConflictDialog*>(data);
        SetWindowLongPtrW(dialog,DWLP_USER,data);
        options->appearance.apply(dialog,GetDpiForWindow(dialog));
        for(const auto id:{IDYES,IDNO,yesToAll,noToAll,IDCANCEL})
            (void)ui::style_button(GetDlgItem(dialog,id),id==IDYES?ui::Button::primary:ui::Button::secondary);
        SetDlgItemTextW(dialog,301,options->message);
        auto icon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));
        SendMessageW(dialog,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(icon));
        SetFocus(GetDlgItem(dialog,IDNO));
        SetForegroundWindow(dialog);
        SetTimer(dialog,1,150,nullptr);
        return FALSE;
    }
    case WM_TIMER:
        if(cancelled()) EndDialog(dialog,IDCANCEL);
        return TRUE;
    case WM_DRAWITEM: {
        if(!options) break;
        const auto& core=options->appearance.core;
        auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(data);
        if(ui::draw_button(core,item)) return TRUE;
        if(item.CtlID==300){
            RECT rect=item.rcItem;
            const auto& c=core.colors();
            ui::fill(item.hDC,rect,c.canvas);
            ui::fill(item.hDC,{rect.left,rect.bottom-core.px(1),rect.right,rect.bottom},c.line);
            auto icon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));
            int size=core.px(24);
            DrawIconEx(item.hDC,core.px(15),(rect.bottom-size)/2,icon,size,size,0,nullptr,DI_NORMAL);
            rect.left+=core.px(52);
            core.text(item.hDC,rect,L"기존 파일을 덮어쓸까요?",ui::Type::title,c.text);
            return TRUE;
        }
        break;
    }
    case WM_COMMAND:
        switch(LOWORD(key)){
        case IDYES: case IDNO: case yesToAll: case noToAll: case IDCANCEL:
            EndDialog(dialog,LOWORD(key));
            return TRUE;
        }
        break;
    case WM_CLOSE:EndDialog(dialog,IDCANCEL);return TRUE;
    }
    if(options) compress_ui::apply_dialog_dpi(options->appearance,dialog,message,key);
    return FALSE;
}
