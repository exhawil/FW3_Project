#include "index.hpp"
#include "file_icons.hpp"
#include "Fw3Ui.hpp"
#include <commctrl.h>
#include <commoncontrols.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

struct FileIcons::State {
    HWND owner, list;
    UINT notification;
    int generic = 0, folder = 0;
    Microsoft::WRL::ComPtr<IImageList> images;
    fw3::ui::DetailImages detail;
    std::unordered_map<int, int> displayed;
    std::unordered_map<std::wstring, int> icons;
    std::mutex lock;
    std::condition_variable_any ready;
    std::deque<std::wstring> requests;
    std::vector<std::pair<std::wstring, int>> results;
    std::jthread worker;

    int image(int shellIndex) {
        if (!detail.get()) return I_IMAGENONE;
        if (const auto found = displayed.find(shellIndex); found != displayed.end()) return found->second;
        HICON icon = nullptr;
        int index = -1;
        if (images && SUCCEEDED(images->GetIcon(shellIndex, ILD_NORMAL, &icon))) {
            index = detail.add(icon);
            DestroyIcon(icon);
        }
        if (index < 0 && shellIndex != generic) index = image(generic);
        if (index < 0) index = I_IMAGENONE;
        displayed.emplace(shellIndex, index);
        return index;
    }

    State(HWND ownerWindow, HWND listWindow, UINT message)
        : owner(ownerWindow), list(listWindow), notification(message),
          worker([this](std::stop_token stop) { lookup(stop); }) {
        SHSTOCKICONINFO info{sizeof(info)};
        if (SUCCEEDED(SHGetStockIconInfo(SIID_DOCNOASSOC, SHGSI_SYSICONINDEX, &info))) generic = info.iSysImageIndex;
        if (SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER, SHGSI_SYSICONINDEX, &info))) folder = info.iSysImageIndex;
    }

    void lookup(std::stop_token stop) {
        const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        while (!stop.stop_requested()) {
            std::unique_lock guard(lock);
            if (!ready.wait(guard, stop, [&] { return !requests.empty(); }) || stop.stop_requested()) break;
            auto extension = std::move(requests.front());
            requests.pop_front();
            guard.unlock();
            SHFILEINFOW info{};
            const auto dummyName = L"FW3Search" + extension;
            const auto found = SHGetFileInfoW(dummyName.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
            guard.lock();
            const bool notify = results.empty();
            results.emplace_back(std::move(extension), found ? info.iIcon : -1);
            guard.unlock();
            if (notify) PostMessageW(owner, notification, 0, 0);
        }
        if (SUCCEEDED(com)) CoUninitialize();
    }
};

FileIcons::FileIcons(HWND owner, HWND list, UINT notification)
    : state(std::make_unique<State>(owner, list, notification)) {}
FileIcons::~FileIcons() {
    ListView_SetImageList(state->list, nullptr, LVSIL_SMALL);
}

void FileIcons::updateDpi(UINT dpi, bool tree) {
    Microsoft::WRL::ComPtr<IImageList> images;
    const int kind = fw3::ui::scale(fw3::ui::metrics::fileIcon, dpi) > 16 ? SHIL_LARGE : SHIL_SMALL;
    if (FAILED(SHGetImageList(kind, IID_PPV_ARGS(&images))) &&
        FAILED(SHGetImageList(SHIL_SMALL, IID_PPV_ARGS(&images)))) return;
    state->images = std::move(images);
    state->displayed.clear();
    if (!state->detail.reset(state->list, dpi, tree ? fw3::ui::metrics::navigationRow : fw3::ui::metrics::detailsRow)) return;
    state->image(state->generic);
    state->image(state->folder);
}

int FileIcons::forEntry(std::wstring_view name, bool directory) {
    if (directory) return state->image(state->folder);
    const auto suffix = ntfs::extensionOf(name);
    if (suffix.empty()) return state->image(state->generic);
    std::wstring extension(suffix);
    CharLowerBuffW(extension.data(), static_cast<DWORD>(extension.size()));
    const auto [item, inserted] = state->icons.try_emplace(extension, state->generic);
    if (inserted) {
        std::lock_guard guard(state->lock);
        state->requests.push_back(std::move(extension));
        state->ready.notify_one();
    }
    return state->image(item->second);
}

void FileIcons::applyUpdates() {
    std::vector<std::pair<std::wstring, int>> results;
    {
        std::lock_guard guard(state->lock);
        results.swap(state->results);
    }
    bool changed = false;
    for (const auto& [extension, index] : results) {
        if (index < 0 || index == state->generic) continue;
        state->icons.at(extension) = index;
        changed = true;
    }
    if (changed) InvalidateRect(state->list, nullptr, FALSE);
}
