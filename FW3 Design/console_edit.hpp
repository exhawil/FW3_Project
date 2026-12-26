#pragma once
#include "design.hpp"

namespace fw3::design {

enum class ConsoleStatus { ready, unchanged, syntax, size, radius, rotation, color, transparency, stroke, noSelection, locked, unsupported,
                           arrowSyntax, arrowSelection, shapeLimit, duplicate, alignSyntax, alignSelection,
                           spacingSelection, tooCrowded, outsideCanvas, placementChoices, bearingSelection, bearingCount,
                           treadSelection, treadSyntax, treadGeometry, pattern, textStyle };

struct PlacementChoice {
    int count;
    double inner{}, ball{}; // Bearing diameters in DIP.
    double block{}, gap{}; // Tread lengths in DIP along the centerline.
    Point ball_center(Point center, int index) const;
};

struct ConsoleChanges {
    ConsoleStatus status;
    std::vector<int> indices;
    std::vector<Shape> shapes;
    std::vector<Shape> additions;
    std::vector<PlacementChoice> choices;
    int recommended{};
    std::optional<TreadPath> tread;
};

// Prepare changes before mutating the document so that a command commits as one edit.
ConsoleChanges prepare_console_edit(const Document& doc, std::span<const int> selection, std::wstring_view line);
const wchar_t* console_status_text(ConsoleStatus status);

} // namespace fw3::design
