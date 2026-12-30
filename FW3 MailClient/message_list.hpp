#pragma once

#include "Fw3Ui.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace mail {

struct MessageListRow {
    std::wstring party, subject, time;
    bool unread{}, flagged{}, inTrash{};
    std::wstring folder;
    bool readOnly{};
};

struct MessageListDay {
    std::string key;
    std::wstring label;
    int count{};
};

struct MessageListAnchor {
    int row{-1};
    int offset{};
    std::optional<std::string> group;
};

struct MessageListGroup {
    std::string_view key;
    int first;
};

struct MessageRange {
    int first{}, end{};
    friend bool operator==(MessageRange,MessageRange) = default;
};

enum class MessageListAction : UINT { selection = 1, open, trash, contextMenu, flag, markRead, markUnread, previewClick,
    dragStart, dragMove, dragDrop, dragCancel };
inline constexpr UINT messageListAction = WM_APP + 154;

class MessageList final {
public:
    MessageList() = default;
    ~MessageList();
    MessageList(const MessageList&) = delete;
    MessageList& operator=(const MessageList&) = delete;

    HWND create(HWND owner, const fw3::ui::Context& core, int id,
                std::function<const MessageListRow*(int)> read);
    void appearance();
    void replace(std::vector<MessageListDay> days, int selected, bool sameFolder, bool preserveScroll,
                 bool revealSelection, const MessageListAnchor& anchor, int fallback = -1, bool showFolders = false);
    [[nodiscard]] MessageListAnchor viewport_anchor() const;
    [[nodiscard]] std::optional<MessageListGroup> group_at(int row) const;
    [[nodiscard]] int selected() const noexcept { return selected_; }
    [[nodiscard]] int selection_count() const noexcept { return selectionCount_; }
    [[nodiscard]] std::uint64_t selection_version() const noexcept { return selectionVersion_; }
    [[nodiscard]] const std::vector<MessageRange>& selection_ranges() const noexcept { return selection_; }
    void selected_status_changed();
    void select_first_visible();
    void set_waiting(bool waiting);

private:
    struct Section {
        MessageListDay day;
        int first{};
        std::int64_t top{};
    };
    struct Hit {
        int section{-1}, row{-1};
        friend bool operator==(Hit,Hit) = default;
    };

    static LRESULT CALLBACK procedure(HWND hwnd,UINT message,WPARAM wp,LPARAM lp);
    LRESULT handle(UINT message,WPARAM wp,LPARAM lp);
    void draw(HDC dc,RECT dirty);
    void recalculate(const MessageListAnchor& anchor = {});
    void sync_scrollbar();
    void scroll_to(std::int64_t top);
    void ensure_visible(Hit item);
    void toggle(int section);
    void advance_fold(LPARAM available);
    void choose(Hit item, bool reveal = false, bool extend = false, bool flip = false);
    void select_range(int first,int end);
    void remove_range(int first,int end);
    void update_selection(Hit focus,bool reveal);
    [[nodiscard]] bool is_selected(int row) const;
    void announce_selection(bool selectionChanged = true);
    void invalidate_row(Hit item) const;
    void action(MessageListAction action);
    void cancel_drag();
    void send_drag_point(MessageListAction action,POINT point);
    void keyboard(WPARAM key);
    [[nodiscard]] bool collapsed(const Section& item) const;
    [[nodiscard]] Hit hit(std::int64_t y) const;
    [[nodiscard]] Hit locate(int row) const;
    [[nodiscard]] int nearest_visible_row(int row) const;
    [[nodiscard]] std::int64_t row_top(Hit item) const;
    [[nodiscard]] fw3::ui::ToolIcon hit_action(int x, int y, Hit item) const;
    [[nodiscard]] RECT row_action(RECT row, fw3::ui::ToolIcon icon) const;

    HWND window_{};
    const fw3::ui::Context* core_{};
    fw3::ui::Context partyStyle_;
    std::function<const MessageListRow*(int)> read_;
    std::vector<Section> sections_;
    std::vector<MessageRange> selection_;
    std::uint64_t selectionVersion_{};
    std::unordered_set<std::string> collapsed_;
    fw3::ui::detail::BarSlide fold_;
    int foldingSection_{-1};
    Hit focus_, hover_;
    Hit pressed_;
    std::optional<POINT> dragOrigin_;
    bool dragging_{}, deferSelection_{};
    std::optional<std::uint64_t> pressedPreviewVersion_;
    fw3::ui::ToolIcon pressedAction_{fw3::ui::ToolIcon::none};
    fw3::ui::ToolIcon hoverAction_{fw3::ui::ToolIcon::none};
    int selected_{-1}, selectionAnchor_{-1}, selectionCount_{}, rowHeight_{}, groupHeight_{}, pageHeight_{}, wheel_{};
    bool waiting_{}, showFolders_{};
    void measure_rows();
    std::int64_t contentHeight_{}, scrollTop_{}, scrollScale_{1};
    HDC buffer_{};
    HBITMAP bitmap_{};
    HGDIOBJ originalBitmap_{};
    SIZE bufferSize_{};
};
}
