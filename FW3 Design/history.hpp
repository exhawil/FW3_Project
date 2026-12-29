#pragma once

#include "design.hpp"

#include <deque>
#include <utility>
#include <variant>

namespace fw3::design {

enum class ShapeAction { inserted, removed, edited };
struct ShapeUndo { ShapeAction action; int index; Shape shape; };
// Both index lists are ascending. Remove from the current stack, then insert at final indices.
struct BatchUndo {
    std::vector<std::pair<int, Shape>> insert;
    std::vector<int> erase;
};
struct MoveUndo { std::vector<std::pair<int, std::array<Point, 4>>> points; };
struct StackUndo { std::vector<int> order; };
struct ArtboardUndo { std::optional<Bounds> board; std::optional<std::uint32_t> color; };

using Edit = std::variant<ShapeUndo, std::optional<Guides>, CoordinateMode, BatchUndo, MoveUndo, std::wstring,
                          ArtboardUndo, StackUndo>;

class History {
public:
    void remember(Edit before, int selection, std::span<const int> additional = {});
    bool extend_last() noexcept;
    std::wstring finish(Document& doc, int& selection, std::vector<int>& additional);
    bool step(Document& doc, bool redo, int& selection, std::vector<int>& additional);
    void clear();
    void mark_saved() noexcept { savedRevision_ = revision_; }
    bool dirty() const noexcept { return revision_ != savedRevision_; }
    bool can_undo() const noexcept { return cursor_ > 0; }
    bool can_redo() const noexcept { return cursor_ < entries_.size(); }

private:
    struct Entry {
        Edit edit;
        int selection;
        std::vector<int> additional;
        std::uint64_t revision;
        std::vector<std::pair<int,Shape>> effects;
    };
    std::deque<Entry> entries_;
    std::size_t cursor_{};
    bool pending_{};
    std::uint64_t revision_{}, savedRevision_{}, nextRevision_{};
};

} // namespace fw3::design
