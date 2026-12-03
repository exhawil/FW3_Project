#include "panels.hpp"
#include "resource.h"
#include "toolbar.hpp"
#include <commctrl.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <utility>

namespace ui = fw3::ui;

namespace {
struct FilterDialog {
    FilterSettings& settings;
    bool treeMode;
    ui::DialogAppearance appearance;
    bool loading = false;
};

uint64_t ticks(const FILETIME& time) { return (uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

SYSTEMTIME shiftDay(SYSTEMTIME local, int days) {
    local.wHour = local.wMinute = local.wSecond = local.wMilliseconds = 0;
    FILETIME raw{};
    if (!SystemTimeToFileTime(&local, &raw)) return {};
    constexpr int64_t day = 864000000000;
    const auto value = static_cast<uint64_t>(static_cast<int64_t>(ticks(raw)) + days * day);
    raw = {static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
    SYSTEMTIME output{};
    FileTimeToSystemTime(&raw, &output);
    return output;
}

uint64_t localMidnight(SYSTEMTIME local, int days = 0) {
    const auto date = shiftDay(local, days);
    SYSTEMTIME utc{};
    FILETIME raw{};
    if (!TzSpecificLocalTimeToSystemTimeEx(nullptr, &date, &utc) ||
        !SystemTimeToFileTime(&utc, &raw)) return 0;
    return ticks(raw);
}

bool parseMegabytes(std::wstring_view text, std::optional<uint64_t>& result) {
    constexpr std::wstring_view space = L" \t\r\n";
    const auto start = text.find_first_not_of(space);
    result.reset();
    if (start == text.npos) return true;
    text = text.substr(start, text.find_last_not_of(space) - start + 1);
    uint64_t whole = 0, fraction = 0, divisor = 1;
    bool point = false, hasDigit = false;
    constexpr uint64_t unit = 1000000;
    constexpr uint64_t maxWhole = UINT64_MAX / unit;
    for (const auto symbol : text) {
        if (symbol == L'.' && !point) { point = true; continue; }
        if (symbol < L'0' || symbol > L'9') return false;
        const auto digit = static_cast<unsigned>(symbol - L'0');
        hasDigit = true;
        if (point) {
            if (divisor == 1000) return false;
            divisor *= 10;
            fraction = fraction * 10 + digit;
        } else {
            if (whole > (maxWhole - digit) / 10) return false;
            whole = whole * 10 + digit;
        }
    }
    if (!hasDigit) return false;
    const auto wholeBytes = whole * unit;
    const auto fractionBytes = fraction * unit / divisor;
    if (fractionBytes > UINT64_MAX - wholeBytes) return false;
    result = wholeBytes + fractionBytes;
    return true;
}

std::wstring textOf(HWND dialog, int id) {
    const auto control = GetDlgItem(dialog, id);
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(control)) + 1, L'\0');
    text.resize(GetWindowTextW(control, text.data(), static_cast<int>(text.size())));
    return text;
}

std::optional<SYSTEMTIME> pickupDate(HWND dialog, int id) {
    SYSTEMTIME date{};
    if (DateTime_GetSystemtime(GetDlgItem(dialog, id), &date) == GDT_VALID) return date;
    return std::nullopt;
}

void setDate(HWND dialog, int id, const std::optional<SYSTEMTIME>& date) {
    const auto control = GetDlgItem(dialog, id);
    SYSTEMTIME today{};
    GetLocalTime(&today);
    DateTime_SetSystemtime(control, GDT_VALID, date ? &*date : &today);
}

void addChoices(HWND dialog, int id, std::initializer_list<const wchar_t*> choices) {
    const auto combo = GetDlgItem(dialog, id);
    for (auto text : choices) ComboBox_AddString(combo, text);
}

void updateSizeFields(HWND dialog, bool treeMode) {
    const auto foldersOnly = ComboBox_GetCurSel(GetDlgItem(dialog, ID_FILTER_KIND)) == int(ntfs::ItemKind::Folders);
    for (const int id : {ID_FILTER_MIN, ID_FILTER_MAX})
        EnableWindow(GetDlgItem(dialog, id), treeMode || !foldersOnly);
}

void loadSettings(HWND dialog, FilterDialog& context, const FilterSettings& settings) {
    context.loading = true;
    ComboBox_SetCurSel(GetDlgItem(dialog, ID_FILTER_KIND), int(context.treeMode ? ntfs::ItemKind::Folders : settings.kind));
    ComboBox_SetCurSel(GetDlgItem(dialog, ID_FILTER_DATE_FIELD), int(settings.dateField));
    ComboBox_SetCurSel(GetDlgItem(dialog, ID_FILTER_PERIOD), int(settings.period));
    SetDlgItemTextW(dialog, ID_FILTER_MIN, settings.minimum.c_str());
    SetDlgItemTextW(dialog, ID_FILTER_MAX, settings.maximum.c_str());
    setDate(dialog, ID_FILTER_FROM, settings.from);
    setDate(dialog, ID_FILTER_TO, settings.to);
    CheckDlgButton(dialog, ID_FILTER_USE_FROM, settings.from ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, ID_FILTER_USE_TO, settings.to ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemTextW(dialog, ID_FILTER_ERROR, L"");
    updateSizeFields(dialog, context.treeMode);
    context.loading = false;
}

const wchar_t* validate(const FilterSettings& settings) {
    if (settings.kind != ntfs::ItemKind::Folders) {
        std::optional<uint64_t> minimum, maximum;
        if (!parseMegabytes(settings.minimum, minimum) || !parseMegabytes(settings.maximum, maximum))
            return L"크기는 소수점 이하 세 자리까지 입력할 수 있습니다.";
        if (minimum && maximum && *minimum > *maximum)
            return L"최대 크기는 최소 크기 이상이어야 합니다.";
    }
    if (settings.period == DatePeriod::Custom) {
        if (!settings.from && !settings.to) return L"시작일 또는 종료일을 선택하세요.";
        const auto from = settings.from ? localMidnight(*settings.from) : 0;
        const auto until = settings.to ? localMidnight(*settings.to, 1) : 0;
        if ((settings.from && !from) || (settings.to && !until)) return L"이 날짜는 사용할 수 없습니다.";
        if (from && until && from >= until) return L"종료일은 시작일과 같거나 이후여야 합니다.";
    }
    return nullptr;
}

INT_PTR CALLBACK filterProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        auto& context = *reinterpret_cast<FilterDialog*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        context.appearance.apply(dialog, GetDpiForWindow(dialog));
        toolbar::attach(GetDlgItem(dialog, IDOK), toolbar::Glyph::Apply, context.appearance.core);
        for (const int id : {IDCANCEL, ID_FILTER_RESET})
            toolbar::attach(GetDlgItem(dialog, id), toolbar::Glyph::Plain, context.appearance.core);
        for (const int id : {ID_FILTER_USE_FROM, ID_FILTER_USE_TO})
            toolbar::attach(GetDlgItem(dialog, id), toolbar::Glyph::Switch, context.appearance.core);
        addChoices(dialog, ID_FILTER_KIND, {L"전체 항목", L"파일만", L"폴더만"});
        addChoices(dialog, ID_FILTER_DATE_FIELD, {L"수정 날짜", L"생성 날짜"});
        addChoices(dialog, ID_FILTER_PERIOD, {L"전체 기간", L"오늘", L"최근 7일", L"최근 30일", L"직접 지정"});
        for (const int id : {ID_FILTER_MIN, ID_FILTER_MAX}) Edit_LimitText(GetDlgItem(dialog, id), 24);
        Edit_SetCueBannerTextFocused(GetDlgItem(dialog, ID_FILTER_MIN), L"제한 없음", TRUE);
        Edit_SetCueBannerTextFocused(GetDlgItem(dialog, ID_FILTER_MAX), L"제한 없음", TRUE);
        if (context.treeMode) {
            SetWindowTextW(dialog, L"FW3 Search · 폴더 트리 필터");
            EnableWindow(GetDlgItem(dialog, ID_FILTER_KIND), FALSE);
            SetDlgItemTextW(dialog, ID_FILTER_SIZE_LABEL, L"폴더 전체 크기 (MB)");
        }
        loadSettings(dialog, context, context.settings);
        return TRUE;
    }
    auto* context = reinterpret_cast<FilterDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_NOTIFY && context && !context->loading) {
        const auto& notice = *reinterpret_cast<NMHDR*>(lParam);
        if (notice.code == DTN_DATETIMECHANGE && (notice.idFrom == ID_FILTER_FROM || notice.idFrom == ID_FILTER_TO)) {
            const int checkbox = notice.idFrom == ID_FILTER_FROM ? ID_FILTER_USE_FROM : ID_FILTER_USE_TO;
            CheckDlgButton(dialog, checkbox, BST_CHECKED);
            ComboBox_SetCurSel(GetDlgItem(dialog, ID_FILTER_PERIOD), int(DatePeriod::Custom));
            return TRUE;
        }
    }
    if (message == WM_COMMAND && context) {
        switch (LOWORD(wParam)) {
        case ID_FILTER_KIND:
            if (HIWORD(wParam) == CBN_SELCHANGE) updateSizeFields(dialog, context->treeMode);
            return TRUE;
        case ID_FILTER_PERIOD:
            if (HIWORD(wParam) == CBN_SELCHANGE &&
                ComboBox_GetCurSel(GetDlgItem(dialog, ID_FILTER_PERIOD)) == int(DatePeriod::Custom) &&
                !IsDlgButtonChecked(dialog, ID_FILTER_USE_FROM) && !IsDlgButtonChecked(dialog, ID_FILTER_USE_TO)) {
                CheckDlgButton(dialog, ID_FILTER_USE_FROM, BST_CHECKED);
                CheckDlgButton(dialog, ID_FILTER_USE_TO, BST_CHECKED);
            }
            return TRUE;
        case ID_FILTER_USE_FROM: case ID_FILTER_USE_TO:
            if (HIWORD(wParam) == BN_CLICKED) {
                const bool enabled = IsDlgButtonChecked(dialog, ID_FILTER_USE_FROM) ||
                    IsDlgButtonChecked(dialog, ID_FILTER_USE_TO);
                ComboBox_SetCurSel(GetDlgItem(dialog, ID_FILTER_PERIOD), int(enabled ? DatePeriod::Custom : DatePeriod::Any));
            }
            return TRUE;
        case ID_FILTER_RESET:
            loadSettings(dialog, *context, {});
            return TRUE;
        case IDCANCEL:
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        case IDOK: {
            FilterSettings candidate;
            if (!context->treeMode)
                candidate.kind = static_cast<ntfs::ItemKind>(ComboBox_GetCurSel(GetDlgItem(dialog, ID_FILTER_KIND)));
            candidate.dateField = static_cast<ntfs::DateField>(ComboBox_GetCurSel(GetDlgItem(dialog, ID_FILTER_DATE_FIELD)));
            candidate.period = static_cast<DatePeriod>(ComboBox_GetCurSel(GetDlgItem(dialog, ID_FILTER_PERIOD)));
            if (IsDlgButtonChecked(dialog, ID_FILTER_USE_FROM)) candidate.from = pickupDate(dialog, ID_FILTER_FROM);
            if (IsDlgButtonChecked(dialog, ID_FILTER_USE_TO)) candidate.to = pickupDate(dialog, ID_FILTER_TO);
            candidate.minimum = textOf(dialog, ID_FILTER_MIN);
            candidate.maximum = textOf(dialog, ID_FILTER_MAX);
            if (const auto error = validate(candidate)) SetDlgItemTextW(dialog, ID_FILTER_ERROR, error);
            else {
                context->settings = std::move(candidate);
                EndDialog(dialog, IDOK);
            }
            return TRUE;
        }
        }
    }
    if (context) {
        if (message == WM_DPICHANGED || message == WM_SETTINGCHANGE || message == WM_SYSCOLORCHANGE)
            context->appearance.apply(dialog, message == WM_DPICHANGED ? HIWORD(wParam) : GetDpiForWindow(dialog));
    }
    return FALSE;
}

