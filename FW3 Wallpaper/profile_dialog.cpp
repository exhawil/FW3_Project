#include "profiles.hpp"
#include "Fw3Ui.hpp"
#include <memory>

namespace {
struct ProfileDialog {
    HWND owner, controller;
    fw3::ui::DialogAppearance appearance;
};
void fill_profiles(HWND dialog, const wchar_t* select) {
    const auto list = GetDlgItem(dialog, 311);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    std::error_code ec;
    for (const auto& name : profiles::names(ec)) {
        const auto index = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        if (name == select) SendMessageW(list, LB_SETCURSEL, index, 0);
    }
    if (ec) MessageBoxW(dialog, L"저장한 배치 목록을 읽지 못했습니다.", L"FW3 Wallpaper", MB_ICONERROR);
    SetDlgItemTextW(dialog, 312, select);
}
INT_PTR CALLBACK profile_proc(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
    auto* state = reinterpret_cast<ProfileDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (msg == WM_INITDIALOG) {
        state = reinterpret_cast<std::unique_ptr<ProfileDialog>*>(lp)->release();
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->appearance.apply(dialog, GetDpiForWindow(dialog));
        SendDlgItemMessageW(dialog, 312, EM_SETLIMITTEXT, 48, 0);
        fill_profiles(dialog, L"");
        return TRUE;
    }
    if (msg == WM_NCDESTROY && state) {
        RemovePropW(state->owner, L"FW3.Wallpaper.Profiles");
        delete state;
        return FALSE;
    }
    if (msg == WM_CLOSE) { DestroyWindow(dialog); return TRUE; }
    if (msg != WM_COMMAND || !state) return FALSE;
    const auto command = LOWORD(wp);
    if (command == IDCANCEL) { DestroyWindow(dialog); return TRUE; }
    const auto list = GetDlgItem(dialog, 311);
    const auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
    wchar_t selected[49]{};
    if (index != LB_ERR && SendMessageW(list, LB_GETTEXTLEN, index, 0) < ARRAYSIZE(selected))
        SendMessageW(list, LB_GETTEXT, index, reinterpret_cast<LPARAM>(selected));
    if (command == 311 && HIWORD(wp) == LBN_SELCHANGE) {
        SetDlgItemTextW(dialog, 312, selected);
        return TRUE;
    }
    profiles::Request req{};
    wchar_t edit[49]{};
    GetDlgItemTextW(dialog, 312, edit, ARRAYSIZE(edit));
    if (command == 313) {
        req.action = profiles::Action::save;
        wcscpy_s(req.name, edit);
        if (SendMessageW(list, LB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(edit)) != LB_ERR &&
            MessageBoxW(dialog, L"같은 이름의 배치를 현재 구성으로 덮어쓸까요?", L"저장한 배치", MB_YESNO | MB_DEFBUTTON2) != IDYES) return TRUE;
    } else {
        if (command != IDOK && command != 314 && command != 315 && !(command == 311 && HIWORD(wp) == LBN_DBLCLK))
            return FALSE;
        if (!*selected) { MessageBoxW(dialog, L"목록에서 배치를 선택하세요.", L"저장한 배치", MB_OK); return TRUE; }
        wcscpy_s(req.name, selected);
        if (command == 314) { req.action = profiles::Action::rename; wcscpy_s(req.replacement, edit); }
        else if (command == 315) {
            req.action = profiles::Action::erase;
            if (MessageBoxW(dialog, L"선택한 배치를 삭제할까요?", L"저장한 배치", MB_YESNO | MB_DEFBUTTON2) != IDYES) return TRUE;
        } else req.action = profiles::Action::load;
    }
    const DWORD error = profiles::send(state->controller, req);
    if (error) {
        wchar_t buffer[512]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, buffer, ARRAYSIZE(buffer), nullptr);
        MessageBoxW(dialog, *buffer ? buffer : L"배치 변경에 실패했습니다.", L"저장한 배치", MB_ICONERROR);
    } else if (req.action == profiles::Action::load) DestroyWindow(dialog);
    else fill_profiles(dialog, req.action == profiles::Action::erase ? L"" : edit);
    return TRUE;
}
}
void manage_profiles(HWND owner, HWND controller, fw3::ui::Theme theme) {
    if (auto existing = static_cast<HWND>(GetPropW(owner, L"FW3.Wallpaper.Profiles"))) {
        SetForegroundWindow(existing);
        return;
    }
    auto state = std::unique_ptr<ProfileDialog>(new ProfileDialog{owner, controller, fw3::ui::DialogAppearance(theme)});
    const auto dialog = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(310), owner, profile_proc,
        reinterpret_cast<LPARAM>(&state));
    if (!dialog) return;
    SetPropW(owner, L"FW3.Wallpaper.Profiles", dialog);
    fw3::ui::prepare_window(dialog, nullptr, SW_SHOWNORMAL);
    ShowWindow(dialog, SW_SHOWNORMAL);
}
