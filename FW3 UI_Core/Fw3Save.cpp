#include "Fw3Save.hpp"
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "uuid.lib")

namespace fw3::ui {
namespace {
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

struct Preferences {
    const wchar_t* key;
    DWORD number(const wchar_t* name, DWORD fallback) const noexcept {
        return read_setting(key, name, fallback);
    }
    bool set_number(const wchar_t* name, DWORD value) const noexcept {
        return write_setting(key, name, value);
    }
    fs::path folder() const {
        if (!key) return {};
        std::wstring value(32768, L'\0');
        if (!read_setting_text(key, L"Folder", value.data(), static_cast<DWORD>(value.size() * sizeof(wchar_t))))
            return {};
        return fs::path(value.c_str());
    }
};

void option_name(wchar_t (&name)[48], DWORD format, DWORD option) noexcept {
    swprintf_s(name, L"Format%lu.Option%lu", format, option);
}

struct Apartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

struct Controls {
    static constexpr DWORD scaleCombo = 998, interpolationCombo = 999;
    struct Option { DWORD group, combo; };
    std::vector<std::vector<Option>> formats;
    bool hasScale = false;

    HRESULT build(IFileDialogCustomize& dialog, const SaveDialogConfig& config, const Preferences& prefs) {
        DWORD nextId = 1000;
        formats.resize(config.formats.size());
        for (size_t i = 0; i < config.formats.size(); ++i) {
            const auto& format = config.formats[i];
            for (const auto& option : format.options) {
                const Option control{nextId++, nextId++};
                auto hr = dialog.StartVisualGroup(control.group, option.label);
                if (SUCCEEDED(hr)) hr = dialog.AddComboBox(control.combo);
                for (const auto& choice : option.choices) {
                    if (FAILED(hr)) return hr;
                    hr = dialog.AddControlItem(control.combo, choice.value, choice.label);
                }
                if (SUCCEEDED(hr)) hr = dialog.EndVisualGroup();
                if (FAILED(hr)) return hr;

                wchar_t key[48];
                option_name(key, format.id, option.id);
                auto chosen = prefs.number(key, option.defaultValue);
                if (std::none_of(option.choices.begin(), option.choices.end(),
                                 [&](const SaveChoice& choice) { return choice.value == chosen; }))
                    chosen = option.defaultValue;
                hr = dialog.SetSelectedControlItem(control.combo, chosen);
                if (FAILED(hr)) return hr;
                formats[i].push_back(control);
            }
        }
        if (config.originalSize.cx <= 0 || config.originalSize.cy <= 0) return S_OK;
        auto hr = dialog.StartVisualGroup(nextId, L"저장 크기 (원본 비율 유지)");
        if (SUCCEEDED(hr)) hr = dialog.AddComboBox(scaleCombo);
        constexpr DWORD presets[]{10, 25, 50, 75, 100, 125, 150, 200, 300, 400};
        const auto lastScale = prefs.number(L"Scale", 100);
        DWORD selectedScale = 0;
        for (const auto percent : presets) {
            if (FAILED(hr)) return hr;
            const auto size = scaled_save_size(config.originalSize, percent);
            if (size.cx > 65535 || size.cy > 65535 || uint64_t(size.cx) * size.cy > 120000000) continue;
            wchar_t label[64]{};
            swprintf_s(label, L"%lu%% · %ld × %ld", percent, size.cx, size.cy);
            hr = dialog.AddControlItem(scaleCombo, percent, label);
            if (!selectedScale || (percent == 100 && selectedScale != lastScale) || percent == lastScale)
                selectedScale = percent;
        }
        if (SUCCEEDED(hr)) hr = dialog.EndVisualGroup();
        if (SUCCEEDED(hr)) hr = dialog.SetSelectedControlItem(scaleCombo, selectedScale);
        if (SUCCEEDED(hr)) hr = dialog.StartVisualGroup(nextId + 1, L"크기 조정 보간");
        if (SUCCEEDED(hr)) hr = dialog.AddComboBox(interpolationCombo);
        constexpr SaveChoice interpolations[]{
            {0, L"자동"}, {1, L"최근접 (픽셀 유지)"}, {2, L"선형"},
            {3, L"고품질 큐빅"}, {4, L"영역 평균"}, {5, L"AMD FSR 1"},
            {6, L"ArtCNN 2배"}, {7, L"SPANV2 4배"}};
        const auto maxInterpolation = static_cast<DWORD>(
            config.acceleratedResize ? SaveInterpolation::spanv2 : SaveInterpolation::area);
        for (const auto& choice : interpolations) {
            if (FAILED(hr)) return hr;
            if (choice.value > maxInterpolation) break;
            hr = dialog.AddControlItem(interpolationCombo, choice.value, choice.label);
        }
        if (SUCCEEDED(hr)) hr = dialog.EndVisualGroup();
        const auto interpolation = prefs.number(L"Interpolation", 0);
        if (SUCCEEDED(hr)) hr = dialog.SetSelectedControlItem(interpolationCombo,
            interpolation <= maxInterpolation ? interpolation : 0);
        hasScale = SUCCEEDED(hr);
        return hr;
    }

