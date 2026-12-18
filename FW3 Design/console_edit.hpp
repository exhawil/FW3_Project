#pragma once
#include "design.hpp"

namespace fw3::design {

enum class ConsoleStatus { ready, unchanged, syntax, size, radius, color, transparency, stroke, noSelection, locked, unsupported,
                           arrowSyntax, arrowSelection, shapeLimit, duplicate };

struct ConsoleChanges {
    ConsoleStatus status;
    std::vector<int> indices;
    std::vector<Shape> shapes;
    std::vector<Shape> arrows;
};

// Prepare changes before mutating the document so that a command commits as one edit.
ConsoleChanges prepare_console_edit(const Document& doc, std::span<const int> selection, std::wstring_view line);
const wchar_t* console_status_text(ConsoleStatus status);

} // namespace fw3::design
