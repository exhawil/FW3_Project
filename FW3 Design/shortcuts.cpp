#include "shortcuts.hpp"
#include "resource.h"

#include <algorithm>
#include <cwchar>
#include <vector>

namespace fw3::design {
namespace {
constexpr wchar_t section[] = L"Shortcuts";

WORD hotkey(const ACCEL& a) {
    return MAKEWORD(a.key, ((a.fVirt & FSHIFT) ? HOTKEYF_SHIFT : 0) |
        ((a.fVirt & FCONTROL) ? HOTKEYF_CONTROL : 0) | ((a.fVirt & FALT) ? HOTKEYF_ALT : 0));
}

bool reserved(WORD key) {
    const auto code = LOBYTE(key), mods = HIBYTE(key);
    if (code == VK_OEM_3 && mods == HOTKEYF_SHIFT) return true;
    if (!code || code <= VK_XBUTTON2 || (mods & ~(HOTKEYF_CONTROL | HOTKEYF_SHIFT | HOTKEYF_ALT))) return true;
    if (code == VK_F1 || code == VK_F2 || code == VK_F6 || code == VK_F10 || code == VK_F11 ||
        code == VK_ESCAPE || code == VK_TAB || code == VK_RETURN || code == VK_BACK ||
        code == VK_SPACE || code == VK_DELETE || code == VK_LWIN || code == VK_RWIN ||
        code == VK_SNAPSHOT || code == VK_APPS || (code >= VK_LEFT && code <= VK_DOWN)) return true;
    if ((mods & HOTKEYF_ALT) && (code == VK_F4 || code == VK_ESCAPE)) return true;
    if (code == VK_INSERT && mods) return true;
    if (mods == HOTKEYF_CONTROL) {
        constexpr std::string_view common = "ACFNOPSVXYZ";
        if (common.find(static_cast<char>(code)) != common.npos) return true;
    }
    return mods == (HOTKEYF_CONTROL | HOTKEYF_SHIFT) && (code == 'C' || code == 'N' || code == 'S' ||
        code == 'V' || code == 'Z');
}

std::wstring key_name(WORD key) {
    if (!key) return {};
    std::wstring name;
    const auto mods = HIBYTE(key);
    if (mods & HOTKEYF_CONTROL) name += L"Ctrl+";
    if (mods & HOTKEYF_SHIFT) name += L"Shift+";
    if (mods & HOTKEYF_ALT) name += L"Alt+";
    const auto code = LOBYTE(key);
    auto sc = MapVirtualKeyW(code, MAPVK_VK_TO_VSC_EX);
    const LONG mapped = static_cast<LONG>((sc & 255) << 16 | (sc > 255 ? 1u << 24 : 0));
    wchar_t text[64]{};
    if (GetKeyNameTextW(mapped, text, ARRAYSIZE(text))) return name + text;
    return name + std::to_wstring(code);
}
}

Shortcuts::~Shortcuts() { if (table_) DestroyAcceleratorTable(table_); }

void Shortcuts::load(std::filesystem::path settings, std::span<const ACCEL> defaults) {
    path_ = std::move(settings);
    defaults_ = defaults;
    Bindings values;
    if (!path_.empty()) {
        wchar_t buffer[8192]{};
        const auto used = GetPrivateProfileSectionW(section, buffer, ARRAYSIZE(buffer), path_.c_str());
        if (used < ARRAYSIZE(buffer) - 2) {
            for (const auto* item = buffer; *item; item += std::wcslen(item) + 1) {
                wchar_t* split{};
                const auto command = std::wcstoul(item, &split, 10);
                if (split == item || *split != L'=' || command < 200 || command >= 2000) continue;
                const auto* start = split + 1;
                const auto key = std::wcstoul(start, &split, 10);
                if (split == start || *split || !key || key > 0xffff || reserved(static_cast<WORD>(key))) continue;
                const auto id = static_cast<WORD>(command);
                const auto chord = static_cast<WORD>(key);
                values[id] = chord;
            }
            for (;;) {
                const auto invalid = std::ranges::find_if(values, [&](const auto& row) {
                    return conflict(row.first, row.second, values);
                });
                if (invalid == values.end()) break;
                values.erase(invalid);
            }
        }
    }
    replace(std::move(values), false);
}

bool Shortcuts::conflict(WORD command, WORD key, const Bindings& bindings) const {
    for (const auto& [other, bound] : bindings)
        if (other != command && bound == key) return true;
    return std::ranges::any_of(defaults_, [&](const ACCEL& a) {
        return a.cmd != command && hotkey(a) == key && (reserved(key) || !bindings.contains(a.cmd));
    });
}

WORD Shortcuts::active(WORD command, const Bindings& bindings) const {
    if (const auto found = bindings.find(command); found != bindings.end()) return found->second;
    const auto row = std::ranges::find(defaults_, command, &ACCEL::cmd);
    return row == defaults_.end() ? 0 : hotkey(*row);
}

bool Shortcuts::replace(Bindings bindings, bool save) {
    std::vector<ACCEL> keys;
    for (const auto& key : defaults_)
        if (reserved(hotkey(key)) || !bindings.contains(key.cmd)) keys.push_back(key);
    for (const auto& [id, key] : bindings) {
        const auto mods = HIBYTE(key);
        const auto flags = FVIRTKEY | ((mods & HOTKEYF_SHIFT) ? FSHIFT : 0) |
            ((mods & HOTKEYF_CONTROL) ? FCONTROL : 0) | ((mods & HOTKEYF_ALT) ? FALT : 0);
        keys.push_back({static_cast<BYTE>(flags), LOBYTE(key), id});
    }
    const auto table = CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()));
    if (!table) return false;
    if (save && !path_.empty()) {
        std::wstring values;
        for (const auto& [id, key] : bindings) {
            values += std::to_wstring(id) + L"=" + std::to_wstring(key);
            values.push_back(L'\0');
        }
        values.push_back(L'\0');
        if (!WritePrivateProfileSectionW(section, values.c_str(), path_.c_str())) {
            DestroyAcceleratorTable(table);
            return false;
        }
    }
    if (table_) DestroyAcceleratorTable(table_);
    table_ = table;
    custom_ = std::move(bindings);
    return true;
}

