#pragma once
#include "design.hpp"

namespace fw3::design {

enum class ConsoleStatus { ready, unchanged, syntax, size, color, text, radius, rotation, stroke,
                           noSelection, locked, unsupported, geometry, attached, noArtboard };
enum class ConsoleAction { edit, remove, copy, paste };

struct ConsoleChanges {
    ConsoleStatus status;
    std::vector<int> indices;
    std::vector<Shape> shapes;
    ConsoleAction action = ConsoleAction::edit;
};

// Prepare changes before mutating the document so that a command commits as one edit.
ConsoleChanges prepare_console_edit(const Document& doc, std::span<const int> selection, std::wstring_view line);
const wchar_t* console_status_text(ConsoleStatus status);

} // namespace fw3::design
