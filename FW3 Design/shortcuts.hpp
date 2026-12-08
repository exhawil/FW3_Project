#pragma once
#include "Fw3Ui.hpp"

#include <filesystem>
#include <map>
#include <span>
#include <string>

namespace fw3::design {
struct ShortcutCommand {
    WORD id;
    std::wstring label;
};

class Shortcuts {
public:
    ~Shortcuts();
    void load(std::filesystem::path settings, std::span<const ACCEL> defaults);
    void edit(HWND owner, HINSTANCE instance, ui::Theme theme, std::span<const ShortcutCommand> commands);
    bool translate(HWND owner, MSG& message) const;
    std::wstring label(WORD command) const;

private:
    using Bindings = std::map<WORD, WORD>;
    struct Editor;
    std::filesystem::path path_;
    std::span<const ACCEL> defaults_;
    Bindings custom_;
    HACCEL table_{};

    bool replace(Bindings bindings, bool save);
    WORD active(WORD command, const Bindings& bindings) const;
    bool conflict(WORD command, WORD key, const Bindings& bindings) const;
};
}
