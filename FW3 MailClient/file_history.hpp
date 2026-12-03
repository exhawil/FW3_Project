#pragma once
#include "mail.hpp"
#include "Fw3Ui.hpp"

namespace mail {
enum class HistoryAction { openFile, saveFile, openMail };
using HistoryActions = std::function<void(HWND,const fs::path&,const HistoryFile&,HistoryAction)>;
void show_file_history(HWND owner,fw3::ui::Theme theme,std::vector<fs::path> stores,HistoryActions actions);
}
