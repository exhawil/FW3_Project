#include "message_list.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <windowsx.h>

namespace mail {
namespace {
namespace ui = fw3::ui;
constexpr auto windowClass = L"FW3MailMessageList";
constexpr UINT textFlags = DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
constexpr int messageLineGap = 2;
}

MessageList::~MessageList() {
    if (!buffer_) return;
    SelectObject(buffer_,originalBitmap_);
    if (bitmap_) DeleteObject(bitmap_);
    DeleteDC(buffer_);
}

HWND MessageList::create(HWND owner,const ui::Context& core,int id,std::function<const MessageListRow*(int)> read) {
    core_ = &core;
    read_ = std::move(read);
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.style = CS_DBLCLKS;
    cls.lpfnWndProc = procedure;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr,IDC_ARROW);
    cls.lpszClassName = windowClass;
    if (!RegisterClassExW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return nullptr;
    const auto window = CreateWindowExW(0,windowClass,L"메일 목록",WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_CLIPSIBLINGS,
        0,0,0,0,owner,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,this);
    if (window) ui::add_tooltip(window,L"");
    return window;
}

void MessageList::appearance() {
    const auto first = hit(scrollTop_);
    const int baseHeight = std::max(48,2 * (core_->body_text_size() + 4) + messageLineGap + 12);
    rowHeight_ = core_->px(MulDiv(baseHeight,115,100));
    groupHeight_ = core_->px(ui::details_header_height(*core_));
    recalculate();
    if (first.section >= 0) scroll_to(row_top(first));
    (void)ui::style_scrollbars(*core_,window_);
    InvalidateRect(window_,nullptr,FALSE);
}

void MessageList::replace(std::vector<MessageListDay> days,int selected,bool sameFolder,bool preserveScroll) {
    if (!sameFolder) collapsed_.clear();
    if (!preserveScroll) {
        scrollTop_ = 0;
        wheel_ = 0;
    }
    sections_.clear();
    sections_.reserve(days.size());
    int first = 0;
    for (auto& day : days) {
        const auto count = day.count;
        sections_.push_back({std::move(day),first});
        first += count;
    }
    selected_ = selected;
    focus_ = locate(selected_);
    pressed_ = {};
    pressedAction_ = ui::ToolIcon::none;
    hover_ = {};
    hoverAction_ = ui::ToolIcon::none;
    ui::update_tooltip(window_,L"");
    if (selected < 0) SetWindowTextW(window_,L"메일 목록");
    recalculate();
    ensure_visible(focus_);
    InvalidateRect(window_,nullptr,FALSE);
}

bool MessageList::collapsed(const Section& item) const { return collapsed_.contains(item.day.key); }

void MessageList::recalculate() {
    contentHeight_ = 0;
    for (auto& section : sections_) {
        section.top = contentHeight_;
        contentHeight_ += groupHeight_;
        if (!collapsed(section)) contentHeight_ += std::int64_t(section.day.count) * rowHeight_;
    }
    sync_scrollbar();
}

void MessageList::sync_scrollbar() {
    scrollTop_ = std::clamp<std::int64_t>(scrollTop_,0,std::max<std::int64_t>(0,contentHeight_ - pageHeight_));
    constexpr auto maxRange = std::numeric_limits<int>::max() - 1;
    scrollScale_ = std::max<std::int64_t>(1,(contentHeight_ + maxRange - 1) / maxRange);
    SCROLLINFO info{sizeof(info),SIF_RANGE | SIF_PAGE | SIF_POS};
    info.nMax = static_cast<int>(std::max<std::int64_t>(0,(contentHeight_ - 1) / scrollScale_));
    info.nPage = static_cast<UINT>(std::max<std::int64_t>(1,pageHeight_ / scrollScale_));
    info.nPos = static_cast<int>(scrollTop_ / scrollScale_);
    SetScrollInfo(window_,SB_VERT,&info,TRUE);
}

void MessageList::scroll_to(std::int64_t top) {
    top = std::clamp<std::int64_t>(top,0,std::max<std::int64_t>(0,contentHeight_ - pageHeight_));
    if (top == scrollTop_) return;
    scrollTop_ = top;
    if (hover_.section >= 0) {
        hover_ = {};
        hoverAction_ = ui::ToolIcon::none;
        ui::update_tooltip(window_,L"");
    }
    SCROLLINFO info{sizeof(info),SIF_POS};
    info.nPos = static_cast<int>(top / scrollScale_);
    SetScrollInfo(window_,SB_VERT,&info,TRUE);
    InvalidateRect(window_,nullptr,FALSE);
}

MessageList::Hit MessageList::hit(std::int64_t y) const {
    if (y < 0 || y >= contentHeight_) return {};
    auto found = std::ranges::upper_bound(sections_,y,{},&Section::top);
    --found;
    const auto section = static_cast<int>(found - sections_.begin());
    const auto relative = y - found->top - groupHeight_;
    return {section,relative < 0 || collapsed(*found) ? -1 : found->first + static_cast<int>(relative / rowHeight_)};
}

MessageList::Hit MessageList::locate(int row) const {
    if (row < 0 || sections_.empty()) return {};
    auto found = std::ranges::upper_bound(sections_,row,{},&Section::first);
    --found;
    return row - found->first < found->day.count ? Hit{static_cast<int>(found - sections_.begin()),row} : Hit{};
}

std::int64_t MessageList::row_top(Hit item) const {
    const auto& section = sections_[item.section];
    return item.row < 0 || collapsed(section) ? section.top :
        section.top + groupHeight_ + std::int64_t(item.row - section.first) * rowHeight_;
}

void MessageList::ensure_visible(Hit item) {
    if (item.section < 0) return;
    const auto top = row_top(item);
    const auto height = item.row < 0 || collapsed(sections_[item.section]) ? groupHeight_ : rowHeight_;
    if (top < scrollTop_) scroll_to(top);
    else if (top + height > scrollTop_ + pageHeight_) scroll_to(top + height - pageHeight_);
}

void MessageList::toggle(int section) {
    const auto& key = sections_[section].day.key;
    if (!collapsed_.erase(key)) collapsed_.insert(key);
    focus_ = {section,-1};
    recalculate();
    ensure_visible(focus_);
    InvalidateRect(window_,nullptr,FALSE);
}

void MessageList::choose(Hit item, bool reveal) {
    if (item.section < 0) return;
    const auto previous = focus_;
    const auto oldSelection = locate(selected_);
    focus_ = item;
    if (reveal) ensure_visible(item);
    const bool changed = item.row >= 0 && item.row != selected_;
    if (changed) {
        selected_ = item.row;
        const auto* row = read_(item.row);
        if (row) SetWindowTextW(window_,(L"메일 목록 · " + row->party + L" · " + row->subject).c_str());
        NotifyWinEvent(EVENT_OBJECT_FOCUS,window_,OBJID_CLIENT,CHILDID_SELF);
    }
    if (previous != item) {
        invalidate_row(previous);
        invalidate_row(item);
    }
    if (changed && oldSelection != previous) invalidate_row(oldSelection);
    if (changed) action(MessageListAction::selection);
}

void MessageList::invalidate_row(Hit item) const {
    if (item.section < 0 || (item.row >= 0 && collapsed(sections_[item.section]))) return;
    const auto top = row_top(item) - scrollTop_;
    const auto bottom = top + (item.row < 0 ? groupHeight_ : rowHeight_);
    if (bottom <= 0 || top >= pageHeight_) return;
    RECT area{};
    GetClientRect(window_,&area);
    area.top = static_cast<LONG>(std::max<std::int64_t>(0,top));
    area.bottom = static_cast<LONG>(std::min<std::int64_t>(area.bottom,bottom));
    InvalidateRect(window_,&area,FALSE);
}

void MessageList::action(MessageListAction value) {
    SendMessageW(GetParent(window_),messageListAction,static_cast<WPARAM>(value),0);
}

RECT MessageList::row_action(RECT row) const {
    const int size = core_->px(ui::metrics::compactToolbarControl);
    const LONG right = row.right - core_->px(ui::space::xs);
    const LONG top = row.top + (row.bottom - row.top - size) / 2;
    return {right - size,top,right,top + size};
}

ui::ToolIcon MessageList::hit_action(int x,int y,Hit item) const {
    if (item.row < 0) return ui::ToolIcon::none;
    RECT row{};
    GetClientRect(window_,&row);
    row.top = static_cast<LONG>(row_top(item) - scrollTop_);
    row.bottom = row.top + rowHeight_;
    const auto trash = row_action(row);
    return PtInRect(&trash,{x,y}) ? ui::ToolIcon::remove : ui::ToolIcon::none;
}

void MessageList::draw(HDC dc,RECT dirty) {
    RECT client{};
    GetClientRect(window_,&client);
    const auto& c = *core_;
    const auto& colors = c.colors();
    ui::fill(dc,dirty,colors.surface);
    if (sections_.empty()) {
        auto text = client;
        text.left += c.px(ui::space::lg);
        text.top += c.px(ui::space::sm);
        text.bottom = text.top + groupHeight_;
        c.text(dc,text,L"표시할 메일이 없습니다",ui::Type::body,colors.muted,textFlags);
        return;
    }
    const auto start = hit(scrollTop_ + dirty.top);
    if (start.section < 0) return;
    const auto pad = c.px(ui::space::sm);
    const auto icon = c.px(ui::metrics::commandIcon);
    const auto line = c.px(c.body_text_size() + 4);
    const bool focused = GetFocus() == window_;
    for (size_t i = static_cast<size_t>(start.section); i < sections_.size(); ++i) {
        const auto& group = sections_[i];
        const auto relativeTop = group.top - scrollTop_;
        if (relativeTop >= dirty.bottom) break;
        const auto groupTop = static_cast<LONG>(std::max<std::int64_t>(relativeTop,std::numeric_limits<LONG>::min()));
        const RECT heading{0,groupTop,client.right,groupTop + groupHeight_};
        const bool closed = collapsed(group);
        if (heading.bottom > dirty.top) {
            ui::fill(dc,heading,colors.filterBand);
            ui::fill(dc,{0,heading.bottom - c.px(1),heading.right,heading.bottom},colors.line);
            ui::draw_tool_icon(dc,c,closed ? ui::ToolIcon::next : ui::ToolIcon::down,
                {pad,(heading.top + heading.bottom - icon) / 2},colors.muted);
            c.text(dc,{pad * 2 + icon,heading.top,heading.right - pad,heading.bottom},group.day.label.c_str(),
                   ui::Type::smallCaption,colors.text,textFlags);
            if (focused && focus_ == Hit{static_cast<int>(i),-1}) ui::frame(dc,heading,colors.focus,c.px(1));
        }
        if (closed) continue;
        const auto first = i == static_cast<size_t>(start.section) && start.row >= 0 ? start.row : group.first;
        for (int row = first; row - group.first < group.day.count; ++row) {
            const auto top = relativeTop + groupHeight_ + std::int64_t(row - group.first) * rowHeight_;
            if (top >= dirty.bottom) break;
            const auto* item = read_(row);
            if (!item) continue;
            const RECT area{0,static_cast<LONG>(top),client.right,static_cast<LONG>(top) + rowHeight_};
            const bool selected = row == selected_;
            const bool actions = selected || row == hover_.row;
            if (actions) ui::fill(dc,area,selected ? colors.pressed : colors.hover);
            ui::fill(dc,{0,area.bottom - c.px(1),area.right,area.bottom},colors.line);
            if (item->unread || selected) ui::fill(dc,{0,area.top,c.px(3),area.bottom - c.px(1)},colors.accent);
            if (focused && focus_.row == row && selected) ui::frame(dc,area,colors.focus,c.px(1));
            const auto right = area.right - pad - c.px(ui::metrics::compactToolbarControl);
            const auto timeWidth = item->time.empty() ? 0L : std::clamp<LONG>((right - pad) / 2,0,c.px(82));
            const auto innerGap = c.px(messageLineGap);
            const auto textStart = area.top + (rowHeight_ - line * 2 - innerGap) / 2;
            const auto partyEnd = std::max<LONG>(pad,right - timeWidth);
            c.text(dc,{pad,textStart,partyEnd,textStart + line},item->party.c_str(),
                ui::Type::body,colors.text,textFlags);
            c.text(dc,{partyEnd,textStart,right,textStart + line},item->time.c_str(),
                ui::Type::smallCaption,colors.muted,(textFlags & ~DT_LEFT) | DT_RIGHT);
            c.text(dc,{pad,textStart + line + innerGap,right,textStart + line * 2 + innerGap},item->subject.c_str(),
                ui::Type::strong,colors.text,textFlags);
            if (actions) {
                const auto trash = row_action(area);
                ui::draw_tool_icon(dc,c,ui::ToolIcon::remove,{(trash.left + trash.right - icon) / 2,
                    (trash.top + trash.bottom - icon) / 2},colors.muted);
            }
        }
    }
}

void MessageList::keyboard(WPARAM key) {
    if (sections_.empty()) return;
    if (key == VK_RETURN && focus_.row >= 0) { action(MessageListAction::open); return; }
    if ((key == VK_SPACE || key == VK_RETURN) && focus_.section >= 0 && focus_.row < 0) {
        toggle(focus_.section);
        return;
    }
    if ((key == VK_LEFT || key == VK_RIGHT) && focus_.section >= 0) {
        if ((key == VK_RIGHT) == collapsed(sections_[focus_.section])) toggle(focus_.section);
        return;
    }
    if (key != VK_UP && key != VK_DOWN && key != VK_PRIOR && key != VK_NEXT && key != VK_HOME && key != VK_END) return;
    const auto end = contentHeight_ - 1;
    if (key == VK_HOME || key == VK_END || focus_.section < 0) {
        auto target = hit(key == VK_END ? end : 0);
        if (key != VK_END && target.section >= 0 && !collapsed(sections_[target.section]))
            target.row = sections_[target.section].first;
        choose(target,true);
        return;
    }
    const auto top = row_top(focus_);
    const auto& section = sections_[focus_.section];
    const auto height = focus_.row < 0 || collapsed(section) ? groupHeight_ : rowHeight_;
    const auto position = key == VK_UP ? top - 1 : key == VK_DOWN ? top + height :
        top + (key == VK_PRIOR ? -1 : 1) * std::max(rowHeight_,pageHeight_ - rowHeight_);
    choose(hit(std::clamp<std::int64_t>(position,0,end)),true);
}

LRESULT CALLBACK MessageList::procedure(HWND hwnd,UINT message,WPARAM wp,LPARAM lp) {
    auto* self = reinterpret_cast<MessageList*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<MessageList*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_ = hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd,message,wp,lp);
    try { return self->handle(message,wp,lp); }
    catch (const std::exception&) { return 0; }
}

