#pragma once
#include "Fw3Ui.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace fw3::ui {
inline constexpr UINT color_picker_changed=WM_APP+63;
inline constexpr UINT color_picker_slot_menu=WM_APP+64;
inline constexpr UINT color_picker_drag_end=WM_APP+65;
enum class ColorSlot : unsigned { primary, secondary };
enum class PaletteAction { cancelled, automatic, custom, color };
struct PaletteChoice {
    PaletteAction action{};
    std::uint32_t argb{};
};

PaletteChoice choose_palette(HWND owner,HWND anchor,const Context& ui,const wchar_t* automaticLabel,
                             std::optional<std::uint32_t> current,std::span<const std::uint32_t> recent) noexcept;

class ColorPicker final {
public:
    static constexpr int compactHeight = 132;
    static constexpr int dualWidth = 264;
    ~ColorPicker();
    bool create(HWND parent,HWND notificationTarget,const Context& ui,int id,
                const wchar_t* primary=nullptr,const wchar_t* secondary=nullptr,bool slotMenus=false,
                bool withAlpha=true);
    void place(RECT bounds);
    void add_quick_colors(std::span<const std::uint32_t> recent = {});
    void refresh_style();
    void set_color(std::uint32_t argb);
    void set_compact(bool enabled);
    void set_live_input(bool enabled) noexcept { liveInput_ = enabled; }
    bool has_valid_hex() const;
    std::uint32_t color() const;
    std::uint32_t color(ColorSlot slot) const { return colors_[unsigned(slot)]; }
    void select_slot(ColorSlot slot);
    void swap_colors();
    HWND window() const { return window_; }
    HWND text_field() const { return hex_; }
    bool is_text_field(HWND target) const;
private:
    HWND window_{},notification_{},hex_{},hue_{},alpha_{};
    std::array<HWND,2> swatches_{};
    std::array<HWND,2> alphaButtons_{};
    std::array<HWND,4> channels_{};
    std::array<RECT,4> channelLabels_{};
    int openAlpha_=-1;
    UINT sliderRelease_{};
    HWND sliderTip_{};
    bool tipAlpha_{};
    int tipValue_=-1;
    POINT tipPosition_{};
    std::array<HWND,14> quickColors_{};
    std::array<std::uint32_t,14> quickValues_{};
    std::array<std::array<wchar_t,24>,7> recentLabels_{};
    std::array<std::uint32_t,2> colors_{0xff167b72u,0xff24384cu};
    std::array<int,2> slotHues_{168,210};
    ColorSlot active_{};
    const Context* ui_{};
    RECT square_{},swatch_{},hueLabel_{},alphaLabel_{};
    int id_{},h_{168},s_{82},v_{48},a_{255},renderedHue_{-1};
    UINT dragButton_{};
    bool writing_{};
    bool liveInput_{};
    bool compact_{};
    bool slotMenus_{};
    std::uint32_t rgb_{0x167b72};
    std::array<std::uint32_t,128*128> pixels_{};
    std::array<std::uint32_t,180> hues_{};

    void render_square();
    void layout();
    void paint(HDC dc,RECT dirty);
    void choose(POINT p,bool hueChanged=false);
    void set_sv(int saturation,int value,bool hueChanged=false);
    POINT marker_position() const;
    void invalidate_marker(POINT point);
    void changed();
    void publish();
    void load_color(std::uint32_t argb,int slotHue=-1);
    void sync_swatches();
    void write_hex();
    void sync_channels(HWND skip=nullptr);
    void read_channel(unsigned index,bool commit);
    void toggle_alpha(int index);
    void slide(HWND slider,POINT point);
    void slider_tip(HWND slider,POINT point,int value);
    std::optional<std::uint32_t> parse_hex() const;
    bool read_hex(bool normalize = true);
    void paint_slider(HWND control,HDC dc);
    LRESULT message(UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK hex_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    static LRESULT CALLBACK slider_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
};
}