    HRESULT select(IFileDialogCustomize& dialog, size_t index) const noexcept {
        for (size_t i = 0; i < formats.size(); ++i) {
            const auto state = i == index ? CDCS_ENABLEDVISIBLE : CDCS_INACTIVE;
            for (const auto& option : formats[i]) {
                auto hr = dialog.SetControlState(option.combo, state);
                if (SUCCEEDED(hr)) hr = dialog.SetControlState(option.group, state);
                if (FAILED(hr)) return hr;
            }
        }
        return S_OK;
    }
};

class SaveEvents final : public IFileDialogEvents {
    ULONG refs = 1;
    IFileDialogCustomize& customize;
    const Controls& controls;
    const SaveDialogConfig& config;
public:
    SaveEvents(IFileDialogCustomize& customize, const Controls& controls, const SaveDialogConfig& config)
        : customize(customize), controls(controls), config(config) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(IFileDialogEvents)) return E_NOINTERFACE;
        *object = static_cast<IFileDialogEvents*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --refs;
        if (!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog* dialog) override {
        UINT type = 0;
        ComPtr<IShellItem> item;
        PWSTR value = nullptr;
        if (FAILED(dialog->GetFileTypeIndex(&type)) || type == 0 || type > config.formats.size() ||
            FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &value)))
            return S_FALSE;
        const auto matches = PathMatchSpecExW(PathFindFileNameW(value), config.formats[type - 1].pattern,
                                             PMSF_MULTIPLE);
        CoTaskMemFree(value);
        const auto& format = config.formats[type - 1];
        const wchar_t* error = matches == S_OK ? nullptr : L"선택한 포맷에 맞는 파일 확장자를 입력하세요.";
        if (!error && controls.hasScale) {
            DWORD scale = 100, method = 0;
            if (FAILED(customize.GetSelectedControlItem(Controls::scaleCombo, &scale)) ||
                FAILED(customize.GetSelectedControlItem(Controls::interpolationCombo, &method)))
                return S_FALSE;
            const auto size = scaled_save_size(config.originalSize, scale);
            if (DWORD(size.cx) > format.maximumSide || DWORD(size.cy) > format.maximumSide)
                error = L"선택한 포맷으로 저장할 수 있는 크기를 초과했습니다. 배율을 낮추세요.";
            else if (scale <= 100 && is_upscale_method(static_cast<SaveInterpolation>(method)))
                error = L"FSR, ArtCNN, SPANV2로 저장하려면 100%보다 큰 배율을 선택하세요.";
        }
        if (!error) return S_OK;
        HWND window = nullptr;
        ComPtr<IOleWindow> oleWindow;
        if (SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&oleWindow)))) oleWindow->GetWindow(&window);
        show_save_error(window, error);
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog* dialog) override {
        UINT type = 0;
        const auto hr = dialog->GetFileTypeIndex(&type);
        return SUCCEEDED(hr) && type ? controls.select(customize, type - 1) : hr;
    }
    HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog*, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE* result) override {
        *result = FDESVR_DEFAULT;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE* result) override {
        *result = FDEOR_DEFAULT;
        return S_OK;
    }
};

// Compare the directory entry that MoveFileEx will replace, including a link
// itself. Never open the target for writing or hold it locked during encoding.
struct Revision {
    BY_HANDLE_FILE_INFORMATION file{};
    LONGLONG changeTime{};
};

HRESULT revision(const fs::path& path, Revision& info) noexcept {
    const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND ? S_FALSE : HRESULT_FROM_WIN32(error);
    }
    const auto hr = GetFileInformationByHandle(file, &info.file) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    FILE_BASIC_INFO basic{};
    if (SUCCEEDED(hr) && GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic)))
        info.changeTime = basic.ChangeTime.QuadPart;
    CloseHandle(file);
    return hr;
}