bool Shortcuts::translate(HWND owner, MSG& msg) const {
    return table_ && TranslateAcceleratorW(owner, table_, &msg) != 0;
}

std::wstring Shortcuts::label(WORD command) const { return key_name(active(command, custom_)); }

struct Shortcuts::Editor {
    Shortcuts& shortcuts;
    std::span<const ShortcutCommand> commands;
    ui::DialogAppearance appearance;
    Bindings changes;

    void refresh(HWND dialog, int selected) const {
        const auto list = GetDlgItem(dialog, IDC_SHORTCUT_LIST);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        for (const auto& row : commands) {
            auto label = row.label;
            if (const auto key = shortcuts.active(row.id, changes)) label += L"    " + key_name(key);
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
        SendMessageW(list, LB_SETCURSEL, selected, 0);
        set_current(dialog, selected);
    }

    void set_current(HWND dialog, int row) const {
        const auto key = shortcuts.active(commands[row].id, changes);
        SendDlgItemMessageW(dialog, IDC_SHORTCUT_KEY, HKM_SETHOTKEY, key, 0);
        SetDlgItemTextW(dialog, IDC_ERROR, key && reserved(key)
            ? L"기본 단축키가 보호됩니다. 다른 키를 추가할 수 있습니다." : L"");
    }

    static INT_PTR CALLBACK process(HWND dialog, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Editor*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<Editor*>(lp);
            SetWindowLongPtrW(dialog, DWLP_USER, lp);
            self->appearance.apply(dialog, GetDpiForWindow(dialog));
            self->refresh(dialog, 0);
            return TRUE;
        }
        if (!self || msg != WM_COMMAND) return FALSE;
        const auto row = static_cast<int>(SendDlgItemMessageW(dialog, IDC_SHORTCUT_LIST, LB_GETCURSEL, 0, 0));
        const int action = LOWORD(wp);
        if (action == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
        if (action == IDOK) {
            if (self->shortcuts.replace(self->changes, true)) EndDialog(dialog, IDOK);
            else SetDlgItemTextW(dialog, IDC_ERROR, L"단축키 설정을 저장할 수 없습니다.");
            return TRUE;
        }
        if (row < 0) return FALSE;
        if (action == IDC_SHORTCUT_LIST && HIWORD(wp) == LBN_SELCHANGE) {
            self->set_current(dialog, row);
            return TRUE;
        }
        const auto id = self->commands[row].id;
        if (action == IDC_SHORTCUT_DEFAULT) {
            auto restored = self->changes;
            restored.erase(id);
            const auto fallback = self->shortcuts.active(id, restored);
            if (fallback && self->shortcuts.conflict(id, fallback, restored)) {
                SetDlgItemTextW(dialog, IDC_ERROR, L"이 기본 단축키를 다른 명령이 사용 중입니다.");
                return TRUE;
            }
            self->changes = std::move(restored);
            self->refresh(dialog, row);
            return TRUE;
        }
        if (action != IDC_SHORTCUT_ASSIGN) return FALSE;
        const auto raw = static_cast<WORD>(SendDlgItemMessageW(dialog, IDC_SHORTCUT_KEY, HKM_GETHOTKEY, 0, 0));
        const auto key = static_cast<WORD>(raw & ~MAKEWORD(0, HOTKEYF_EXT));
        if (reserved(key)) SetDlgItemTextW(dialog, IDC_ERROR, L"시스템 또는 기본 편집용 단축키는 지정할 수 없습니다.");
        else if (self->shortcuts.conflict(id, key, self->changes))
            SetDlgItemTextW(dialog, IDC_ERROR, L"다른 명령이 이미 사용하는 단축키입니다.");
        else {
            self->changes[id] = key;
            self->refresh(dialog, row);
        }
        return TRUE;
    }
};

void Shortcuts::edit(HWND owner, HINSTANCE instance, ui::Theme theme, std::span<const ShortcutCommand> commands) {
    if (commands.empty()) return;
    Editor editor{*this, commands, ui::DialogAppearance(theme, IDC_ERROR), custom_};
    DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_SHORTCUTS), owner, Editor::process,
                    reinterpret_cast<LPARAM>(&editor));
}
}
