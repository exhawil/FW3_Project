#pragma once

#include <windows.h>
#include <commctrl.h>

namespace fw3::ui {
namespace list_keyboard {
inline bool navigation_key(WPARAM key) noexcept {
    return key == VK_UP || key == VK_DOWN || key == VK_PRIOR || key == VK_NEXT ||
           key == VK_HOME || key == VK_END;
}

struct NavigationPaint {
    RECT dirty{};
    bool needsPaint{};
};

inline LRESULT CALLBACK defer_paint(HWND list,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(list,defer_paint,id);
    } else if (message == WM_KEYDOWN && !data && navigation_key(wp)) {
        NavigationPaint paint;
        SetWindowSubclass(list,defer_paint,id,reinterpret_cast<DWORD_PTR>(&paint));
        const auto result = DefSubclassProc(list,message,wp,lp);
        DWORD_PTR current{};
        if (GetWindowSubclass(list,defer_paint,id,&current)) {
            SetWindowSubclass(list,defer_paint,id,0);
            if (paint.needsPaint) InvalidateRect(list,&paint.dirty,TRUE);
        }
        return result;
    } else if (message == WM_PAINT && data) {
        RECT dirty{};
        if (GetUpdateRect(list,&dirty,FALSE)) {
            // Process navigation first so pending input need not wait for a synchronous redraw.
            auto& paint = *reinterpret_cast<NavigationPaint*>(data);
            UnionRect(&paint.dirty,&paint.dirty,&dirty);
            paint.needsPaint = true;
            ValidateRect(list,&dirty);
            return 0;
        }
    }
    return DefSubclassProc(list,message,wp,lp);
}
}

inline void defer_list_keyboard_paint(HWND list) noexcept {
    SetWindowSubclass(list,list_keyboard::defer_paint,1,0);
}
}
