#pragma once

#include "Fw3Ui.hpp"
#include <windows.h>
#include <memory>

namespace fw3::transfer {

class AndroidToolbar {
public:
    AndroidToolbar(HWND viewer, ui::Theme theme);
    ~AndroidToolbar();
    AndroidToolbar(const AndroidToolbar&) = delete;
    AndroidToolbar& operator=(const AndroidToolbar&) = delete;
    void set_theme(ui::Theme theme);
    [[nodiscard]] bool attached() const noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

HWND android_viewer_window(HANDLE process) noexcept;

}
