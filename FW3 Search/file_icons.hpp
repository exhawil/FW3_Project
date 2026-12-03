#pragma once
#include <memory>
#include <string_view>

class FileIcons {
    struct State;
    std::unique_ptr<State> state;
public:
    FileIcons(HWND owner, HWND list, UINT notification);
    ~FileIcons();
    void updateDpi(UINT dpi, bool tree);
    int forEntry(std::wstring_view name, bool directory);
    void applyUpdates();
};
