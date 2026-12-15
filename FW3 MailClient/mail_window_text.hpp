#pragma once

#include <windows.h>
#include <string>

namespace mail {
inline std::wstring window_text(HWND control) {
    std::wstring value(static_cast<size_t>(GetWindowTextLengthW(control)) + 1,L'\0');
    value.resize(GetWindowTextW(control,value.data(),static_cast<int>(value.size())));
    return value;
}
}