LRESULT MessageList::handle(UINT message,WPARAM wp,LPARAM lp) {
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: {
        RECT client{};
        GetClientRect(window_,&client);
        if (pageHeight_ != client.bottom) {
            pageHeight_ = client.bottom;
            sync_scrollbar();
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window_,&paint);
        struct End { HWND window; PAINTSTRUCT& paint; ~End() { EndPaint(window,&paint); } } end{window_,paint};
        if (!dc || IsRectEmpty(&paint.rcPaint)) return 0;
        RECT client{};
        GetClientRect(window_,&client);
        if (!buffer_) buffer_ = CreateCompatibleDC(dc);
        if (buffer_ && (client.right > bufferSize_.cx || client.bottom > bufferSize_.cy)) {
            const SIZE size{(client.right + 127) / 128 * 128,(client.bottom + 127) / 128 * 128};
            if (const auto bmp = CreateCompatibleBitmap(dc,size.cx,size.cy)) {
                const auto old = SelectObject(buffer_,bmp);
                if (bitmap_) DeleteObject(bitmap_); else originalBitmap_ = old;
                bitmap_ = bmp;
                bufferSize_ = size;
            }
        }
        const auto& area = paint.rcPaint;
        if (bitmap_ && bufferSize_.cx >= client.right && bufferSize_.cy >= client.bottom) {
            const auto saved = SaveDC(buffer_);
            struct Restore { HDC dc; int saved; ~Restore() { if (saved) RestoreDC(dc,saved); } } restore{buffer_,saved};
            if (saved) IntersectClipRect(buffer_,area.left,area.top,area.right,area.bottom);
            draw(buffer_,area);
            BitBlt(dc,area.left,area.top,area.right - area.left,area.bottom - area.top,buffer_,area.left,area.top,SRCCOPY);
        } else draw(dc,area);
        return 0;
    }
    case WM_SETFOCUS: case WM_KILLFOCUS:
        invalidate_row(focus_);
        break;
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS | (wp == VK_RETURN ? DLGC_WANTMESSAGE : 0);
    case WM_KEYDOWN: keyboard(wp); return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(window_);
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        pressed_ = item;
        if (item.section < 0) return 0;
        if (item.row < 0) toggle(item.section);
        else {
            pressedAction_ = (item.row == hover_.row || item.row == selected_) ?
                hit_action(x,y,item) : ui::ToolIcon::none;
            if (pressedAction_ != ui::ToolIcon::none) SetCapture(window_);
            choose(item);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (pressedAction_ == ui::ToolIcon::none) return 0;
        const int y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        const auto command = item == pressed_ && hit_action(GET_X_LPARAM(lp),y,item) == pressedAction_ ?
            pressedAction_ : ui::ToolIcon::none;
        pressedAction_ = ui::ToolIcon::none;
        if (GetCapture() == window_) ReleaseCapture();
        if (command == ui::ToolIcon::remove) action(MessageListAction::trash);
        return 0;
    }
    case WM_CAPTURECHANGED: case WM_CANCELMODE:
        pressedAction_ = ui::ToolIcon::none;
        break;
    case WM_LBUTTONDBLCLK: {
        const int y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        if (item.row >= 0 && item == pressed_ && hit_action(GET_X_LPARAM(lp),y,item) == ui::ToolIcon::none) {
            choose(item);
            action(MessageListAction::open);
        }
        return 0;
    }
    case WM_CONTEXTMENU: {
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if (lp == -1) {
            if (selected_ < 0) return 0;
            const auto selected = locate(selected_);
            point = {core_->px(ui::space::sm),static_cast<LONG>(row_top(selected) - scrollTop_ + groupHeight_)};
            ClientToScreen(window_,&point);
        } else {
            POINT client = point;
            ScreenToClient(window_,&client);
            const auto item = hit(scrollTop_ + client.y);
            if (item.row < 0) return 0;
            choose(item);
        }
        SendMessageW(GetParent(window_),messageListAction,static_cast<WPARAM>(MessageListAction::contextMenu),
                     MAKELPARAM(point.x,point.y));
        return 0;
    }
    case WM_MOUSEMOVE: {
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        const auto command = hit_action(x,y,item);
        if (item != hover_ || command != hoverAction_) {
            if (hover_ != item) invalidate_row(hover_);
            hover_ = item;
            hoverAction_ = command;
            ui::update_tooltip(window_,command == ui::ToolIcon::remove ? L"휴지통으로 이동" : L"");
            TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,window_};
            TrackMouseEvent(&tracking);
            invalidate_row(item);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        invalidate_row(hover_);
        hover_ = {};
        hoverAction_ = ui::ToolIcon::none;
        ui::update_tooltip(window_,L"");
        return 0;
    case WM_PRINTCLIENT: {
        RECT client{};
        GetClientRect(window_,&client);
        draw(reinterpret_cast<HDC>(wp),client);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES,0,&lines,0);
        if (!lines || contentHeight_ <= pageHeight_) {
            wheel_ = 0;
            return 0;
        }
        const auto unit = lines == WHEEL_PAGESCROLL ? pageHeight_ : std::int64_t(lines) * rowHeight_;
        const auto motion = wheel_ + unit * GET_WHEEL_DELTA_WPARAM(wp);
        wheel_ = static_cast<int>(motion % WHEEL_DELTA);
        scroll_to(scrollTop_ - motion / WHEEL_DELTA);
        if ((scrollTop_ == 0 && motion > 0) || (scrollTop_ == contentHeight_-pageHeight_ && motion < 0))
            wheel_ = 0;
        return 0;
    }
    case WM_VSCROLL:
        switch (LOWORD(wp)) {
        case SB_LINEUP: scroll_to(scrollTop_ - rowHeight_); break;
        case SB_LINEDOWN: scroll_to(scrollTop_ + rowHeight_); break;
        case SB_PAGEUP: scroll_to(scrollTop_ - pageHeight_); break;
        case SB_PAGEDOWN: scroll_to(scrollTop_ + pageHeight_); break;
        case SB_TOP: scroll_to(0); break;
        case SB_BOTTOM: scroll_to(contentHeight_); break;
        case SB_THUMBPOSITION: case SB_THUMBTRACK: {
            SCROLLINFO info{sizeof(info),SIF_TRACKPOS};
            if (GetScrollInfo(window_,SB_VERT,&info)) scroll_to(info.nTrackPos * scrollScale_);
            break;
        }
        }
        return 0;
    }
    return DefWindowProcW(window_,message,wp,lp);
}
}
