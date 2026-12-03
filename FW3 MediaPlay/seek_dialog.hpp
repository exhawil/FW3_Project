#pragma once

#define IDD_SEEK_TIME 200
#define IDC_SEEK_TIME 201
#define IDC_SEEK_ERROR 202

#ifndef RC_INVOKED
#include "Fw3Ui.hpp"

#include <optional>

namespace fw3::media {

std::optional<double> choose_seek_time(HWND owner, HINSTANCE instance, ui::Theme theme,
                                       double current, double duration);

}
#endif
