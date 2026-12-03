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

} // namespace fw3::media
