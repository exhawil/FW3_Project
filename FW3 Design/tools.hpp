#pragma once
#include "history.hpp"
namespace fw3::design {
struct ObjectKey {};
using Key = std::shared_ptr<const ObjectKey>;
inline constexpr std::wstring_view anchors[]{L"center",L"left",L"right",L"top",L"bottom",L"before",L"after",L"above",L"below"};
struct Pin {
    Key parent;
    int anchor{};
    double dx{},dy{},width{},height{};
};
struct Features {
    struct Knot { Point p,in,out; };
    using Curves=std::vector<std::vector<Knot>>;
    std::shared_ptr<const Curves> curves;
    Key id = std::make_shared<ObjectKey>();
    bool master{};
    Key source;
    unsigned overrides{}; // local fill / stroke
    Pin pin;
    Key parent;
    std::wstring name,role,action;
};
bool dependencies_valid(const Document& doc);
Contours outlines(const Shape& shape);
std::optional<Shape> boolean_outline(const Document&,std::span<const int>,std::wstring_view);
using Curves=Features::Curves;
Curves nodes(const Shape& shape);
bool set_nodes(Shape& shape,Curves path);
void transform_nodes(const Shape& old,Shape& next,Point pivot,double cos,double sin,bool flipX=false,bool flipY=false);
bool node_edit(Curves& path,std::wstring_view args);
using Changes = std::vector<std::pair<int,Shape>>;
bool linked(const Document& doc);
std::wstring propagate(Document& doc, const Document& old, Changes& effects);
bool tool_command(std::wstring_view line);
std::wstring run_tool(Document& doc, std::vector<int>& selection, std::wstring_view line, BatchUndo& before);
void copy_features(std::vector<Shape>& shapes);
void unique_names(const Document& doc,std::vector<Shape>& incoming);
}