bool same_revision(const Revision& first, const Revision& last) noexcept {
    const auto& a = first.file;
    const auto& b = last.file;
    return first.changeTime == last.changeTime && a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
           a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow &&
           a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow &&
           CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0;
}

// Hold the per-file claim only across the final revision check and rename.
// A competing FW3 save in this session must not publish the same revision twice.
struct PublishClaim {
    HANDLE handle{};
    HRESULT acquire(const Revision& revision) noexcept {
        const auto& file = revision.file;
        wchar_t name[80]{};
        swprintf_s(name, L"Local\\FW3.Save.Publish.%08lX.%08lX%08lX",
                   file.dwVolumeSerialNumber, file.nFileIndexHigh, file.nFileIndexLow);
        handle = CreateEventW(nullptr, TRUE, FALSE, name);
        if (!handle) return HRESULT_FROM_WIN32(GetLastError());
        return GetLastError() == ERROR_ALREADY_EXISTS ? HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) : S_OK;
    }
    ~PublishClaim() { if (handle) CloseHandle(handle); }
};

struct TemporaryFile {
    fs::path path;
    bool owned = false;
    HANDLE cleanup = INVALID_HANDLE_VALUE;

    // Tie the incomplete file to this process. Some file systems only support
    // ordinary deletion after closing the stream.
    void guard() noexcept {
        cleanup = CreateFileW(path.c_str(), DELETE, FILE_SHARE_WRITE | FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (cleanup == INVALID_HANDLE_VALUE) return;
        FILE_DISPOSITION_INFO remove{TRUE};
        if (!SetFileInformationByHandle(cleanup, FileDispositionInfo, &remove, sizeof(remove))) {
            CloseHandle(cleanup);
            cleanup = INVALID_HANDLE_VALUE;
        }
    }

    HRESULT keep() noexcept {
        if (cleanup == INVALID_HANDLE_VALUE) return S_OK;
        FILE_DISPOSITION_INFO remove{FALSE};
        if (!SetFileInformationByHandle(cleanup, FileDispositionInfo, &remove, sizeof(remove)))
            return HRESULT_FROM_WIN32(GetLastError());
        CloseHandle(cleanup);
        cleanup = INVALID_HANDLE_VALUE;
        return S_OK;
    }

    ~TemporaryFile() {
        if (cleanup != INVALID_HANDLE_VALUE) CloseHandle(cleanup);
        else if (owned) DeleteFileW(path.c_str());
    }
};

fs::path native_path(const fs::path& path) {
    const auto& text = path.native();
    if (text.size() < MAX_PATH || text.starts_with(L"\\\\?\\")) return path;
    return text.starts_with(L"\\\\") ? L"\\\\?\\UNC\\" + text.substr(2) : L"\\\\?\\" + text;
}
} // namespace

DWORD SaveSelection::value(DWORD id, DWORD fallback) const noexcept {
    for (const auto& entry : options) if (entry.id == id) return entry.value;
    return fallback;
}
SIZE scaled_save_size(SIZE original, DWORD percent) noexcept {
    const auto pixels = [percent](LONG side) {
        if (side <= 0 || !percent) return 0L;
        const auto scaled = (uint64_t(side) * percent + 50) / 100;
        return static_cast<LONG>(std::clamp<uint64_t>(scaled, 1, MAXLONG));
    };
    return {pixels(original.cx), pixels(original.cy)};
}

HRESULT choose_folder(HWND owner, const wchar_t* title, const fs::path& initialFolder, fs::path& result) {
    Apartment apartment;
    if (FAILED(apartment.status)) return apartment.status;
    ComPtr<IFileOpenDialog> dialog;
    auto status = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(status)) return status;
    FILEOPENDIALOGOPTIONS options{};
    status = dialog->GetOptions(&options);
    if (FAILED(status)) return status;
    status = dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                 FOS_NOCHANGEDIR | FOS_DONTADDTORECENT);
    if (FAILED(status)) return status;
    if (title) dialog->SetTitle(title);
    if (!initialFolder.empty()) {
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(initialFolder.c_str(), nullptr, IID_PPV_ARGS(&folder))))
            dialog->SetFolder(folder.Get());
    }
    status = dialog->Show(owner);
    if (status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return S_FALSE;
    if (FAILED(status)) return status;
    ComPtr<IShellItem> selected;
    status = dialog->GetResult(&selected);
    if (FAILED(status)) return status;
    PWSTR name = nullptr;
    status = selected->GetDisplayName(SIGDN_FILESYSPATH, &name);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(name, CoTaskMemFree);
    if (SUCCEEDED(status)) result = name;
    return status;
}

