#pragma once
#include "Fw3Ui.hpp"

namespace toolbar {
enum class Glyph { Switch, Plain, Apply };
void attach(HWND button, Glyph glyph, const fw3::ui::Context& core);
}
