#pragma once
#include "Fw3Ui.hpp"
#include "desktop.hpp"
#include "clock_options.hpp"
#include <array>
#include <string>

struct Preferences {
    fw3::ui::Theme theme = fw3::ui::Theme::dark;
    ClockOptions clock;
    std::wstring monitorId;
    void load();
    bool save() const;
};

class SettingsWindow {
public:
    bool show(HINSTANCE instance, HWND controller, Preferences& prefs);
    void refresh();
    void refresh_monitors();
    void refresh_clock_options();
    ~SettingsWindow();
    bool visible() const { return IsWindowVisible(window_) != FALSE; }

private:
    static LRESULT CALLBACK wndproc(HWND, UINT, WPARAM, LPARAM);
    void layout();
    void prepare_theme();
    void paint();
    LRESULT message(UINT, WPARAM, LPARAM);
    void update_duration();
    void report_error(const wchar_t* text) const;

    HWND window_{}, controller_{}, settingsButton_{}, applyButton_{}, duration_{}, durationLabel_{};
    HWND frameRateList_{}, frameRateLabel_{};
    std::array<HWND, 4> switches_{};
    HWND monitorList_{}, monitorLabel_{};
    std::vector<DisplayMonitor> monitors_;
    Preferences* prefs_{};
    fw3::ui::Context ui_;
};
