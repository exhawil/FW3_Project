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

std::vector<SessionTab> read_session();
bool write_session(std::span<const SessionTab> tabs);

} // namespace docedit
