#pragma once
#include "Fw3Ui.hpp"
#include <string>
#include <string_view>

namespace fw3::ui {
inline constexpr int mailAttachmentTileHeight = 44;
inline constexpr int compactMailAttachmentTileHeight = 40;
inline constexpr int mailAttachmentTileWidth = 206;

inline std::wstring attachment_size(size_t bytes) {
    if (bytes < 1024) return std::to_wstring(bytes) + L" B";
    wchar_t size[48]{};
    if (bytes < 1024 * 1024) swprintf_s(size,L"%.0f KB",bytes / 1024.0);
    else swprintf_s(size,L"%.1f MB",bytes / (1024.0 * 1024.0));
    return size;
}

inline std::wstring attachment_caption(HDC dc,const ui::Context& c,std::wstring_view name,int width,Type type) {
    const auto dot = name.rfind(L'.');
    if (dot == name.npos || dot == 0 || name.size() - dot > 16 || width <= 0) return std::wstring(name);
    const auto previous = SelectObject(dc,c.font(type));
    SIZE full{}, tail{};
    std::wstring suffix = L"…" + std::wstring(name.substr(dot));
    int count = 0;
    const bool compact = GetTextExtentPoint32W(dc,name.data(),static_cast<int>(name.size()),&full) && full.cx > width &&
        GetTextExtentPoint32W(dc,suffix.c_str(),static_cast<int>(suffix.size()),&tail) && tail.cx < width &&
        GetTextExtentExPointW(dc,name.data(),static_cast<int>(dot),width - tail.cx,&count,nullptr,&full);
    SelectObject(dc,previous);
    if (!compact) return std::wstring(name);
    if (count > 0 && IS_HIGH_SURROGATE(name[count - 1])) --count;
    return std::wstring(name.substr(0,count)) + suffix;
}

inline void draw_attachment(const Context& c,const DRAWITEMSTRUCT& item,std::wstring_view name,
                            std::wstring_view detail,HICON icon,bool separator,bool compact = false) {
    const auto& colors = c.colors();
    const auto area = item.rcItem;
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool contrast = selected && c.high_contrast();
    ui::fill(item.hDC,area,contrast ? colors.accent : selected ? colors.pressed :
        compact ? colors.subtle : colors.surface);
    if (separator)
        ui::fill(item.hDC,{area.right-c.px(1),area.top,area.right,area.bottom},colors.line);
    const auto left = area.left + c.px(ui::space::sm);
    const auto iconSize = c.px(28);
    const auto iconTop = (area.top + area.bottom - iconSize) / 2;
    if (icon)
        DrawIconEx(item.hDC,left,iconTop,icon,iconSize,iconSize,0,nullptr,DI_NORMAL);
    else
        ui::draw_tool_icon(item.hDC,c,ToolIcon::files,{left+c.px(6),iconTop+c.px(6)},contrast ? colors.onAccent : colors.muted);
    const auto textLeft = left + iconSize + c.px(ui::space::sm);
    const auto textRight = area.right - c.px(ui::space::sm);
    const auto middle = (area.top + area.bottom) / 2;
    constexpr UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
    const auto captionType = compact ? Type::smallCaption : Type::body;
    const auto caption = attachment_caption(item.hDC,c,name,textRight-textLeft,captionType);
    c.text(item.hDC,{textLeft,area.top+c.px(3),textRight,middle},caption.c_str(),captionType,
        contrast ? colors.onAccent : colors.text,flags);
    const std::wstring size(detail);
    c.text(item.hDC,{textLeft,middle,textRight,area.bottom-c.px(3)},size.c_str(),
        compact ? Type::fineCaption : Type::smallCaption,
        contrast ? colors.onAccent : colors.muted,flags);
    if (item.itemState & ODS_FOCUS) ui::frame(item.hDC,area,colors.focus,c.px(1));
}

}
