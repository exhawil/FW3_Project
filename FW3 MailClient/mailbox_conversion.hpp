#pragma once

#include <windows.h>
#include <filesystem>

namespace mail {
void begin_mailbox_conversion(const std::filesystem::path& path,bool named);
int run_mailbox_conversion(const std::filesystem::path& path,HANDLE parent,bool named);
}