constexpr int appearanceIds[] = {ID_TREE_LINES, ID_TREE_STRIPES, ID_TREE_GUIDES, ID_TREE_BARS,
    ID_SIZE_COLORS, ID_SIZE_COMPACT};
constexpr bool ViewOptions::* appearanceMembers[] = {
    &ViewOptions::lines, &ViewOptions::stripes, &ViewOptions::guides, &ViewOptions::bars,
    &ViewOptions::sizeColors, &ViewOptions::compactSize
};

struct OptionsDialog {
    ViewOptions& settings;
    ui::DialogAppearance appearance;
    std::vector<std::wstring>& excluded;
    std::vector<std::wstring> draft;
};

void showExclusions(HWND dialog, const OptionsDialog& options, int selected) {
    const auto list = GetDlgItem(dialog, ID_EXCLUDED_FOLDERS);
    ListBox_ResetContent(list);
    LONG width = 0;
    const auto dc = GetDC(list);
    const auto oldFont = dc ? SelectObject(dc, options.appearance.core.font()) : nullptr;
    for (const auto& path : options.draft) {
        ListBox_AddString(list, path.c_str());
        SIZE size{};
        if (dc && GetTextExtentPoint32W(dc, path.c_str(), static_cast<int>(path.size()), &size))
            width = std::max(width, size.cx);
    }
    if (dc) {
        SelectObject(dc, oldFont);
        ReleaseDC(list, dc);
    }
    ListBox_SetHorizontalExtent(list, width + options.appearance.core.px(ui::space::sm));
    ListBox_SetCurSel(list, selected);
    EnableWindow(GetDlgItem(dialog, ID_EXCLUDED_REMOVE), selected >= 0);
}

