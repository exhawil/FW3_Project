#pragma once

#include "Fw3PasswordDialog.h"
#include "Fw3Ui.hpp"

namespace fw3::ui {

// Returns IDOK, IDCANCEL or -1. The caller owns and clears the output buffer.
inline INT_PTR prompt_password(HWND owner, Theme theme, const wchar_t* title, const wchar_t* label,
                               wchar_t* output, int capacity) noexcept {
    struct Prompt {
        DialogAppearance appearance;
        const wchar_t* title;
        const wchar_t* label;
        wchar_t* output;
        int capacity;

        static INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM wp, LPARAM lp) {
            if (message == WM_INITDIALOG) {
                const auto prompt = reinterpret_cast<Prompt*>(lp);
                SetWindowLongPtrW(dialog, DWLP_USER, lp);
                SetWindowTextW(dialog, prompt->title);
                SetDlgItemTextW(dialog, FW3_IDC_PASSWORD_LABEL, prompt->label);
                SetDlgItemTextW(dialog, IDOK, L"확인");
                SetDlgItemTextW(dialog, IDCANCEL, L"취소");
                SendDlgItemMessageW(dialog, FW3_IDC_PASSWORD_EDIT, EM_SETLIMITTEXT, prompt->capacity - 1, 0);
                prompt->appearance.apply(dialog, GetDpiForWindow(dialog));
                return TRUE;
            }
            const auto prompt = reinterpret_cast<Prompt*>(GetWindowLongPtrW(dialog, DWLP_USER));
            if (message == WM_COMMAND && LOWORD(wp) == IDOK) {
                if (GetDlgItemTextW(dialog, FW3_IDC_PASSWORD_EDIT, prompt->output, prompt->capacity)) {
                    SetDlgItemTextW(dialog, FW3_IDC_PASSWORD_EDIT, L"");
                    EndDialog(dialog, IDOK);
                }
                return TRUE;
            }
            if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
                SetDlgItemTextW(dialog, FW3_IDC_PASSWORD_EDIT, L"");
                EndDialog(dialog, IDCANCEL);
                return TRUE;
            }
            if (message == WM_DPICHANGED && prompt) prompt->appearance.apply(dialog, HIWORD(wp));
            return FALSE;
        }
    };
    Prompt prompt{DialogAppearance(theme), title, label, output, capacity};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(FW3_IDD_PASSWORD), owner,
                           Prompt::procedure, reinterpret_cast<LPARAM>(&prompt));
}

} // namespace fw3::ui
