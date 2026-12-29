#pragma once
#include "Fw3Ui.hpp"

namespace fw3::ui {
enum class DockSide : DWORD { left, right, floating };
struct DockPlacement {
    DockSide side=DockSide::right;
    DockSide returnSide=DockSide::right;
    DWORD visible=1;
    RECT floating{};
};

inline constexpr UINT dock_pane_layout=WM_APP+61;
inline constexpr UINT dock_pane_changed=WM_APP+62;

class DockPane final {
public:
    ~DockPane();
    bool create(HWND owner,int id,const wchar_t* title,SIZE minimum,SIZE preferred,bool canHide=true);
    void restore(DockPlacement placement);
    void set_visible(bool visible);
    void set_collapsed(bool collapsed);
    void set_side(DockSide side);
    void set_detail(int count);
    void style(Theme theme);
    void place(RECT area);
    RECT body() const;
    HWND window() const { return window_; }
    HWND floating_window() const { return floating_; }
    const Context& ui() const { return ui_; }
    DockPlacement placement() const { return placement_; }
    bool collapsed() const { return collapsed_; }
    int header_height(UINT dpi) const { return scale(header,dpi); }
    bool docked(DockSide side) const { return placement_.visible && placement_.side==side; }
private:
    static constexpr int header=32;
    HWND owner_{}, window_{}, floating_{}, menu_{}, close_{}, collapse_{};
    Context ui_;
    Theme theme_{};
    DockPlacement placement_{};
    SIZE minimum_{}, preferred_{};
    const wchar_t* title_{};
    int id_{}, count_{}, headerWidth_{};
    POINT drag_{};
    bool dragging_{}, moving_{}, switching_{}, canHide_{true}, collapsed_{};

    bool ensure_float();
    void place_float(const POINT* at=nullptr);
    int collapsed_height(UINT dpi) const;
    void remember_float();
    void change_side(DockSide side,const POINT* at=nullptr);
    void apply_visibility();
    void notify(UINT message);
    void show_menu(POINT screen,HWND trigger=nullptr);
    void size();
    void paint(HDC dc);
    void drop();
    LRESULT pane_message(UINT,WPARAM,LPARAM);
    LRESULT float_message(UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK pane_proc(HWND,UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK float_proc(HWND,UINT,WPARAM,LPARAM);
};
}
