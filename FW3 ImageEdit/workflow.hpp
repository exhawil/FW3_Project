#pragma once
#include "document.hpp"
#include "selection.hpp"
#include <iosfwd>

namespace edit {
struct WorkflowState {
    SelectionPtr selection;
    SelectionPtr deselected;
    std::optional<Operation> lastEffect;
};
void apply_operation(Document& doc,WorkflowState& state,std::wstring_view command,std::stop_token stop={});
void recipe(Document& doc,WorkflowState& state,std::istream& stream);
std::vector<std::wstring> read_recipe(std::istream& stream);
struct BatchResult {
    unsigned completed{},failed{};
    std::filesystem::path firstFailed;
    std::string error;
    std::vector<std::shared_ptr<Image>> previews;
};
struct BatchOutput {
    std::filesystem::path folder;
    Format format=Format::png;
    JpegOptions jpeg{};
};
BatchResult batch_recipe(const std::filesystem::path& input,const BatchOutput& output,
    const std::vector<std::wstring>& commands,bool preview,std::stop_token stop={});
}
