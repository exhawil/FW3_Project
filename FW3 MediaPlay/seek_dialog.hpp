#pragma once

#define IDD_ENCODING 670
#define IDC_ENCODING 671
#define IDD_VISUAL 620
#define IDC_VISUAL 630
#define IDC_TITLE 660
#define IDC_RESET 661
#define IDD_LAYER 510
#define IDC_FX_ERROR 511
#define IDC_FX_NOISE 512
#define IDC_FX_REVERSE 513
#define IDC_FX_PLAY 514
#define IDC_FX_FIRST 520
#define IDD_SEEK_TIME 200
#define IDC_SEEK_TIME 201
#define IDC_SEEK_ERROR 202

#ifndef RC_INVOKED
#include "Fw3Ui.hpp"

#include <optional>
#include <functional>

namespace fw3::media {

struct AudioJob;
bool choose_encoding(HWND,HINSTANCE,ui::Theme,AudioJob&);
struct Layer;
enum class EditMode { layer, range, silence, effects };
bool change_visual(HWND,HINSTANCE,ui::Theme,Layer&,std::function<void(const Layer&,bool)>);
bool change_layer(HWND owner,HINSTANCE instance,ui::Theme theme,Layer& layer,EditMode mode,
                  std::function<void(const Layer&,bool)> listen={});

std::optional<double> choose_seek_time(HWND owner, HINSTANCE instance, ui::Theme theme,
                                       double current, double duration);

}
#endif
