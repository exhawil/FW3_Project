#pragma once
#include "design.hpp"

namespace fw3::design {
std::filesystem::path settings_folder();
Document selection_fragment(const Document& doc, std::span<const int> indices);
std::vector<std::wstring> library_names();
std::wstring library_check(std::wstring_view name);
std::wstring library_add(std::wstring_view name, const Document& item);
bool library_read(std::wstring_view name, Document& item);
bool library_remove(std::wstring_view name);
bool position_item(Document& item, Point center);
std::optional<Shape> vector_text(std::wstring_view text, Bounds area);
struct VectorOptions {
    bool outline{}, monochrome{};
    std::shared_ptr<const ShapeImage> reference;
    bool detailed{true};
    bool lettering{};
};
std::wstring vector_from_json(std::string_view input, Document& item, const VectorOptions& options = {});
std::wstring generate_vector(std::wstring_view prompt, Document& item, const VectorOptions& options);
}
