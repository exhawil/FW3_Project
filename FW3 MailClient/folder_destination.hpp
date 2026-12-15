#pragma once

#include "Fw3Ui.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mail {
struct FolderDestination {
    std::filesystem::path database;
    std::string folder;
    std::wstring pathLabel;
    std::wstring mailboxLabel;
};

std::optional<FolderDestination> pick_folder_destination(HWND owner,fw3::ui::Theme theme,
    std::vector<FolderDestination> destinations,const wchar_t* action);
}
