#include "history.hpp"
#include "tools.hpp"

namespace fw3::design {
namespace {

void reverse(Document& doc, ShapeUndo& edit) {
    const auto where = doc.shapes.begin() + edit.index;
    switch (edit.action) {
    case ShapeAction::inserted:
        edit.shape = std::move(*where);
        doc.shapes.erase(where);
        edit.action = ShapeAction::removed;
        break;
    case ShapeAction::removed:
        doc.shapes.insert(where, std::move(edit.shape));
        edit.action = ShapeAction::inserted;
        break;
    case ShapeAction::edited:
        std::swap(*where, edit.shape);
        break;
    }
}

void reverse(Document& doc, BatchUndo& edit) {
    if (edit.insert.empty() && !edit.erase.empty() &&
        static_cast<std::size_t>(edit.erase.front()) == doc.shapes.size() - edit.erase.size()) {
        // Pasting adds a contiguous suffix. Keep the existing allocation and earlier shapes.
        std::vector<std::pair<int, Shape>> removed;
        removed.reserve(edit.erase.size());
        for (const int index : edit.erase) removed.emplace_back(index, std::move(doc.shapes[index]));
        doc.shapes.resize(doc.shapes.size() - edit.erase.size());
        edit.insert = std::move(removed);
        edit.erase.clear();
        return;
    }

    std::vector<Shape> updated;
    updated.reserve(doc.shapes.size() - edit.erase.size() + edit.insert.size());
    BatchUndo inverse;
    inverse.insert.reserve(edit.erase.size());
    inverse.erase.reserve(edit.insert.size());
    for (const auto& entry : edit.insert) inverse.erase.push_back(entry.first);
    auto insertion = edit.insert.begin();
    auto removal = edit.erase.begin();
    const auto insert_ready = [&] {
        while (insertion != edit.insert.end() && insertion->first == static_cast<int>(updated.size())) {
            updated.push_back(std::move(insertion->second));
            ++insertion;
        }
    };
    for (int i = 0; i < static_cast<int>(doc.shapes.size()); ++i) {
        if (removal != edit.erase.end() && i == *removal) {
            inverse.insert.emplace_back(i, std::move(doc.shapes[i]));
            ++removal;
        } else {
            insert_ready();
            updated.push_back(std::move(doc.shapes[i]));
        }
    }
    insert_ready();
    doc.shapes.swap(updated);
    edit = std::move(inverse);
}

void reverse(Document& doc, MoveUndo& edit) {
    for (auto& [index, points] : edit.points) doc.shapes[index].points.swap(points);
}

void reverse(Document& doc, StackUndo& edit) {
    auto inverse = inverse_stack_order(edit.order);
    apply_stack_order(doc, edit.order);
    edit.order = std::move(inverse);
}

void reverse(Document& doc, std::optional<Guides>& value) { doc.guides.swap(value); }
void reverse(Document& doc, ArtboardUndo& value) {
    doc.artboard.swap(value.board);
    doc.artboardColor.swap(value.color);
}
void reverse(Document& doc, CoordinateMode& value) { std::swap(doc.coordinates, value); }
void reverse(Document& doc, std::wstring& value) { doc.intent.swap(value); }

} // namespace

void History::remember(Edit before, int selection, std::span<const int> additional) {
    constexpr std::size_t historyLimit = 128;
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(cursor_), entries_.end());
    entries_.push_back({std::move(before), selection, {additional.begin(), additional.end()}, revision_});
    if (entries_.size() > historyLimit) entries_.pop_front();
    cursor_ = entries_.size();
    pending_=true;
    revision_ = ++nextRevision_;
}

bool History::extend_last() noexcept {
    if (!can_undo() || can_redo() || !dirty() || !entries_.back().effects.empty()) return false;
    pending_=true;
    // The existing entry still holds the state before the first change.
    revision_ = ++nextRevision_;
    return true;
}

std::wstring History::finish(Document& doc,int& selection,std::vector<int>& additional) {
    if (!std::exchange(pending_,false) || !can_undo() || !linked(doc)) return {};
    auto& entry=entries_[cursor_-1];
    auto previous=doc;
    auto inverse=entry.edit;
    std::visit([&](auto& edit){reverse(previous,edit);},inverse);
    auto error=propagate(doc,previous,entry.effects);
    if (!error.empty()) {
        doc=std::move(previous);
        selection=entry.selection;
        additional=entry.additional;
        revision_=entry.revision;
        --cursor_;
        entries_.pop_back();
    }
    return error;
}

bool History::step(Document& doc, bool redo, int& selection, std::vector<int>& additional) {
    pending_=false;
    if (redo ? !can_redo() : !can_undo()) return false;
    auto& entry = entries_[redo ? cursor_ : cursor_ - 1];
    if (!redo) for (auto it=entry.effects.rbegin();it!=entry.effects.rend();++it)
        std::swap(doc.shapes[it->first],it->second);
    std::visit([&](auto& edit) { reverse(doc, edit); }, entry.edit);
    if (redo) for (auto& [i,s]:entry.effects) std::swap(doc.shapes[i],s);
    if (redo) ++cursor_;
    else --cursor_;
    std::swap(revision_, entry.revision);
    std::swap(selection, entry.selection);
    additional.swap(entry.additional);
    return true;
}

void History::clear() {
    pending_=false;
    entries_.clear();
    cursor_ = 0;
    revision_ = savedRevision_ = nextRevision_ = 0;
}

} // namespace fw3::design
