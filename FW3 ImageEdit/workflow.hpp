#pragma once
#include "document.hpp"
#include "selection.hpp"
#include <iosfwd>
#include <functional>

namespace edit {
struct WorkflowState {
    RECT dirty{};
    SelectionPtr selection;
    SelectionPtr deselected;
    std::optional<Operation> lastEffect;
};
void apply_operation(Document& doc,WorkflowState& state,std::wstring_view command,std::stop_token stop={});
Document begin_workflow(const std::filesystem::path& path,WorkflowState& state,std::wstring_view first,
                        std::stop_token stop={});
void recipe_lines(std::istream& stream,const std::function<void(const std::wstring&)>& consume);
std::vector<std::wstring> read_recipe(std::istream& stream);
struct DrawingShow {
    int width{},height{};
    Pixel background{};
    int interval=180;
    std::vector<std::wstring> commands;
    size_t frames{};
};
bool is_show(const std::filesystem::path& path);
DrawingShow read_show(const std::filesystem::path& path);
struct ShowCamera { int x{},y{},height{},ms{}; };
using ShowFrame=std::function<void(const Document&,size_t,size_t,int,RECT,const ShowCamera*)>;
Document render_show(const DrawingShow& show,const ShowFrame& present={},std::stop_token stop={});
void save_show(const std::filesystem::path& path,DrawingShow& show,bool replace,std::stop_token stop={});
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
using BatchFailure=void(*)(const std::filesystem::path&,const char*);
BatchResult batch_recipe(const std::filesystem::path& input,const BatchOutput& output,
    const std::vector<std::wstring>& commands,bool preview,std::stop_token stop={},BatchFailure report=nullptr);
}
