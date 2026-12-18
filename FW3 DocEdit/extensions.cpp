#include "extensions.hpp"
#include "docedit.hpp"
#include "syntax_profile.hpp"

#include <algorithm>
#include <cwctype>
#include <set>
#include <vector>

namespace docedit {
namespace {
constexpr auto recentSetting = L"RecentExtensions";
constexpr size_t recentLimit = 5;
constexpr UINT firstExtension = 1;
constexpr UINT mailCommand = 0x7fff;

struct Group {
    const wchar_t* label;
    std::wstring_view extensions;
};

constexpr Group groups[]{
    {L"일반 텍스트", L".txt .text .log"},
    {L"마크업", L".fw3doc .md .markdown .mdown .mkd .mkdn .mkdown .mdwn .rmd .qmd .html .htm .xhtml .xml .svg .xsl .xslt .xsd .xaml .plist .rss .atom .wsdl .adoc .tex .rst .asciidoc"},
    {L"데이터", L".json .jsonc .jsonl .ndjson .geojson .ipynb .webmanifest .csv .tsv .tab .psv .sql"},
    {L"설정 및 프로젝트", L".yaml .yml .toml .ini .inf .cfg .conf .properties .env .editorconfig .reg .desktop .service .gitconfig .gitignore .gitattributes .csproj .vcxproj .props .targets .cmake .ninja"},
    {L"자막", L".srt .vtt"},
    {L"변경 내역", L".diff .patch"},
};

template<typename Function>
void split(std::wstring_view items, wchar_t separator, Function consume) {
    while (!items.empty()) {
        const auto end = items.find(separator);
        const auto item = items.substr(0, end);
        if (!item.empty()) consume(item);
        if (end == items.npos) break;
        items.remove_prefix(end + 1);
    }
}

std::wstring normalized(std::wstring_view value) {
    if (value.size() < 2 || value.size() > 64 || value.front() != L'.' ||
        value.find_first_of(L" \t\r\n<>:\"/\\|?*;&") != value.npos) return {};
    std::wstring result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    if (is_read_only_format(fs::path(L"file" + result))) return {};
    try { require_text_path(fs::path(L"file" + result)); }
    catch (const Error&) { return {}; }
    return result;
}

std::vector<std::wstring> recents() {
    wchar_t value[512]{};
    std::vector<std::wstring> result;
    if (fw3::ui::read_setting_text(settings, recentSetting, value, sizeof(value))) {
        split(value, L' ', [&](auto item) {
            auto ext = normalized(item);
            if (!ext.empty() && result.size() < recentLimit &&
                std::find(result.begin(), result.end(), ext) == result.end())
                result.push_back(std::move(ext));
        });
    }
    return result;
}

} // namespace

std::optional<ExtensionChoice> choose_extension(HWND owner, HWND button, const fw3::ui::Context& ui,
                                                std::wstring_view current) {
    const auto menu = CreatePopupMenu();
    if (!menu) return std::nullopt;
    struct MenuOwner { HMENU value; ~MenuOwner() { DestroyMenu(value); } } destroy{menu};
    std::vector<std::wstring> choices;
    const auto append = [&](HMENU target, std::wstring extension) {
        const auto id = firstExtension + choices.size();
        auto label = extension.empty() ? L"확장자 없음" : extension;
        AppendMenuW(target, MF_STRING | (current == extension ? MF_CHECKED : 0), id, label.c_str());
        choices.push_back(std::move(extension));
    };

    std::set<std::wstring> seen;
    for (auto ext : recents()) {
        seen.insert(ext);
        append(menu, std::move(ext));
    }
    if (!choices.empty()) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (const auto& group : groups) {
        const auto items = CreatePopupMenu();
        if (!items) continue;
        split(group.extensions, L' ', [&](auto ext) {
            if (seen.emplace(ext).second) append(items, std::wstring(ext));
        });
        if (!GetMenuItemCount(items) ||
            !AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(items), group.label)) DestroyMenu(items);
    }

    const auto source = CreatePopupMenu();
    if (source) {
        for (const auto& profile : fw3::text::syntax_profiles()) {
            std::vector<std::wstring> entries;
            split(profile.masks, L';', [&](auto mask) {
                if (!mask.starts_with(L"*.")) return;
                auto ext = normalized(mask.substr(1));
                if (!ext.empty() && seen.insert(ext).second) entries.push_back(std::move(ext));
            });
            if (entries.empty()) continue;
            const auto language = CreatePopupMenu();
            if (!language) continue;
            for (auto& ext : entries) append(language, std::move(ext));
            if (!AppendMenuW(source, MF_POPUP, reinterpret_cast<UINT_PTR>(language), profile.title))
                DestroyMenu(language);
        }
        split(L".clj .ex .exs .fish .groovy .kt .kts .scala", L' ', [&](auto extension) {
            if (seen.emplace(extension).second) append(source, std::wstring(extension));
        });
        if (!AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(source), L"소스 코드"))
            DestroyMenu(source);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, mailCommand, L"FW3 Mail");
    append(menu, {});
    RECT anchor{};
    GetWindowRect(button, &anchor);
    const auto selected = fw3::ui::track_popup_menu(ui, menu, TPM_RIGHTALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                                    anchor.right, anchor.bottom, owner, {}, button);
    if (selected == mailCommand) return ExtensionChoice{{}, true};
    if (!selected || selected - firstExtension >= choices.size()) return std::nullopt;
    return ExtensionChoice{std::move(choices[selected - firstExtension])};
}

void remember_extension(std::wstring_view extension) {
    auto ext = normalized(extension);
    if (ext.empty()) return;
    auto recent = recents();
    if (!recent.empty() && recent.front() == ext) return;
    std::erase(recent, ext);
    recent.insert(recent.begin(), std::move(ext));
    if (recent.size() > recentLimit) recent.resize(recentLimit);
    std::wstring stored;
    for (const auto& entry : recent) {
        if (!stored.empty()) stored += L' ';
        stored += entry;
    }
    (void)fw3::ui::write_setting_text(settings, recentSetting, stored.c_str());
}

} // namespace docedit
