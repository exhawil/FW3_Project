#pragma once
#include "mail.hpp"
#include "Fw3Ui.hpp"

namespace mail {
inline constexpr UINT showFileHistory = WM_APP + 73;
inline constexpr UINT fileHistorySourcesChanged = WM_APP + 74;
inline constexpr wchar_t fileHistoryWindowProperty[] = L"FW3.MailClient.FileHistory";
enum class HistoryAction { openFile, openFileDirectly, saveFile, openMail };
struct ArchiveIdentity {
    DWORD volume{}, high{}, low{};
    bool operator==(const ArchiveIdentity&) const = default;
};
std::optional<ArchiveIdentity> archive_identity(const fs::path& path);
std::optional<ArchiveIdentity> archive_identity(HANDLE handle);
using HistoryActions = std::function<void(HWND,HWND,const fs::path&,const HistoryFile&,HistoryAction,
                                          std::optional<ArchiveIdentity>)>;
void run_file_history(fw3::ui::Theme theme,std::vector<fs::path> stores,HistoryActions actions,
                      bool includeConnected = false);
}
