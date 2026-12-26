#include "library.hpp"
#include "connectors.hpp"
#include <windows.h>
#include <shlobj.h>
#include <algorithm>

namespace fw3::design {
namespace fs = std::filesystem;

fs::path settings_folder() {
    PWSTR documents = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return {};
    const auto folder = fs::path(documents) / L"FW3 Data" / L"FW3 Design";
    CoTaskMemFree(documents);
    std::error_code error;
    fs::create_directories(folder, error);
    return error ? fs::path{} : folder;
}

Document selection_fragment(const Document& doc, std::span<const int> indices) {
    Document fragment;
    fragment.shapes.reserve(indices.size());
    std::optional<ConnectorTargets> targets;
    for (const int index : indices) {
        auto& copy = fragment.shapes.emplace_back(doc.shapes[index]);
        if (copy.connector) {
            if (!targets) targets.emplace(doc);
            const auto ends = connector_endpoints(copy, *targets);
            std::copy(ends.begin(), ends.end(), copy.points.begin());
        }
    }
    return fragment;
}

static fs::path directory() {
    auto root = settings_folder();
    return root.empty() ? root : root / L"Library";
}

static fs::path item_path(std::wstring_view name) {
    if (name.empty() || name.size() > 64 || name.front() == L' ' || name.back() == L' ' ||
        name.back() == L'.' || name.find_first_of(L"<>:\"/\\|?*") != name.npos ||
        std::ranges::any_of(name, [](wchar_t c) { return c < 32; })) return {};
    auto root = directory();
    if (root.empty()) return {};
    // Prefix also keeps user titles like CON away from Windows device names.
    return root / (L"item-" + std::wstring(name) + L".fw3design");
}

std::vector<std::wstring> library_names() {
    std::vector<std::wstring> names;
    const auto folder = directory();
    if (folder.empty()) return names;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& p = it->path();
        const auto stem = p.stem().wstring();
        if (p.extension() == L".fw3design" && stem.starts_with(L"item-") && it->is_regular_file(ec))
            names.push_back(stem.substr(5));
    }
    std::ranges::sort(names);
    return names;
}

std::wstring library_check(std::wstring_view name) {
    const auto path = item_path(name);
    if (path.empty()) return L"파일 이름에 사용할 수 있는 이름을 1~64자로 입력하세요.";
    std::error_code ec;
    if (fs::exists(path, ec)) return L"같은 이름이 있습니다. 다른 이름을 입력하세요.";
    if (ec) return L"라이브러리 폴더에 접근할 수 없습니다.";
    return {};
}

std::wstring library_add(std::wstring_view name, const Document& item) {
    if (auto error = library_check(name); !error.empty()) return error;
    if (item.shapes.empty()) return L"저장할 객체가 없습니다.";
    const auto path = item_path(name);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec || save_with_options(path, item, {std::nullopt, false}) != SaveResult::saved)
        return L"라이브러리에 저장하지 못했습니다. 이름과 폴더 권한을 확인하세요.";
    return {};
}

bool library_read(std::wstring_view name, Document& item) {
    const auto path = item_path(name);
    return !path.empty() && load(path, item) && !item.shapes.empty();
}

bool library_remove(std::wstring_view name) {
    const auto path = item_path(name);
    return !path.empty() && DeleteFileW(path.c_str());
}

bool position_item(Document& item, Point center) {
    const auto b = content_bounds(item, false);
    if (!b) return false;
    const Point delta{center.x-(b->left+b->right)/2, center.y-(b->top+b->bottom)/2};
    for (auto& shape : item.shapes) {
        move(shape, delta);
        if (!valid(shape)) return false;
    }
    return true;
}
}
