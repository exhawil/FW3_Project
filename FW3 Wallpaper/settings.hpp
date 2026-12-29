#pragma once
#include "Fw3Ui.hpp"
#include "desktop.hpp"
#include "clock_options.hpp"
#include "widget_data.hpp"
#include <array>
#include <string>

void manage_profiles(HWND owner, HWND controller, fw3::ui::Theme theme);

struct Preferences {
    fw3::ui::Theme theme = fw3::ui::Theme::dark;
    ClockOptions clock;
    std::wstring monitorId;
    WidgetLayout widgets;
    std::wstring weatherCity;
    void load();
    bool save() const;
};

class SettingsWindow {
public:
    bool show(HINSTANCE instance, HWND controller, Preferences& prefs, const WidgetData& widgetData);
    void refresh();
    void refresh_monitors();
    void refresh_clock_options();
    void refresh_widgets();
    void refresh_widget_preview(unsigned changes = ~0u);
    void refresh_weather_city();
    ~SettingsWindow();
    bool visible() const { return IsWindowVisible(window_) != FALSE; }

private:
    static LRESULT CALLBACK wndproc(HWND, UINT, WPARAM, LPARAM);
    void layout();
    void prepare_theme();
    void paint();
    LRESULT message(UINT, WPARAM, LPARAM);
    void update_duration();
    bool create_widget_options(HINSTANCE instance);
    void report_error(const wchar_t* text) const;

    HWND window_{}, controller_{}, settingsButton_{}, applyButton_{}, fullscreenButton_{}, duration_{}, durationLabel_{};
    HWND frameRateList_{}, frameRateLabel_{};
    std::array<HWND, 4> switches_{};
    HWND monitorList_{}, monitorLabel_{};
    HWND profilesButton_{}, layoutMode_{}, layoutLabel_{}, cityEdit_{}, cityLabel_{}, citySave_{}, weatherCredit_{}, weatherCreditLabel_{};
    std::array<HWND, 4> slotLists_{}, slotLabels_{};
    RECT preview_{};
    std::vector<DisplayMonitor> monitors_;
    Preferences* prefs_{};
    const WidgetData* widgetData_{};
    fw3::ui::Context ui_;
};
