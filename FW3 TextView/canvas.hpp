#pragma once

#include "document.hpp"
#include "Fw3Ui.hpp"
#include "file_state.hpp"
#include "find.hpp"
#include "wheel_scroll.hpp"
#include <array>
#include <optional>
#include <set>
#include <unordered_map>

namespace fw3::text {

class Canvas {
public:
    explicit Canvas(const ui::Context& ui) : ui_(ui) {}
    ~Canvas();
    bool create(HWND parent, HINSTANCE instance);
    HWND hwnd() const noexcept { return hwnd_; }
    void display(const Document* doc, bool preview, size_t sourceLine = 0);
    void appearance(int bodySize);
    void set_text_size(int bodySize);
    void set_wrap(bool enabled);
    void set_smooth_scroll(bool enabled) { cancel_scroll(); smoothScroll_ = enabled; }
    size_t first_line() const;
    std::optional<TextRange> selection() const;
    void clear_selection();
    struct SourceSelection {
        size_t first{}, last{};
        std::wstring prefix, suffix;
    };
    SourceSelection markdown_selection(bool paste) const;
    std::function<void()> pasteMarkdown;
    std::wstring selected_content(size_t maxUnits) const;
    void set_spacing(unsigned percent, unsigned tab, bool separators);
    void set_colors(COLORREF foreground, COLORREF background, COLORREF highlight);
    void set_marks(std::span<const Mark> marks);
    void set_find(const FindIndex* index, std::optional<FindMatch> active = {}, uint32_t pendingLength = 0);
    size_t first_row() const noexcept;
    void reveal_match(FindMatch hit);
    void go_to_preview_row(size_t row);
    void toggle_fold(size_t row);

private:
    struct Piece { std::wstring_view text; unsigned ink; size_t offset; };
    struct WrapLine { std::vector<Piece> pieces; int width{}; int indent{}; };
    struct WrappedCell {
        std::vector<WrapLine> lines;
        int leadingWidth{};
        bool leading = true;
    };
    struct WrappedRow { std::vector<WrappedCell> cells; int height = 1; };

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp);
    LRESULT message(UINT message, WPARAM wp, LPARAM lp);
    void update();
    void paint(HDC dc, RECT area);
    void draw_row(HDC dc, RECT area, size_t index);
    COLORREF draw_row_base(HDC dc, RECT area, size_t index, bool showNumber);
    void draw_wrapped_row(HDC dc, RECT area, int index, int first, const WrappedRow& layout);
    const WrappedRow& wrapped_row(HDC dc, int index);
    void wrap_span(HDC dc, WrappedCell& cell, std::wstring_view text, unsigned ink, unsigned heading, int width,
                   size_t offset = 0);
    void scroll_wrapped(int delta);
    void scroll_lines(int delta);
    void scroll_pixels(int delta);
    void cancel_scroll();
    int pixelOffset_{};
    int draw_run(HDC dc, std::wstring_view text, unsigned ink, unsigned heading, int x,
                 int y, int right, COLORREF selection, int origin, std::optional<TextPoint> point = {});
    struct Fragment {
        TextPoint point;
        std::wstring_view text;
        HFONT font;
        int x, y, width, right;
    };
    void annotate_fragment(HDC dc, const Fragment& part, const wchar_t* glyphs, int baseline,
                           int height, int right, COLORREF foreground);
    std::optional<TextPoint> text_hit(LPARAM point) const;
    std::wstring selected_text(const TextRange& range, size_t maxUnits = SIZE_MAX) const;
    size_t preview_index(size_t row) const noexcept;
    void rebuild_visible_rows();
    HFONT font(unsigned ink, unsigned heading);
    void clear_fonts();
    void update_font_metrics();
    void scroll(int bar, int action);
    void move(int bar, int position);
    void key(WPARAM key);
    void copy() const;
    size_t line_number(size_t row) const;
    int rows() const;
    int page() const;
    void fit_wrapped_columns();
    int cell_width(size_t index) const;
    int content_width(HDC dc, const std::vector<Run>& runs, unsigned ink, int limit);
    int mouse_row(LPARAM point) const;

    const ui::Context& ui_;
    HWND hwnd_{};
    const Document* doc_{};
    bool preview_{};
    bool updating_{};
    bool wrap_{};
    int wrapWidth_{}, topPart_{};
    int top_{}, left_{}, gutter_{}, lineHeight_{}, unit_{}, charWidth_{}, monoWidth_{};
    int anchor_ = -1, selected_ = -1;
    int wheel_{}, horizontalWheel_{};
    WheelScroll motion_;
    bool smoothScroll_{};
    COLORREF foreground_ = CLR_INVALID, background_ = CLR_INVALID, highlight_ = CLR_INVALID;
    unsigned linePercent_ = 100, tabWidth_ = 4;
    bool separators_{};
    int bodySize_ = ui::metrics::bodyText;
    std::array<HFONT, 7 * 16> fonts_{};
    std::unordered_map<size_t, size_t> asciiPrefixes_;
    std::unordered_map<int, WrappedRow> wrappedRows_;
    std::vector<int> wrappedColumns_;
    std::vector<int> hitRows_;
    std::vector<Fragment> fragments_;
    std::optional<TextPoint> textAnchor_, textEnd_;
    bool draggingText_{};
    std::span<const Mark> marks_;
    const FindIndex* find_{};
    std::optional<FindMatch> activeMatch_;
    uint32_t pendingLength_{};
    std::set<size_t> folded_;
    std::vector<size_t> visibleRows_;
};

} // namespace fw3::text
