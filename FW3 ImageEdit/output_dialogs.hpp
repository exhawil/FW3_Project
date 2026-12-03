#pragma once
#include "codec.hpp"
#include "Fw3Ui.hpp"

namespace edit {
std::optional<ExportPreset> choose_export(HWND owner,fw3::ui::Theme theme,std::shared_ptr<Image> image);
std::optional<std::filesystem::path> choose_recovery(HWND owner,fw3::ui::Theme theme,
    std::vector<std::filesystem::path> candidates);
std::wstring recovery_label(const std::filesystem::path& path);
}
