#include "immich_ui.hpp"
#include "immich_ui.h"
#include <shobjidl.h>
#include <wrl/client.h>

namespace imageview::immich {
namespace {
std::wstring field(HWND dialog, int id) {
    const auto edit = GetDlgItem(dialog, id);
    const auto length = GetWindowTextLengthW(edit);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    text.resize(GetWindowTextW(edit, text.data(), length + 1));
    return text;
}

struct Dialog {
    fw3::ui::DialogAppearance appearance;
    Profile* profile = nullptr;
    Query* query = nullptr;
    const std::vector<Album>* albums = nullptr;
    size_t selected = 0;
    Credentials* credentials = nullptr;

    static INT_PTR CALLBACK procedure(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_INITDIALOG) {
            auto& self = *reinterpret_cast<Dialog*>(lp);
            SetWindowLongPtrW(window, DWLP_USER, lp);
            self.appearance.apply(window, GetDpiForWindow(window));
            const auto first = GetDlgItem(window, IDC_IMMICH_FIRST);
            const auto second = GetDlgItem(window, IDC_IMMICH_SECOND);
            const auto third = GetDlgItem(window, IDC_IMMICH_THIRD);
            if (self.albums) {
                fw3::ui::style_dialog_combo(first, self.appearance.core);
                for (const auto& album : *self.albums) SendMessageW(first, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(album.name.c_str()));
                SendMessageW(first, CB_SETCURSEL, 0, 0);
            } else {
                fw3::ui::style_dialog_field(first, self.appearance.core);
                fw3::ui::style_dialog_field(second, self.appearance.core);
                SendMessageW(first, EM_SETLIMITTEXT, self.profile ? 2048 : 512, 0);
                SendMessageW(second, EM_SETLIMITTEXT, self.profile ? 1024 : 10, 0);
                if (self.credentials) {
                    fw3::ui::style_dialog_field(third, self.appearance.core);
                    SendMessageW(first, EM_SETLIMITTEXT, 2048, 0);
                    SendMessageW(second, EM_SETLIMITTEXT, 320, 0);
                    SendMessageW(third, EM_SETLIMITTEXT, 4096, 0);
                    SendMessageW(third, EM_SETPASSWORDCHAR, L'●', 0);
                    SetWindowTextW(first, self.credentials->url.c_str());
                    SetWindowTextW(second, self.credentials->email.c_str());
                    if (!self.credentials->url.empty()) {
                        SetFocus(self.credentials->email.empty() ? second : third);
                        return FALSE;
                    }
                } else if (self.profile) {
                    SetWindowTextW(first, self.profile->url.c_str());
                    if (!self.profile->key.empty())
                        SendMessageW(second, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"비워 두면 기존 키 사용"));
                } else {
                    fw3::ui::style_dialog_field(third, self.appearance.core);
                    SendMessageW(third, EM_SETLIMITTEXT, 10, 0);
                    SetWindowTextW(first, (self.query->smart.empty() ? self.query->name : self.query->smart).c_str());
                    SetWindowTextW(second, self.query->from.c_str());
                    SetWindowTextW(third, self.query->through.c_str());
                    const auto city = GetDlgItem(window, IDC_IMMICH_CITY);
                    const auto person = GetDlgItem(window, IDC_IMMICH_PERSON);
                    fw3::ui::style_dialog_field(city, self.appearance.core);
                    fw3::ui::style_dialog_field(person, self.appearance.core);
                    SendMessageW(city, EM_SETLIMITTEXT, 120, 0);
                    SendMessageW(person, EM_SETLIMITTEXT, 120, 0);
                    SetWindowTextW(city, self.query->city.c_str());
                    SetWindowTextW(person, self.query->person.c_str());
                    CheckDlgButton(window, IDC_IMMICH_SMART, self.query->smart.empty() ? BST_UNCHECKED : BST_CHECKED);
                    CheckDlgButton(window, IDC_IMMICH_FAVORITE, self.query->favorites ? BST_CHECKED : BST_UNCHECKED);
                }
            }
            return TRUE;
        }
        auto* self = reinterpret_cast<Dialog*>(GetWindowLongPtrW(window, DWLP_USER));
        if (!self) return FALSE;
        if (msg == WM_DPICHANGED) self->appearance.apply(window, HIWORD(wp));
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            if (self->credentials) SetDlgItemTextW(window, IDC_IMMICH_THIRD, L"");
            EndDialog(window, IDCANCEL);
            return TRUE;
        }
        if (msg != WM_COMMAND || LOWORD(wp) != IDOK) return FALSE;
        try {
            if (self->credentials) {
                auto url = field(window, IDC_IMMICH_FIRST);
                auto email = field(window, IDC_IMMICH_SECOND);
                const auto passwordField = GetDlgItem(window, IDC_IMMICH_THIRD);
                const auto passwordLength = GetWindowTextLengthW(passwordField);
                if (_wcsnicmp(url.c_str(), L"https://", 8) != 0 || email.empty() || !passwordLength) {
                    SetDlgItemTextW(window, IDC_IMMICH_ERROR, L"HTTPS 서버 주소, 이메일, 비밀번호를 입력하세요.");
                    return TRUE;
                }
                self->credentials->url = std::move(url);
                self->credentials->email = std::move(email);
                auto& password = self->credentials->password;
                password.resize(static_cast<size_t>(passwordLength) + 1);
                password.resize(GetWindowTextW(passwordField, password.data(), passwordLength + 1));
                SetWindowTextW(passwordField, L"");
            } else if (self->profile) {
                auto url = field(window, IDC_IMMICH_FIRST);
                auto key = field(window, IDC_IMMICH_SECOND);
                if (url.empty() || (key.empty() && (self->profile->key.empty() || self->profile->url != url))) {
                    SetDlgItemTextW(window, IDC_IMMICH_ERROR, L"서버 주소와 해당 서버의 API 키를 입력하세요.");
                    return TRUE;
                }
                self->profile->url = std::move(url);
                if (!key.empty()) self->profile->key = std::move(key);
                SetDlgItemTextW(window, IDC_IMMICH_SECOND, L"");
            } else if (self->query) {
                auto name = field(window, IDC_IMMICH_FIRST);
                auto from = field(window, IDC_IMMICH_SECOND);
                auto through = field(window, IDC_IMMICH_THIRD);
                if ((!from.empty() && !valid_date(from)) || (!through.empty() && !valid_date(through)) ||
                    (!from.empty() && !through.empty() && from > through)) {
                    SetDlgItemTextW(window, IDC_IMMICH_ERROR, L"촬영 기간을 YYYY-MM-DD 형식으로 확인하세요.");
                    return TRUE;
                }
                const bool smart = IsDlgButtonChecked(window, IDC_IMMICH_SMART) == BST_CHECKED;
                self->query->name = smart ? L"" : name;
                self->query->smart = smart ? std::move(name) : L"";
                self->query->from = std::move(from);
                self->query->through = std::move(through);
                self->query->favorites = IsDlgButtonChecked(window, IDC_IMMICH_FAVORITE) == BST_CHECKED;
                self->query->city = field(window, IDC_IMMICH_CITY);
                self->query->person = field(window, IDC_IMMICH_PERSON);
                self->query->personId.clear();
            } else {
                const auto index = SendDlgItemMessageW(window, IDC_IMMICH_FIRST, CB_GETCURSEL, 0, 0);
                if (index == CB_ERR) return TRUE;
                self->selected = static_cast<size_t>(index);
            }
            EndDialog(window, IDOK);
        } catch (...) {
            MessageBeep(MB_ICONERROR);
        }
        return TRUE;
    }
    bool show(HWND owner, int id) {
        return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id), owner, procedure,
                               reinterpret_cast<LPARAM>(this)) == IDOK;
    }
};
}

