#pragma once

#include "pdf.hpp"
#include "Fw3Ui.hpp"
#include "wheel_scroll.hpp"
#include <deque>
#include <optional>

namespace fw3::text {

inline constexpr UINT pdf_view_changed = WM_APP + 2;

class PdfView {
public:
    explicit PdfView(const ui::Context& ui) : ui_(ui) {}
    bool create(HWND parent, HINSTANCE instance);
    HWND hwnd() const noexcept { return hwnd_; }
    void appearance();
    void display(std::shared_ptr<const PdfDocument> document, size_t page, PdfFit fit, bool facing = false);
    void go_to(size_t page);
    void navigate_history(bool forward);
    void step(int direction);
    void set_fit(PdfFit fit, double zoom = 1);
    void set_facing(bool facing);
    void set_continuous(bool enabled);
    void set_smooth_scroll(bool enabled) { motion_.cancel(); smoothScroll_ = enabled; }
    bool continuous() const noexcept { return continuous_; }
    void append_matches(std::vector<PdfMatch> matches);
    const std::vector<PdfMatch>& matches() const noexcept { return matches_; }
    void clear_matches();
    void reveal_match(size_t index, bool remember);
    void set_marks(std::vector<PdfMark> marks);
    std::vector<PdfMark> selection_marks(unsigned color) const;
    void clear_selection();
    void zoom(int steps);
    size_t page() const noexcept { return page_ + 1; }
    size_t last_page() const noexcept;
    bool facing() const noexcept { return options_.facing; }
    PdfFit fit() const noexcept { return options_.fit; }
    int percent() const noexcept;
    bool failed() const noexcept { return failed_; }
    bool pending() const noexcept;
    const wchar_t* text_notice() const noexcept;

private:
    struct Job;
    struct TextJob;
    struct LayoutJob;
    struct PageRow { int64_t top; LONG width, height; };
    struct Location {
        uint32_t page{};
        int left{}, top{};
        bool operator==(const Location&) const = default;
    };
    struct TextPoint { unsigned sheet; int x, y; };
    struct TextDrag {
        TextPoint start, end;
        POINT origin;
        std::optional<int> anchor;
        bool moved{};
    };
    struct CachedPage {
        std::shared_ptr<const PdfBitmap> bitmap;
        PdfOptions options;
        uint32_t page;
        bool preview;
    };
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    void change_page(size_t page);
    Location location() const noexcept;
    void remember_location();
    void restore_location(Location target);
    bool continuous_ready() const noexcept { return continuous_ && !rows_.empty(); }
    void finish_layout();
    void update_continuous(RECT client);
    void scroll_continuous(int64_t position);
    void render_continuous();
    uint32_t page_at(int64_t offset) const noexcept;
    RECT continuous_bounds(uint32_t page, RECT client) const noexcept;
    int64_t scroll_limit(RECT client) const noexcept;
    double scroll_unit(RECT client) const noexcept;
    void update();
    void schedule(bool immediate = false);
    void render();
    void finish_render(std::shared_ptr<Job>& slot);
    void start_render(uint32_t page, bool preview, std::shared_ptr<Job>& slot);
    void paint(HDC dc, RECT area);
    void paint_bitmap(HDC dc, const PdfBitmap& bitmap, uint32_t page, RECT bounds, RECT clip);
    void paint_overlays(HDC dc, const PdfBitmap& bitmap, uint32_t page, RECT bounds, RECT clip) const;
    void move(int bar, int position);
    void scroll(int bar, unsigned action);
    void wheel(int delta, bool horizontal, bool control);
    void scroll_pixels(int delta);
    SIZE page_pixels() const noexcept;
    RECT bitmap_bounds(RECT client) const noexcept;
    RECT sheet_bounds(unsigned sheet, RECT bounds) const noexcept;
    static RECT sheet_bounds(const PdfBitmap& bitmap, unsigned sheet, RECT bounds) noexcept;
    const PdfBitmap* selection_bitmap() const noexcept;
    RECT selection_bitmap_bounds(RECT client) const noexcept;
    std::optional<uint32_t> link_at(POINT point) const noexcept;
    std::optional<TextPoint> text_point(POINT point, bool clamp) const noexcept;
    void start_selection(POINT point);
    void load_selection_text(unsigned firstSheet);
    void extend_selection(POINT point);
    void update_selection();
    void reset_text();
    RECT selection_bounds() const noexcept;
    void copy_selection() const;
    void reveal_pending();
    const CachedPage* cached(uint32_t page, bool full = false) const;
    const CachedPage* visible_page(uint32_t page) const;
    void remember(CachedPage page);
    void show_page(const CachedPage& page);

    const ui::Context& ui_;
    HWND hwnd_{};
    std::shared_ptr<const PdfDocument> document_;
    std::shared_ptr<Job> job_, prefetch_;
    PdfOptions options_;
    PdfOptions shownOptions_;
    std::optional<PdfOptions> rendered_;
    std::shared_ptr<const PdfBitmap> bitmap_;
    std::optional<uint32_t> shownPage_;
    std::deque<CachedPage> cache_;
    std::shared_ptr<TextJob> textJob_;
    std::optional<TextDrag> textDrag_;
    std::array<std::vector<std::pair<int, int>>, 2> selectedText_;
    std::array<std::vector<PdfTextBox>, 2> selectionBoxes_;
    std::vector<PdfMatch> matches_;
    std::vector<PdfMark> marks_;
    std::optional<size_t> activeMatch_;
    std::vector<Location> back_, forward_;
    std::optional<Location> pendingLocation_;
    std::shared_ptr<LayoutJob> layoutJob_;
    std::vector<PdfSize> sizes_;
    std::vector<PageRow> rows_;
    std::optional<PdfOptions> rowOptions_;
    int64_t continuousTop_{}, continuousExtent_{};
    LONG continuousWidth_{};
    uint32_t selectionPage_{};
    uint32_t page_{};
    int left_{}, top_{}, verticalWheel_{}, horizontalWheel_{}, pageWheel_{}, zoomWheel_{};
    WheelScroll motion_;
    bool smoothScroll_{};
    int direction_ = 1;
    bool failed_{}, updating_{};
    bool continuous_{}, revealMatch_{};
};

} // namespace fw3::text
