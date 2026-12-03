#pragma once
#include "index.hpp"
#include "Fw3Ui.hpp"

namespace openfiles {
struct Entry {
    DWORD pid;
    std::wstring path, process, executable;
};
struct Snapshot {
    std::vector<Entry> entries;
    unsigned inaccessible = 0;
    bool partial = false;
    std::wstring error;
};

Snapshot capture(std::stop_token stop);
int runWorker(std::wstring_view handleArgument);
void show(HWND owner, const std::wstring& folder, fw3::ui::Theme theme);
}