bool edit_profile(HWND owner, fw3::ui::Theme theme, Profile& profile) {
    Dialog dialog{fw3::ui::DialogAppearance(theme), &profile};
    return dialog.show(owner, IDD_IMMICH_PROFILE);
}

bool login_dialog(HWND owner, fw3::ui::Theme theme, Credentials& credentials) {
    Dialog dialog{.appearance = fw3::ui::DialogAppearance(theme, IDC_IMMICH_ERROR), .credentials = &credentials};
    return dialog.show(owner, IDD_IMMICH_LOGIN);
}

bool edit_query(HWND owner, fw3::ui::Theme theme, Query& query) {
    Dialog dialog{fw3::ui::DialogAppearance(theme, IDC_IMMICH_ERROR), nullptr, &query};
    return dialog.show(owner, IDD_IMMICH_FILTER);
}

std::optional<size_t> choose_album(HWND owner, fw3::ui::Theme theme, const std::vector<Album>& albums) {
    Dialog dialog{fw3::ui::DialogAppearance(theme), nullptr, nullptr, &albums};
    if (albums.empty() || !dialog.show(owner, IDD_IMMICH_ALBUM)) return {};
    return dialog.selected;
}

fs::path pick_original_destination(HWND owner, const fs::path& filename) {
    struct Apartment {
        HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } apartment;
    const auto require = [](HRESULT result) {
        if (FAILED(result)) throw Error{L"원본 저장 위치를 선택할 수 없습니다."};
    };
    require(apartment.status);
    Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
    require(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    require(dialog->SetTitle(L"Immich 원본 다운로드"));
    require(dialog->SetFileName(filename.c_str()));
    const auto extension = filename.extension().native();
    if (extension.size() > 1) require(dialog->SetDefaultExtension(extension.c_str() + 1));
    FILEOPENDIALOGOPTIONS options{};
    require(dialog->GetOptions(&options));
    require(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT));
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    require(shown);
    Microsoft::WRL::ComPtr<IShellItem> item;
    require(dialog->GetResult(&item));
    PWSTR raw = nullptr;
    require(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    return fs::path(raw);
}

Worker::~Worker() {
    {
        const std::lock_guard guard(mutex);
        stopping = true;
        ++generation;
    }
    ready.notify_all();
    if (thread.joinable()) thread.join();
}

void Worker::submit(Job job, Failure failure) {
    const std::lock_guard guard(mutex);
    if (!thread.joinable()) thread = std::thread([this] { run(); });
    pending = Task{std::move(job), std::move(failure), ++generation};
    result = {};
    ready.notify_one();
}

void Worker::cancel() {
    const std::lock_guard guard(mutex);
    ++generation;
    pending.reset();
    result = {};
}

void Worker::collect() {
    Completion completion;
    {
        const std::lock_guard guard(mutex);
        completion = std::move(result);
        result = {};
    }
    if (completion) completion();
}

void Worker::run() {
    for (;;) {
        Task task;
        {
            std::unique_lock guard(mutex);
            ready.wait(guard, [&] { return stopping || pending.has_value(); });
            if (stopping) return;
            task = std::move(*pending);
            pending.reset();
        }
        const auto canceled = [&] { return generation != task.generation; };
        Completion completion;
        try { completion = task.run(canceled); }
        catch (const Error& failure) {
            completion = [fail = std::move(task.fail), message = failure.message] { fail(message); };
        } catch (...) {
            completion = [fail = std::move(task.fail)] { fail(L"Immich 작업을 완료할 수 없습니다."); };
        }
        const std::lock_guard guard(mutex);
        if (!canceled()) {
            result = std::move(completion);
            PostMessageW(owner, message, 0, 0);
        }
    }
}
}
