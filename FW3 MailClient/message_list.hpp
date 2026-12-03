#pragma once

#include "Fw3Ui.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace mail {

struct MessageListRow {
    std::wstring party, subject, time;
    bool unread{};
};

struct MessageListDay {
    std::string key;
    std::wstring label;
    int count{};
};

enum class MessageListAction : UINT { selection = 1, open, trash, contextMenu };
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
    void replace(std::vector<MessageListDay> days, int selected, bool sameFolder, bool preserveScroll);
    [[nodiscard]] int selected() const noexcept { return selected_; }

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
    void recalculate();
    void sync_scrollbar();
    void scroll_to(std::int64_t top);
    void ensure_visible(Hit item);
    void toggle(int section);
    void choose(Hit item, bool reveal = false);
    void invalidate_row(Hit item) const;
    void action(MessageListAction action);
    void keyboard(WPARAM key);
    [[nodiscard]] bool collapsed(const Section& item) const;
    [[nodiscard]] Hit hit(std::int64_t y) const;
    [[nodiscard]] Hit locate(int row) const;
    [[nodiscard]] std::int64_t row_top(Hit item) const;
    [[nodiscard]] fw3::ui::ToolIcon hit_action(int x, int y, Hit item) const;
    [[nodiscard]] RECT row_action(RECT row) const;

    HWND window_{};
    const fw3::ui::Context* core_{};
    std::function<const MessageListRow*(int)> read_;
    std::vector<Section> sections_;
    std::unordered_set<std::string> collapsed_;
    Hit focus_, hover_;
    Hit pressed_;
    fw3::ui::ToolIcon pressedAction_{fw3::ui::ToolIcon::none};
    fw3::ui::ToolIcon hoverAction_{fw3::ui::ToolIcon::none};
    int selected_{-1}, rowHeight_{}, groupHeight_{}, pageHeight_{}, wheel_{};
    std::int64_t contentHeight_{}, scrollTop_{}, scrollScale_{1};
    HDC buffer_{};
    HBITMAP bitmap_{};
    HGDIOBJ originalBitmap_{};
    SIZE bufferSize_{};
};
}
