#include "message_list.hpp"
#include "Fw3ListInputProfile.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>
#include <windowsx.h>

namespace mail {
namespace {
namespace ui = fw3::ui;
constexpr auto windowClass = L"FW3MailMessageList";
constexpr UINT textFlags = DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
constexpr int messageLineGap = 2;
constexpr int partySizeIncrease = 3;

int group_title_left(const ui::Context& core) {
    return 2 * core.px(ui::space::sm) + core.px(ui::metrics::commandIcon);
}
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
    if (window) ui::profile_list_input(window,"messages",[](HWND list) noexcept {
        const auto* model = reinterpret_cast<const MessageList*>(GetWindowLongPtrW(list,GWLP_USERDATA));
        return model ? model->selected() : -1;
    });
    return window;
}

void MessageList::measure_rows() {
    const int baseHeight = std::max(48,2 * (core_->body_text_size() + 4) + messageLineGap + 12);
    const int folderHeight = showFolders_ ? core_->body_text_size() + 4 + messageLineGap : 0;
    rowHeight_ = core_->px(MulDiv(baseHeight,115,100) + folderHeight);
}

void MessageList::appearance() {
    const auto first = hit(scrollTop_);
    if (partyStyle_.update_resources(core_->dpi(),core_->theme(),core_->body_text_size()+partySizeIncrease))
        partyStyle_.release_previous_fonts();
    measure_rows();
    groupHeight_ = core_->px(ui::details_header_height(*core_));
    recalculate();
    if (first.section >= 0) scroll_to(row_top(first));
    (void)ui::style_scrollbars(*core_,window_);
    InvalidateRect(window_,nullptr,FALSE);
}

MessageListAnchor MessageList::viewport_anchor() const {
    if (!scrollTop_) return {};
    const auto item = hit(scrollTop_);
    if (item.section < 0) return {};
    const auto offset = static_cast<int>(scrollTop_ - row_top(item));
    if (item.row >= 0) return {item.row,offset,{}};
    return {-1,offset,sections_[item.section].day.key};
}

std::optional<MessageListGroup> MessageList::group_at(int row) const {
    const auto item = locate(row);
    if (item.section < 0) return std::nullopt;
    const auto& section = sections_[item.section];
    return MessageListGroup{section.day.key,section.first};
}

void MessageList::replace(std::vector<MessageListDay> days,int selected,bool sameFolder,bool preserveScroll,
                          bool revealSelection,const MessageListAnchor& anchor,int fallback,bool showFolders) {
    cancel_drag();
    ++selectionVersion_;
    if (showFolders_ != showFolders) {
        showFolders_ = showFolders;
        measure_rows();
    }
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
    const bool useFallback = selected < 0 && fallback >= 0;
    selected_ = useFallback ? nearest_visible_row(fallback) : selected;
    selection_.clear();
    selectionCount_ = selected_ >= 0 ? 1 : 0;
    selectionAnchor_ = selected_;
    if (selectionCount_) selection_.push_back({selected_,selected_ + 1});
    focus_ = locate(selected_);
    pressed_ = {};
    pressedAction_ = ui::ToolIcon::none;
    hover_ = {};
    hoverAction_ = ui::ToolIcon::none;
    ui::update_tooltip(window_,L"");
    recalculate(anchor);
    if (!preserveScroll || revealSelection || useFallback) ensure_visible(focus_);
    announce_selection();
    InvalidateRect(window_,nullptr,FALSE);
}

void MessageList::cancel_drag() {
    const bool captured = dragOrigin_.has_value() || dragging_;
    dragOrigin_.reset();
    deferSelection_ = false;
    if (std::exchange(dragging_,false)) action(MessageListAction::dragCancel);
    if (captured && GetCapture() == window_) ReleaseCapture();
}

void MessageList::send_drag_point(MessageListAction value,POINT point) {
    ClientToScreen(window_,&point);
    SendMessageW(GetParent(window_),messageListAction,static_cast<WPARAM>(value),MAKELPARAM(point.x,point.y));
}

bool MessageList::collapsed(const Section& item) const { return collapsed_.contains(item.day.key); }

void MessageList::recalculate(const MessageListAnchor& anchor) {
    foldingSection_ = -1;
    fold_ = {};
    contentHeight_ = 0;
    for (auto& section : sections_) {
        section.top = contentHeight_;
        contentHeight_ += groupHeight_;
        if (!collapsed(section)) contentHeight_ += std::int64_t(section.day.count) * rowHeight_;
    }
    if (const auto item = locate(anchor.row); item.row >= 0)
        scrollTop_ = row_top(item) + (collapsed(sections_[item.section]) ? 0 : anchor.offset);
    else if (anchor.group) {
        const auto group = std::ranges::find_if(sections_,[&](const Section& section) { return section.day.key == *anchor.group; });
        if (group != sections_.end()) scrollTop_ = group->top + anchor.offset;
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
    const auto delta = scrollTop_ - top;
    const bool reuse = delta > -pageHeight_ && delta < pageHeight_ && hover_.section < 0 &&
        IsWindowVisible(window_) && !GetUpdateRect(window_,nullptr,FALSE);
    scrollTop_ = top;
    if (hover_.section >= 0) {
        hover_ = {};
        hoverAction_ = ui::ToolIcon::none;
        ui::update_tooltip(window_,L"");
    }
    SCROLLINFO info{sizeof(info),SIF_POS};
    info.nPos = static_cast<int>(top / scrollScale_);
    SetScrollInfo(window_,SB_VERT,&info,TRUE);
    // Only reuse a fully painted viewport. Selection and focus changes
    // invalidate their old/new rows separately after the scroll.
    if (reuse && ScrollWindowEx(window_,0,static_cast<int>(delta),nullptr,nullptr,
                                nullptr,nullptr,SW_INVALIDATE) != ERROR) return;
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

int MessageList::nearest_visible_row(int row) const {
    if (sections_.empty()) return -1;
    const auto& last = sections_.back();
    const auto current = locate(std::min(row,last.first+last.day.count-1));
    if (current.section < 0) return -1;
    if (!collapsed(sections_[current.section])) return current.row;
    for (auto i = static_cast<size_t>(current.section)+1; i < sections_.size(); ++i)
        if (!collapsed(sections_[i])) return sections_[i].first;
    for (auto i = current.section; i > 0; --i) {
        const auto& section = sections_[i-1];
        if (!collapsed(section)) return section.first+section.day.count-1;
    }
    return -1;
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

void MessageList::advance_fold(LPARAM available) {
    const auto index = foldingSection_;
    if (index < 0) return;
    const auto& group = sections_[index];
    const auto before = fold_.current.bottom;
    const bool running = fold_.advance(window_,available);
    const auto height = running ? std::int64_t(fold_.current.bottom) :
        collapsed(group) ? 0 : std::int64_t(group.day.count) * rowHeight_;
    if (!running) foldingSection_ = -1;
    const auto delta = height - before;
    if (!delta) return;
    for (size_t i = index + 1; i < sections_.size(); ++i) sections_[i].top += delta;
    contentHeight_ += delta;
    const auto previous = scrollTop_;
    sync_scrollbar();
    RECT dirty{};
    GetClientRect(window_,&dirty);
    if (scrollTop_ == previous)
        dirty.top = static_cast<LONG>(std::clamp<std::int64_t>(group.top + groupHeight_ - scrollTop_,0,dirty.bottom));
    InvalidateRect(window_,&dirty,FALSE);
}

void MessageList::toggle(int section) {
    if (section < 0 || static_cast<size_t>(section) >= sections_.size()) return;
    if (foldingSection_ != section) advance_fold(0);
    const auto& group = sections_[section];
    const auto& key = group.day.key;
    const auto full = std::int64_t(group.day.count) * rowHeight_;
    // Animate only what fits on screen, even for groups with millions of messages.
    const int extent = static_cast<int>(std::min<std::int64_t>(full,pageHeight_));
    const int start = foldingSection_ == section ? fold_.current.bottom : collapsed(group) ? 0 : extent;
    if (!collapsed_.erase(key)) {
        collapsed_.insert(key);
        remove_range(group.first,group.first + group.day.count);
        if (!is_selected(selectionAnchor_)) selectionAnchor_ = -1;
        update_selection({section,-1},false);
    } else {
        focus_ = {section,-1};
        announce_selection();
    }
    const int end = collapsed(group) ? 0 : extent;
    if (start != end && group.top >= scrollTop_ && group.top < scrollTop_ + pageHeight_ &&
        ui::detail::BarSlide::enabled() && fold_.start(window_,{0,0,1,start},{0,0,1,end})) {
        foldingSection_ = section;
        const auto currentEnd = static_cast<size_t>(section+1) < sections_.size() ?
            sections_[section+1].top : contentHeight_;
        const auto delta = group.top + groupHeight_ + start - currentEnd;
        if (delta) {
            for (size_t i = section+1; i < sections_.size(); ++i) sections_[i].top += delta;
            contentHeight_ += delta;
            sync_scrollbar();
        }
    } else recalculate();
    ensure_visible(focus_);
    InvalidateRect(window_,nullptr,FALSE);
}

bool MessageList::is_selected(int row) const {
    const auto span = std::ranges::upper_bound(selection_,row,{},&MessageRange::first);
    return span != selection_.begin() && row < std::prev(span)->end;
}

void MessageList::select_range(int first,int end) {
    selection_.clear();
    auto section = locate(first).section;
    if (section < 0) return;
    for (; section < static_cast<int>(sections_.size()) && sections_[section].first < end; ++section) {
        const auto& group = sections_[section];
        if (collapsed(group)) continue;
        const MessageRange span{std::max(first,group.first),std::min(end,group.first+group.day.count)};
        if (!selection_.empty() && selection_.back().end == span.first) selection_.back().end = span.end;
        else selection_.push_back(span);
    }
}

void MessageList::remove_range(int first,int end) {
    auto span = std::ranges::lower_bound(selection_,first+1,{},&MessageRange::end);
    while (span != selection_.end() && span->first < end) {
        if (span->first < first && span->end > end) {
            const int tail = span->end;
            span->end = first;
            selection_.insert(std::next(span),{end,tail});
            return;
        }
        if (span->first < first) { span->end = first; ++span; }
        else if (span->end > end) { span->first = end; break; }
        else span = selection_.erase(span);
    }
}

void MessageList::update_selection(Hit item,bool reveal) {
    ++selectionVersion_;
    const auto previous = focus_;
    const auto oldRow = selected_;
    const auto oldCount = selectionCount_;
    focus_ = item;
    if (is_selected(item.row)) selected_ = item.row;
    else if (!is_selected(selected_)) selected_ = selection_.empty() ? -1 : selection_.front().first;
    selectionCount_ = 0;
    for (const auto& span : selection_) selectionCount_ += span.end - span.first;
    if (reveal) ensure_visible(item);
    if (oldCount > 1 || selectionCount_ > 1) InvalidateRect(window_,nullptr,FALSE);
    else {
        invalidate_row(previous);
        invalidate_row(item);
        if (oldRow != previous.row) invalidate_row(locate(oldRow));
    }
    if (oldRow != selected_ || oldCount != selectionCount_) {
        announce_selection();
        action(MessageListAction::selection);
    } else if (previous != focus_ || item.row < 0) announce_selection();
}

void MessageList::choose(Hit item,bool reveal,bool extend,bool flip) {
    if (item.section < 0) return;
    if (item.row >= 0) {
        if (extend && selectionAnchor_ >= 0) {
            select_range(std::min(item.row,selectionAnchor_),std::max(item.row,selectionAnchor_) + 1);
        } else if (flip) {
            if (is_selected(item.row)) remove_range(item.row,item.row + 1);
            else {
                const auto at = std::ranges::lower_bound(selection_,item.row,{},&MessageRange::first);
                selection_.insert(at,{item.row,item.row + 1});
            }
            selectionAnchor_ = item.row;
        } else {
            selection_.assign(1,{item.row,item.row + 1});
            selectionAnchor_ = item.row;
        }
    }
    update_selection(item,reveal);
}

void MessageList::announce_selection(bool selectionChanged) {
    std::wstring label = L"메일 목록";
    if (sections_.empty()) {
        label += waiting_ ? L" · 불러오는 중" : L" · 표시할 메일이 없습니다";
    } else if (focus_.section >= 0 && focus_.row < 0) {
        const auto& section = sections_[focus_.section];
        label += L" · " + section.day.label + L" · " + std::to_wstring(section.day.count) + L"통";
        label += collapsed(section) ? L" · 접힘" : L" · 펼침";
    } else if (focus_.row >= 0) {
        if (const auto* row = read_(focus_.row)) {
            label += L" · " + row->party + L" · " + row->subject;
            if (!row->folder.empty()) label += L" · " + row->folder;
            if (row->unread) label += L" · 읽지 않음";
            if (row->flagged) label += L" · 중요 표시";
            if (!is_selected(focus_.row)) label += L" · 선택 안 됨";
        }
    }
    if (selectionCount_ > 1) label += L" · " + std::to_wstring(selectionCount_) + L"통 선택";
    SetWindowTextW(window_,label.c_str());
    if (GetFocus() == window_)
        NotifyWinEvent(selectionChanged ? EVENT_OBJECT_FOCUS : EVENT_OBJECT_NAMECHANGE,window_,OBJID_CLIENT,CHILDID_SELF);
}

void MessageList::selected_status_changed() {
    invalidate_row(locate(selected_));
    announce_selection(false);
}

void MessageList::select_first_visible() {
    const auto row = nearest_visible_row(0);
    if (row >= 0) choose(locate(row),true);
}

void MessageList::set_waiting(bool waiting) {
    if (waiting_ == waiting) return;
    waiting_ = waiting;
    if (sections_.empty()) {
        announce_selection(false);
        InvalidateRect(window_,nullptr,FALSE);
    }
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

RECT MessageList::row_action(RECT row,ui::ToolIcon icon) const {
    const int size = core_->px(ui::metrics::compactToolbarControl);
    const LONG right = row.right - core_->px(2);
    const LONG middle = row.top + (row.bottom - row.top) / 2;
    const LONG top = icon == ui::ToolIcon::mailFlag ? middle - size : middle;
    return {right - size,top,right,top + size};
}

ui::ToolIcon MessageList::hit_action(int x,int y,Hit item) const {
    if (item.row < 0) return ui::ToolIcon::none;
    RECT row{};
    GetClientRect(window_,&row);
    row.right = ui::scroll_content_right(*core_,window_,row.right);
    row.top = static_cast<LONG>(row_top(item) - scrollTop_);
    row.bottom = row.top + rowHeight_;
    for (const auto icon : {ui::ToolIcon::mailFlag,ui::ToolIcon::remove}) {
        const auto bounds = row_action(row,icon);
        if (!PtInRect(&bounds,{x,y})) continue;
        const auto* message = read_(item.row);
        if (!message || message->readOnly || (icon == ui::ToolIcon::remove && message->inTrash))
            return ui::ToolIcon::none;
        return icon;
    }
    return ui::ToolIcon::none;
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
        c.text(dc,text,waiting_ ? L"메일 목록을 불러오는 중…" : L"표시할 메일이 없습니다",
            ui::Type::body,colors.muted,textFlags);
        return;
    }
    const auto start = hit(scrollTop_ + dirty.top);
    if (start.section < 0) return;
    const auto pad = c.px(ui::space::sm);
    const auto contentRight = ui::scroll_content_right(c,window_,client.right);
    const auto icon = c.px(ui::metrics::commandIcon);
    const auto line = c.px(c.body_text_size() + 4);
    const auto partyLine = line + c.px(partySizeIncrease);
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
            ui::draw_tool_icon(dc,c,closed ? ui::ToolIcon::next : ui::ToolIcon::chevronDown,
                {pad,(heading.top + heading.bottom - icon) / 2},colors.muted);
            c.text(dc,{group_title_left(c),heading.top,contentRight - pad,heading.bottom},group.day.label.c_str(),
                   ui::Type::strong,colors.text,textFlags);
            if (focused && focus_ == Hit{static_cast<int>(i),-1}) ui::frame(dc,heading,colors.focus,c.px(1));
        }
        const bool folding = static_cast<int>(i) == foldingSection_;
        if (closed && !folding) continue;
        const auto bottom = folding ? std::min<LONG>(dirty.bottom,heading.bottom + fold_.current.bottom) : dirty.bottom;
        if (bottom <= heading.bottom) continue;
        const int saved = folding ? SaveDC(dc) : 0;
        if (saved) IntersectClipRect(dc,0,heading.bottom,client.right,bottom);
        const auto first = i == static_cast<size_t>(start.section) && start.row >= 0 ? start.row : group.first;
        for (int row = first; row - group.first < group.day.count; ++row) {
            const auto top = relativeTop + groupHeight_ + std::int64_t(row - group.first) * rowHeight_;
            if (top >= bottom) break;
            const auto* item = read_(row);
            if (!item) continue;
            const RECT area{0,static_cast<LONG>(top),client.right,static_cast<LONG>(top) + rowHeight_};
            const bool selected = is_selected(row);
            const bool actions = !item->readOnly && selectionCount_ <= 1 && (selected || row == hover_.row);
            if (selected || row == hover_.row) ui::fill(dc,area,selected ? colors.pressed : colors.hover);
            ui::fill(dc,{0,area.bottom - c.px(1),area.right,area.bottom},colors.line);
            if (item->unread || selected) ui::fill(dc,{0,area.top,c.px(3),area.bottom - c.px(1)},colors.accent);
            if (focused && focus_.row == row) ui::frame(dc,area,colors.focus,c.px(1));
            const RECT content{area.left,area.top,contentRight,area.bottom};
            const auto right = row_action(content,ui::ToolIcon::mailFlag).left - c.px(ui::space::xs);
            const auto timeWidth = item->time.empty() ? 0L : std::clamp<LONG>((right - pad) / 2,0,c.px(82));
            const auto innerGap = c.px(messageLineGap);
            const auto folderHeight = showFolders_ ? line + innerGap : 0;
            const auto textStart = area.top + (rowHeight_ - partyLine - line - innerGap - folderHeight) / 2;
            const auto subjectTop = textStart + partyLine + innerGap;
            const auto partyEnd = std::max<LONG>(pad,right - timeWidth);
            partyStyle_.text(dc,{pad,textStart,partyEnd,textStart + partyLine},item->party.c_str(),
                ui::Type::body,colors.text,textFlags);
            c.text(dc,{partyEnd,textStart,right,textStart + partyLine},item->time.c_str(),
                ui::Type::body,colors.muted,(textFlags & ~DT_LEFT) | DT_RIGHT);
            c.text(dc,{pad,subjectTop,right,subjectTop + line},item->subject.c_str(),
                item->unread ? ui::Type::strong : ui::Type::body,
                item->unread && !c.high_contrast() ? colors.accent : colors.text,textFlags);
            if (showFolders_) {
                const auto folderTop = subjectTop + line + innerGap;
                c.text(dc,{pad,folderTop,right,folderTop + line},item->folder.c_str(),
                    ui::Type::smallCaption,colors.muted,textFlags);
            }
            for (const auto command : {ui::ToolIcon::mailFlag,ui::ToolIcon::remove}) {
                const bool flag = command == ui::ToolIcon::mailFlag;
                if (!flag && item->inTrash) continue;
                if (!actions && !(flag && item->flagged)) continue;
                const auto bounds = row_action(content,command);
                const bool hovered = row == hover_.row && command == hoverAction_;
                if (hovered) ui::fill(dc,bounds,colors.hover);
                ui::draw_tool_icon(dc,c,command,{(bounds.left + bounds.right - icon) / 2,
                    (bounds.top + bounds.bottom - icon) / 2},flag && item->flagged ? colors.accent : colors.muted);
            }
        }
        if (saved) RestoreDC(dc,saved);
    }
}

void MessageList::keyboard(WPARAM key) {
    if (sections_.empty()) return;
    if (key != VK_SPACE && key != VK_RETURN && key != VK_LEFT && key != VK_RIGHT) advance_fold(0);
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (key == 'A' && control && !shift && GetKeyState(VK_MENU) >= 0) {
        const auto& last = sections_.back();
        select_range(0,last.first + last.day.count);
        if (!selection_.empty()) {
            if (!is_selected(selectionAnchor_)) selectionAnchor_ = selection_.front().first;
            update_selection(locate(is_selected(focus_.row) ? focus_.row : selectionAnchor_),false);
        }
        return;
    }
    if (key == VK_SPACE && control && focus_.row >= 0) { choose(focus_,true,false,true); return; }
    if (key == VK_ESCAPE && selectionCount_ > 1) { choose(locate(selected_),true); return; }
    if ((key == VK_DELETE || key == 'Q' || key == 'U') &&
        (waiting_ || focus_.row < 0 || !is_selected(focus_.row))) return;
    if (selected_ >= 0 && (key == 'Q' || key == 'U') && control && !shift && GetKeyState(VK_MENU) >= 0) {
        action(key == 'Q' ? MessageListAction::markRead : MessageListAction::markUnread);
        return;
    }
    if (key == VK_DELETE && selected_ >= 0 && !shift && !control) {
        const auto* message = selectionCount_ == 1 ? read_(selected_) : nullptr;
        if (selectionCount_ > 1 || (message && !message->inTrash)) action(MessageListAction::trash);
        return;
    }
    if (key == VK_RETURN && focus_.row >= 0) {
        if (selectionCount_ <= 1) {
            if (focus_.row != selected_) choose(focus_,true);
            action(MessageListAction::open);
        }
        return;
    }
    if ((key == VK_SPACE || key == VK_RETURN) && focus_.section >= 0 && focus_.row < 0) {
        toggle(focus_.section);
        return;
    }
    if ((key == VK_LEFT || key == VK_RIGHT) && focus_.section >= 0) {
        if ((key == VK_RIGHT) == collapsed(sections_[focus_.section])) toggle(focus_.section);
        return;
    }
    if (key != VK_UP && key != VK_DOWN && key != VK_PRIOR && key != VK_NEXT && key != VK_HOME && key != VK_END) return;
    const auto navigate = [&](Hit target) {
        if (shift && target.section >= 0 && target.row < 0) {
            const bool forward = key != VK_UP && key != VK_PRIOR && key != VK_END;
            for (int i = target.section; i >= 0 && i < static_cast<int>(sections_.size()); i += forward ? 1 : -1) {
                const auto& group = sections_[i];
                if (collapsed(group) || (!forward && i == target.section && key != VK_END)) continue;
                target = {i,forward ? group.first : group.first + group.day.count - 1};
                break;
            }
        }
        if (control && !shift && target.section >= 0) {
            const auto previous = focus_;
            focus_ = target;
            ensure_visible(focus_);
            invalidate_row(previous);
            invalidate_row(focus_);
            announce_selection();
            return;
        }
        choose(target,true,shift);
    };
    const auto end = contentHeight_ - 1;
    if (key == VK_HOME || key == VK_END || focus_.section < 0) {
        auto target = hit(key == VK_END ? end : 0);
        if (key != VK_END && target.section >= 0 && !collapsed(sections_[target.section]))
            target.row = sections_[target.section].first;
        navigate(target);
        return;
    }
    const auto top = row_top(focus_);
    const auto& section = sections_[focus_.section];
    const auto height = focus_.row < 0 || collapsed(section) ? groupHeight_ : rowHeight_;
    const auto position = key == VK_UP ? top - 1 : key == VK_DOWN ? top + height :
        top + (key == VK_PRIOR ? -1 : 1) * std::max(rowHeight_,pageHeight_ - rowHeight_);
    navigate(hit(std::clamp<std::int64_t>(position,0,end)));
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
    if (message >= 0xc000 && message == ui::detail::BarSlide::message()) {
        if (wp == fold_.frameToken) advance_fold(lp);
        return 0;
    }
    if (message == WM_MOUSEWHEEL || message == WM_VSCROLL) advance_fold(0);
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
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS |
        (wp == VK_RETURN || wp == VK_ESCAPE ? DLGC_WANTMESSAGE : 0);
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && (dragOrigin_ || dragging_)) {
            pressedPreviewVersion_.reset();
            pressed_ = {};
            cancel_drag();
            return 0;
        }
        if ((wp != VK_DELETE && wp != 'Q' && wp != 'U') || !(lp & (LONG_PTR{1} << 30))) keyboard(wp);
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(window_);
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        pressed_ = item;
        pressedPreviewVersion_.reset();
        if (item.section < 0) return 0;
        if (item.row < 0) {
            if (scrollTop_ + y >= sections_[item.section].top + groupHeight_) return 0;
            if (x < group_title_left(*core_)) toggle(item.section);
            else {
                const auto previous = std::exchange(focus_,item);
                if (previous != item) announce_selection();
                invalidate_row(previous);
                invalidate_row(focus_);
            }
        } else {
            const bool extend = (wp & MK_SHIFT) != 0;
            const bool flip = (wp & MK_CONTROL) != 0;
            const auto command = selectionCount_ <= 1 && !extend && !flip ? hit_action(x,y,item) : ui::ToolIcon::none;
            const auto* row = command == ui::ToolIcon::mailFlag ? read_(item.row) : nullptr;
            if (item.row == hover_.row || item.row == selected_ || (row && row->flagged))
                pressedAction_ = command;
            if (pressedAction_ != ui::ToolIcon::none) SetCapture(window_);
            const bool allowDrag = !extend && !flip && pressedAction_ == ui::ToolIcon::none && !waiting_;
            deferSelection_ = allowDrag && selectionCount_ > 1 && is_selected(item.row);
            if (!deferSelection_) choose(item,false,extend,flip);
            if (allowDrag) {
                SetCapture(window_);
                if (GetCapture() == window_) dragOrigin_ = POINT{x,y};
            }
            if (!extend && !flip && pressedAction_ == ui::ToolIcon::none)
                pressedPreviewVersion_ = selectionVersion_;
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const int y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        if (pressedAction_ == ui::ToolIcon::none) {
            const POINT point{GET_X_LPARAM(lp),y};
            const auto version = std::exchange(pressedPreviewVersion_,{});
            const bool deferred = deferSelection_;
            if (std::exchange(dragging_,false)) {
                deferSelection_ = false;
                if (GetCapture() == window_) ReleaseCapture();
                send_drag_point(MessageListAction::dragDrop,point);
                return 0;
            }
            cancel_drag();
            RECT bounds{};
            GetClientRect(window_,&bounds);
            if (version && *version == selectionVersion_ && !(wp & (MK_SHIFT | MK_CONTROL)) &&
                PtInRect(&bounds,point) && item == pressed_ && item.row >= 0) {
                if (deferred) choose(item);
                if (item.row == selected_ && selectionCount_ == 1)
                    action(MessageListAction::previewClick);
            }
            return 0;
        }
        const auto command = item == pressed_ && hit_action(GET_X_LPARAM(lp),y,item) == pressedAction_ ?
            pressedAction_ : ui::ToolIcon::none;
        pressedAction_ = ui::ToolIcon::none;
        if (GetCapture() == window_) ReleaseCapture();
        if (waiting_) return 0;
        if (command == ui::ToolIcon::remove) action(MessageListAction::trash);
        else if (command == ui::ToolIcon::mailFlag) action(MessageListAction::flag);
        return 0;
    }
    case WM_CAPTURECHANGED: case WM_CANCELMODE:
        pressedAction_ = ui::ToolIcon::none;
        pressedPreviewVersion_.reset();
        cancel_drag();
        break;
    case WM_LBUTTONDBLCLK: {
        if (pressed_.section < 0) return handle(WM_LBUTTONDOWN,wp,lp);
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        const auto item = hit(scrollTop_ + y);
        if (item != pressed_) return 0;
        if (item.row < 0) {
            // Windows replaces the second button-down with a double-click.
            // The chevron responds to both presses; the title only toggles here.
            if (scrollTop_ + y < sections_[item.section].top + groupHeight_) toggle(item.section);
            return 0;
        }
        if (!(wp & (MK_SHIFT | MK_CONTROL)) && hit_action(x,y,item) == ui::ToolIcon::none) {
            choose(item);
            action(MessageListAction::open);
        }
        return 0;
    }
    case WM_CONTEXTMENU: {
        if (waiting_) return 0;
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if (lp == -1) {
            if (focus_.row < 0 || !is_selected(focus_.row)) return 0;
            const auto selected = focus_;
            point = {core_->px(ui::space::sm),static_cast<LONG>(row_top(selected) - scrollTop_ + groupHeight_)};
            ClientToScreen(window_,&point);
        } else {
            POINT client = point;
            ScreenToClient(window_,&client);
            const auto item = hit(scrollTop_ + client.y);
            if (item.row < 0) return 0;
            if (!is_selected(item.row)) choose(item);
        }
        SendMessageW(GetParent(window_),messageListAction,static_cast<WPARAM>(MessageListAction::contextMenu),
                     MAKELPARAM(point.x,point.y));
        return 0;
    }
    case WM_MOUSEMOVE: {
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (dragOrigin_ && (wp & MK_LBUTTON) &&
            (std::abs(x-dragOrigin_->x) >= GetSystemMetricsForDpi(SM_CXDRAG,core_->dpi()) ||
             std::abs(y-dragOrigin_->y) >= GetSystemMetricsForDpi(SM_CYDRAG,core_->dpi()))) {
            dragOrigin_.reset();
            deferSelection_ = false;
            pressedPreviewVersion_.reset();
            pressed_ = {};
            dragging_ = SendMessageW(GetParent(window_),messageListAction,static_cast<WPARAM>(MessageListAction::dragStart),0) != 0;
            if (!dragging_ && GetCapture() == window_) ReleaseCapture();
        }
        if (dragging_) {
            send_drag_point(MessageListAction::dragMove,{x,y});
            return 0;
        }
        const auto item = hit(scrollTop_ + y);
        const auto command = selectionCount_ <= 1 ? hit_action(x,y,item) : ui::ToolIcon::none;
        if (item != hover_ || command != hoverAction_) {
            if (hover_ != item) invalidate_row(hover_);
            hover_ = item;
            hoverAction_ = command;
            ui::update_tooltip(window_,command == ui::ToolIcon::remove ? L"휴지통으로 이동" :
                command == ui::ToolIcon::mailFlag ? L"중요 표시 전환" : L"");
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
            if (GetScrollInfo(window_,SB_VERT,&info)) scroll_to(ui::scroll_track_position(window_,SB_VERT,info) * scrollScale_);
            break;
        }
        }
        return 0;
    }
    return DefWindowProcW(window_,message,wp,lp);
}
}
