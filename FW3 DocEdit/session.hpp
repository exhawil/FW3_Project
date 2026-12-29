#pragma once

#include "docedit.hpp"

#include <cstdint>
#include <vector>

namespace docedit {

struct SessionTab {
    fs::path original, backup;
    std::wstring name;
    uint32_t caret{}, anchor{}, firstLine{};
    bool recovery{}, selected{}, noBackup{};
};

#ifdef FW3_INTERACTION_TEST
inline const std::wstring& test_session_name() {
    static const auto name = L"CloseTest-" + std::to_wstring(GetCurrentProcessId()) +
                             L"-" + std::to_wstring(GetTickCount64());
    return name;
}
#endif

std::vector<SessionTab> read_session();
bool write_session(std::span<const SessionTab> tabs);

} // namespace docedit