HRESULT choose_save_file(HWND owner, const SaveDialogConfig& config, const fs::path& initialFolder,
                         const wchar_t* initialName, SaveSelection& result) {
    if (config.formats.empty()) return E_INVALIDARG;
    const Apartment apartment;
    if (FAILED(apartment.status)) return apartment.status;
    const Preferences prefs{config.settingsKey};

    std::vector<COMDLG_FILTERSPEC> types;
    UINT selected = 1;
    const auto priorFormat = prefs.number(L"Format", config.formats.front().id);
    for (const auto& format : config.formats) {
        types.push_back({format.label, format.pattern});
        if (format.id == priorFormat) selected = static_cast<UINT>(types.size());
    }
    ComPtr<IFileSaveDialog> dialog;
    auto hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr)) return hr;
    FILEOPENDIALOGOPTIONS flags{};
    if (SUCCEEDED(hr = dialog->GetOptions(&flags))) {
        flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_STRICTFILETYPES | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT;
        if (config.profileOnly) flags = (flags & ~FOS_OVERWRITEPROMPT) | FOS_NOTESTFILECREATE;
        else flags |= FOS_OVERWRITEPROMPT;
        hr = dialog->SetOptions(flags);
    }
    if (SUCCEEDED(hr)) hr = dialog->SetTitle(config.title);
    if (SUCCEEDED(hr) && config.profileOnly) hr = dialog->SetOkButtonLabel(L"설정 저장");
    if (SUCCEEDED(hr) && config.profileOnly) hr = dialog->SetFileNameLabel(L"파일 이름 예시:");
    if (SUCCEEDED(hr)) hr = dialog->SetFileTypes(static_cast<UINT>(types.size()), types.data());
    if (SUCCEEDED(hr)) hr = dialog->SetFileTypeIndex(selected);
    if (SUCCEEDED(hr)) hr = dialog->SetDefaultExtension(config.formats[selected - 1].extension);
    if (SUCCEEDED(hr) && initialName) hr = dialog->SetFileName(initialName);
    if (FAILED(hr)) return hr;

    const auto set_folder = [&](const fs::path& path) {
        ComPtr<IShellItem> folder;
        return !path.empty() &&
            SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&folder))) &&
            SUCCEEDED(dialog->SetFolder(folder.Get()));
    };
    if (!set_folder(prefs.folder())) set_folder(initialFolder);

    ComPtr<IFileDialogCustomize> customize;
    if (FAILED(hr = dialog.As(&customize))) return hr;
    Controls controls;
    if (FAILED(hr = controls.build(*customize.Get(), config, prefs)) ||
        FAILED(hr = controls.select(*customize.Get(), selected - 1))) return hr;
    ComPtr<IFileDialogEvents> events;
    events.Attach(new SaveEvents(*customize.Get(), controls, config));
    DWORD cookie = 0;
    if (FAILED(hr = dialog->Advise(events.Get(), &cookie))) return hr;
    hr = dialog->Show(owner);
    dialog->Unadvise(cookie);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return S_FALSE;
    if (FAILED(hr)) return hr;

    ComPtr<IShellItem> item;
    PWSTR value = nullptr;
    if (FAILED(hr = dialog->GetFileTypeIndex(&selected)) || FAILED(hr = dialog->GetResult(&item)) ||
        FAILED(hr = item->GetDisplayName(SIGDN_FILESYSPATH, &value))) return hr;
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(value, CoTaskMemFree);
    if (selected == 0 || selected > config.formats.size()) return E_UNEXPECTED;
    const auto& format = config.formats[selected - 1];
    SaveSelection chosen;
    chosen.path = path.get();
    chosen.format = format.id;
    chosen.replace = GetFileAttributesW(native_path(chosen.path).c_str()) != INVALID_FILE_ATTRIBUTES;
    for (size_t i = 0; i < format.options.size(); ++i) {
        DWORD choice = 0;
        hr = customize->GetSelectedControlItem(controls.formats[selected - 1][i].combo, &choice);
        if (FAILED(hr)) return hr;
        chosen.options.push_back({format.options[i].id, choice});
    }
    if (controls.hasScale) {
        DWORD interpolation = 0;
        if (FAILED(hr = customize->GetSelectedControlItem(Controls::scaleCombo, &chosen.scale)) ||
            FAILED(hr = customize->GetSelectedControlItem(Controls::interpolationCombo, &interpolation))) return hr;
        chosen.interpolation = static_cast<SaveInterpolation>(interpolation);
    }
    result = std::move(chosen);
    return S_OK;
}

