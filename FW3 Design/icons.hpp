#pragma once

#include "Fw3ToolIcon.hpp"

#include <span>
#include <string_view>

namespace fw3::design {

enum class IconCategory { files, navigation, shapes, image, text, media, mail, system, count };

struct IconInfo {
    ui::ToolIcon icon;
    std::wstring_view key;
    const wchar_t* label;
    IconCategory category;
};

std::span<const IconInfo> icon_catalog();
const IconInfo* find_icon(std::wstring_view key);
const IconInfo& icon_info(ui::ToolIcon icon);

} // namespace fw3::design