void addExclusion(HWND dialog, OptionsDialog& options) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> picker;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker)))) return;
    FILEOPENDIALOGOPTIONS flags{};
    if (FAILED(picker->GetOptions(&flags)) || FAILED(picker->SetOptions(flags |
        FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_DONTADDTORECENT))) return;
    picker->SetTitle(L"검색에서 제외할 폴더 선택");
    if (FAILED(picker->Show(dialog))) return;
    ComPtr<IShellItem> selected;
    PWSTR name = nullptr;
    if (FAILED(picker->GetResult(&selected)) || FAILED(selected->GetDisplayName(SIGDN_FILESYSPATH, &name))) return;
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(name, CoTaskMemFree);
    auto normalized = ntfs::excludePath(path.get());
    if (normalized.empty()) return;
    const auto found = std::find_if(options.draft.begin(), options.draft.end(), [&](const auto& other) {
        return CompareStringOrdinal(other.c_str(), -1, normalized.c_str(), -1, TRUE) == CSTR_EQUAL;
    });
    const int index = static_cast<int>(found - options.draft.begin());
    if (found == options.draft.end()) options.draft.push_back(std::move(normalized));
    showExclusions(dialog, options, index);
}

INT_PTR CALLBACK displayProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(dialog, DWLP_USER, lParam);
        auto& context = *reinterpret_cast<OptionsDialog*>(lParam);
        auto& settings = context.settings;
        context.appearance.apply(dialog, GetDpiForWindow(dialog));
        for (size_t i = 0; i < ARRAYSIZE(appearanceIds); ++i) {
            const auto button = GetDlgItem(dialog, appearanceIds[i]);
            Button_SetCheck(button, settings.*appearanceMembers[i] ? BST_CHECKED : BST_UNCHECKED);
            toolbar::attach(button, toolbar::Glyph::Switch, context.appearance.core);
        }
        addChoices(dialog, ID_VIEW_THEME, {L"밝은 테마", L"어두운 테마"});
        ComboBox_SetCurSel(GetDlgItem(dialog, ID_VIEW_THEME), settings.theme == ui::Theme::dark ? 1 : 0);
        toolbar::attach(GetDlgItem(dialog, IDOK), toolbar::Glyph::Apply, context.appearance.core);
        toolbar::attach(GetDlgItem(dialog, IDCANCEL), toolbar::Glyph::Plain, context.appearance.core);
        toolbar::attach(GetDlgItem(dialog, ID_EXCLUDED_ADD), toolbar::Glyph::Plain, context.appearance.core);
        toolbar::attach(GetDlgItem(dialog, ID_EXCLUDED_REMOVE), toolbar::Glyph::Plain, context.appearance.core);
        showExclusions(dialog, context, -1);
        return TRUE;
    }
    auto* context = reinterpret_cast<OptionsDialog*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!context) return FALSE;
    if (message == WM_COMMAND) {
        switch (LOWORD(wParam)) {
        case ID_EXCLUDED_ADD:
            addExclusion(dialog, *context);
            return TRUE;
        case ID_EXCLUDED_REMOVE: {
            const int selected = ListBox_GetCurSel(GetDlgItem(dialog, ID_EXCLUDED_FOLDERS));
            if (selected >= 0 && selected < static_cast<int>(context->draft.size())) {
                context->draft.erase(context->draft.begin() + selected);
                showExclusions(dialog, *context, std::min(selected, static_cast<int>(context->draft.size()) - 1));
            }
            return TRUE;
        }
        case ID_EXCLUDED_FOLDERS:
            if (HIWORD(wParam) == LBN_SELCHANGE)
                EnableWindow(GetDlgItem(dialog, ID_EXCLUDED_REMOVE),
                    ListBox_GetCurSel(GetDlgItem(dialog, ID_EXCLUDED_FOLDERS)) >= 0);
            return TRUE;
        case IDOK: {
            auto& settings = context->settings;
            for (size_t i = 0; i < ARRAYSIZE(appearanceIds); ++i)
                settings.*appearanceMembers[i] = IsDlgButtonChecked(dialog, appearanceIds[i]) == BST_CHECKED;
            settings.theme = ComboBox_GetCurSel(GetDlgItem(dialog, ID_VIEW_THEME)) == 1 ? ui::Theme::dark : ui::Theme::light;
            context->excluded = std::move(context->draft);
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
    }
    if (message == WM_DPICHANGED || message == WM_SETTINGCHANGE || message == WM_SYSCOLORCHANGE)
        context->appearance.apply(dialog, message == WM_DPICHANGED ? HIWORD(wParam) : GetDpiForWindow(dialog));
    return FALSE;
}
}