SaveSelection read_save_profile(const SaveDialogConfig& config) {
    SaveSelection result;
    if (config.formats.empty()) return result;
    const Preferences prefs{config.settingsKey};
    const auto selected = prefs.number(L"Format", config.formats.front().id);
    const auto found = std::find_if(config.formats.begin(), config.formats.end(),
        [selected](const auto& format) { return format.id == selected; });
    const auto& format = found == config.formats.end() ? config.formats.front() : *found;
    result.path = prefs.folder();
    result.format = format.id;
    for (const auto& option : format.options) {
        wchar_t key[48];
        option_name(key, format.id, option.id);
        const auto value = prefs.number(key, option.defaultValue);
        const bool valid = std::any_of(option.choices.begin(), option.choices.end(),
            [value](const auto& choice) { return choice.value == value; });
        result.options.push_back({option.id, valid ? value : option.defaultValue});
    }
    return result;
}

bool remember_save_file(const SaveDialogConfig& config, const SaveSelection& selection) noexcept {
    if (!config.settingsKey) return true;
    try {
        const auto folder = selection.path.parent_path().native();
        if (folder.size() >= 32768) return false;
        const Preferences prefs{config.settingsKey};
        for (const auto& option : selection.options) {
            wchar_t key[48];
            option_name(key, selection.format, option.id);
            if (!prefs.set_number(key, option.value)) return false;
        }
        if (config.originalSize.cx > 0 && config.originalSize.cy > 0 &&
            (!prefs.set_number(L"Scale", selection.scale) ||
             !prefs.set_number(L"Interpolation", static_cast<DWORD>(selection.interpolation)))) return false;
        return prefs.set_number(L"Format", selection.format) &&
            write_setting_text(prefs.key, L"Folder", folder.c_str());
    } catch (...) {
        return false;
    }
}

HRESULT write_save_file(const SaveSelection& selection, SaveWriter writer, void* context) {
    if (!selection.path.is_absolute() || !writer) return E_INVALIDARG;
    const auto path = native_path(selection.path);
    Revision original{};
    bool replace = false;
    if (selection.replace) {
        const auto status = revision(path, original);
        if (FAILED(status)) return status;
        replace = status == S_OK;
    } else if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
    }
    GUID guid{};
    auto hr = CoCreateGuid(&guid);
    if (FAILED(hr)) return hr;
    wchar_t name[39];
    if (!StringFromGUID2(guid, name, static_cast<int>(std::size(name)))) return E_FAIL;
    TemporaryFile temp{native_path(selection.path.parent_path() / (std::wstring(L".fw3-save-") + name + L".tmp"))};
    ComPtr<IStream> stream;
    hr = SHCreateStreamOnFileEx(temp.path.c_str(), STGM_WRITE | STGM_SHARE_DENY_WRITE | STGM_FAILIFTHERE,
                               FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream);
    if (FAILED(hr)) return hr;
    temp.owned = true;
    temp.guard();
    hr = writer(stream.Get(), context);
    if (hr == S_FALSE) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
    if (hr != S_OK) return FAILED(hr) ? hr : STG_E_WRITEFAULT;
    hr = stream->Commit(STGC_DEFAULT);
    if (hr != S_OK) return FAILED(hr) ? hr : STG_E_WRITEFAULT;
    hr = temp.keep();
    stream.Reset();
    if (FAILED(hr)) return hr;
    PublishClaim claim;
    if (replace) {
        hr = claim.acquire(original);
        if (FAILED(hr)) return hr;
        Revision current{};
        hr = revision(path, current);
        if (FAILED(hr)) return hr;
        if (hr != S_OK || !same_revision(original, current)) return HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
    }
    // An initially missing target stays create-only even when replacement was allowed.
    if (!MoveFileExW(temp.path.c_str(), path.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0))
        return HRESULT_FROM_WIN32(GetLastError());
    temp.owned = false;
    return S_OK;
}

void show_save_error(HWND owner, const wchar_t* message) noexcept {
    MessageBoxW(owner, message, L"파일 저장", MB_OK | MB_ICONERROR);
}
} // namespace fw3::ui