ntfs::Filter compileFilter(std::wstring query, const FilterSettings& settings, std::wstring_view extensions) {
    auto filter = ntfs::makeFilter(std::move(query), settings.kind, extensions);
    if (settings.kind != ntfs::ItemKind::Folders) {
        parseMegabytes(settings.minimum, filter.minSize);
        parseMegabytes(settings.maximum, filter.maxSize);
    }
    if (settings.period == DatePeriod::Any) return filter;
    filter.dateField = settings.dateField;
    if (settings.period == DatePeriod::Custom) {
        if (settings.from) filter.dateFrom = localMidnight(*settings.from);
        if (settings.to) filter.dateUntil = localMidnight(*settings.to, 1);
    } else {
        SYSTEMTIME today{};
        GetLocalTime(&today);
        const int days = settings.period == DatePeriod::Last7 ? 7 : settings.period == DatePeriod::Last30 ? 30 : 1;
        filter.dateFrom = localMidnight(today, 1 - days);
        filter.dateUntil = localMidnight(today, 1);
    }
    return filter;
}

bool editViewOptions(HWND owner, ViewOptions& settings, std::vector<std::wstring>& excluded) {
    OptionsDialog context{settings, ui::DialogAppearance(settings.theme), excluded, excluded};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_DISPLAY), owner,
        displayProc, reinterpret_cast<LPARAM>(&context)) == IDOK;
}
bool editFilters(HWND owner, FilterSettings& settings, bool treeMode, ui::Theme theme) {
    FilterDialog context{settings, treeMode, ui::DialogAppearance(theme, ID_FILTER_ERROR)};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FILTERS), owner,
        filterProc, reinterpret_cast<LPARAM>(&context)) == IDOK;
}
