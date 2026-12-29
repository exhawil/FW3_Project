#include "tools.hpp"
#include "connectors.hpp"
#include "shape_image.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace fw3::design {
namespace {
using Lookup = std::unordered_map<Key,int>;
Lookup lookup(const Document& doc) {
    Lookup out;
    for (int i=0;i<static_cast<int>(doc.shapes.size());++i)
        if (auto& f=doc.shapes[i].features) out.emplace(f->id,i);
    return out;
}
Features& edit(Shape& s) {
    auto f=s.features ? std::make_shared<Features>(*s.features) : std::make_shared<Features>();
    s.features=f;
    return *f;
}
Point center(Bounds b) { return {(b.left+b.right)/2,(b.top+b.bottom)/2}; }
double span(Bounds b) { return std::max(b.right-b.left,b.bottom-b.top); }
Point difference(Point a,Point b) { return {a.x-b.x,a.y-b.y}; }
bool fill_changed(const Shape& a,const Shape& b) {
    return a.fillColor!=b.fillColor || a.fillGradient!=b.fillGradient || a.fillTransparency!=b.fillTransparency ||
           a.pattern!=b.pattern || a.image!=b.image;
}
bool stroke_changed(const Shape& a,const Shape& b) {
    return a.strokeColor!=b.strokeColor || a.strokeGradient!=b.strokeGradient || a.strokeTransparency!=b.strokeTransparency;
}
void inherit(Shape& s,const Shape& m,unsigned flags) {
    if (!(flags&1)) {
        s.fillColor=m.fillColor; s.fillGradient=m.fillGradient; s.fillTransparency=m.fillTransparency;
        s.pattern=m.pattern; s.image=m.image; s.stretchImage=m.stretchImage;
    }
    if (!(flags&2)) {
        s.strokeColor=m.strokeColor; s.strokeGradient=m.strokeGradient; s.strokeTransparency=m.strokeTransparency;
    }
    s.neon=m.neon; s.strokeWidth=m.strokeWidth; s.strokeStyle=m.strokeStyle;
    s.transparency=m.transparency; s.radius=m.radius;
    s.text=m.text; s.textPlacement=m.textPlacement; s.textSize=m.textSize; s.wrapText=m.wrapText;
}
bool geometry_changed(const Shape& a,const Shape& b) {
    return a.points!=b.points || a.contours!=b.contours || a.rotationDegrees!=b.rotationDegrees ||
           a.frameDegrees!=b.frameDegrees || a.flipX!=b.flipX || a.flipY!=b.flipY || a.kind!=b.kind;
}
// A linked group is fitted into its existing frame. Undo the instance rotation
// before computing uniform scale so diagonally rotated boxes do not grow.
bool rebuild(Document& doc,const std::vector<int>& instances,const std::vector<int>& masters,int angle) {
    const auto source=selection_bounds(doc,masters);
    const auto pivot=center(selection_bounds(doc,instances));
    Document local;
    std::vector<int> ids;
    for (int j:instances) {
        auto s=doc.shapes[j];
        if (!rotate_about(s,pivot,-angle)) return false;
        ids.push_back(static_cast<int>(local.shapes.size()));
        local.shapes.push_back(std::move(s));
    }
    const auto target=selection_bounds(local,ids);
    const auto scale=span(target)/span(source);
    if (!std::isfinite(scale) || scale<=0) return false;
    const auto origin=center(source);
    for (size_t i=0;i<instances.size();++i) {
        auto shape=doc.shapes[masters[i]];
        auto& dest=doc.shapes[instances[i]];
        shape.locked=false;
        if (!scale_uniform(shape,origin,scale)) return false;
        move(shape,difference(center(target),origin));
        if (!rotate_about(shape,pivot,angle)) return false;
        dest.kind=shape.kind; dest.points=shape.points; dest.contours=shape.contours;
        if (shape.features->curves || dest.features->curves) edit(dest).curves=shape.features->curves;
        dest.rotationDegrees=shape.rotationDegrees; dest.frameDegrees=shape.frameDegrees;
        dest.flipX=shape.flipX; dest.flipY=shape.flipY;
    }
    return true;
}
constexpr auto bad=L"선택과 인수를 확인하세요.";
constexpr auto limit=L"도형 크기, 좌표 또는 개수 한도를 벗어납니다.";
constexpr auto locked=L"잠긴 객체는 먼저 잠금을 풀어 주세요.";
bool end(std::wistringstream& in) { return (in>>std::ws).eof(); }
std::wstring command(Document& doc,std::vector<int>& ids,std::wstring_view line) {
    std::wstring text(line);
    if (const auto start=text.find_first_not_of(L" \t,");start!=text.npos && text.substr(start,5)!=L"meta ")
        std::ranges::replace(text,L',',L' ');
    std::wistringstream in(text);
    in.imbue(std::locale::classic());
    std::wstring verb;
    in>>verb;
    auto ordered=ids;
    std::ranges::sort(ordered);
    if (ordered.empty() || ordered.front()<0 || static_cast<size_t>(ordered.back())>=doc.shapes.size() ||
        std::adjacent_find(ordered.begin(),ordered.end())!=ordered.end()) return bad;
    auto group=expand_groups(doc,ordered);
    for (int i:group) if (doc.shapes[i].locked) return locked;
    if (verb==L"meta") {
        if (ids.size()!=1) return L"의미를 지정할 도형 하나를 선택하세요.";
        auto& f=edit(doc.shapes[ids.front()]);
        std::wstring parent;
        if (!(in>>f.name>>f.role>>parent)) return bad;
        if (f.name==L"-") f.name.clear();
        if (f.role==L"-") f.role.clear();
        f.action.clear();
        std::getline(in>>std::ws,f.action);
        if (f.action==L"-") f.action.clear();
        if (!valid_annotation(f.name,maxLabelLength) || !valid_annotation(f.role,maxLabelLength) ||
            !valid_annotation(f.action,maxTextLength)) return bad;
        f.parent.reset();
        for (int i=0;i<static_cast<int>(doc.shapes.size());++i) {
            if (i==ids.front()) continue;
            auto& s=doc.shapes[i];
            if (!f.name.empty() && s.features && s.features->name==f.name) return L"이미 사용 중인 ID입니다.";
            if (parent!=L"-" && (parent==std::to_wstring(i+1) || (s.features && s.features->name==parent))) {
                if (f.parent) return L"부모가 모호합니다. 고유한 ID를 지정하세요.";
                f.parent=edit(s).id;
            }
        }
        if (parent!=L"-" && !f.parent) return L"부모 객체의 번호 또는 ID를 확인하세요.";
        if (!dependencies_valid(doc)) return L"부모 관계가 순환합니다.";
        return {};
    }
    if (verb==L"bool") {
        std::wstring op;
        if (ids.size()<2 || !(in>>op) || !end(in)) return bad;
        auto result=boolean_outline(doc,ids,op);
        if (!result) return L"닫힌 도형을 선택하세요. 결과가 비어 있거나 너무 복잡합니다.";
        sync_connector_positions(doc);
        auto shape=doc.shapes[ids.front()];
        shape.kind=Kind::compound;
        shape.points=result->points;
        shape.contours=result->contours;
        shape.frameDegrees=shape.radius=0;
        if (shape.features) {
            auto& f=edit(shape);
            f.curves.reset();
            f.source.reset();
            f.overrides=0;
        }
        if (!std::ranges::all_of(ids,[&](int i){return doc.shapes[i].component==shape.component;}))
            shape.component.reset();
        const auto insert=ordered.back()-static_cast<int>(ordered.size())+1;
        auto it=ordered.begin();
        int j=0;
        std::erase_if(doc.shapes,[&](const Shape&){
            if (it!=ordered.end() && *it==j++) {++it;return true;}
            return false;
        });
        doc.shapes.insert(doc.shapes.begin()+insert,std::move(shape));
        ids={insert};
        return {};
    }
    if (verb==L"node") {
        if (ids.size()!=1) return bad;
        auto& s=doc.shapes[ids.front()];
        auto paths=nodes(s);
        std::wstring args;
        std::getline(in,args);
        if (!node_edit(paths,args) || !set_nodes(s,std::move(paths))) return L"윤곽 번호, 노드 번호와 제어점 좌표를 확인하세요.";
        return {};
    }
    if (verb==L"array" || verb==L"ring" || verb==L"path") {
        const bool path=verb==L"path",grid=verb==L"array";
        int count{},rows=1;
        double dx=0,dy=0;
        if (!(in>>count) || count<1 || count>static_cast<int>(maxShapes)) return bad;
        if (grid && (!(in>>rows>>dx>>dy) || rows<1 || rows>static_cast<int>(maxShapes))) return bad;
        if (verb==L"ring" && (!(in>>dx) || !(dx>0))) return bad;
        std::wstring mode;
        if (!end(in) && (grid || !(in>>mode) || mode!=L"turn" || !end(in))) return bad;
        const bool turn=!mode.empty();
        std::vector<Point> route;
        std::vector<double> distance;
        bool closed=false;
        if (path) {
            if (ids.size()<2) return L"복제할 도형을 선택한 뒤 마지막으로 경로를 선택하세요.";
            const int guide=ids.back();
            std::erase(ordered,guide);
            group=expand_groups(doc,ordered);
            if (std::ranges::find(group,guide)!=group.end()) return bad;
            const auto& g=doc.shapes[guide];
            if (g.connector) route=route_connector(g,ConnectorTargets(doc)).points;
            else {
                auto paths=outlines(g);
                if (paths.empty()) return bad;
                const auto area=[](const auto& pts) {
                    double a=0;
                    auto p=pts.back();
                    for (auto q:pts) { a+=p.x*q.y-p.y*q.x; p=q; }
                    return std::abs(a);
                };
                route=std::move(*std::ranges::max_element(paths,{},area));
                closed=g.kind!=Kind::line;
                if (closed && route.front()!=route.back()) route.push_back(route.front());
            }
            route.erase(std::unique(route.begin(),route.end()),route.end());
            if (route.size()<2) return bad;
            distance.resize(route.size());
            for (size_t i=1;i<route.size();++i)
                distance[i]=distance[i-1]+std::hypot(route[i].x-route[i-1].x,route[i].y-route[i-1].y);
        }
        const int copies=count*rows-(grid?1:0);
        if (copies<1 || copies*group.size()>maxShapes-doc.shapes.size()) return limit;
        const auto box=selection_bounds(doc,group);
        const auto origin=center(box);
        ids.clear();
        doc.shapes.reserve(doc.shapes.size()+copies*group.size());
        for (int j=grid?1:0;j<count*rows;++j) {
            Point delta{};
            double angle=0;
            if (grid) delta={(j%count)*(box.right-box.left+dx),(j/count)*(box.bottom-box.top+dy)};
            else if (path) {
                const auto pos=count==1?distance.back()/2:distance.back()*j/(closed?count:count-1);
                const auto k=std::min(distance.size()-1,static_cast<size_t>(std::upper_bound(distance.begin(),distance.end(),pos)-distance.begin()));
                const auto p=route[k-1],q=route[k];
                const auto t=(pos-distance[k-1])/(distance[k]-distance[k-1]);
                delta=difference({std::lerp(p.x,q.x,t),std::lerp(p.y,q.y,t)},origin);
                angle=std::atan2(q.y-p.y,q.x-p.x);
            } else {
                angle=2*std::numbers::pi*j/count;
                delta={dx*std::sin(angle),-dx*std::cos(angle)};
            }
            auto pieces=duplicate_shapes(doc,group,delta);
            if (pieces.empty()) return limit;
            for (auto& piece:pieces) {
                if (turn && !rotate_about(piece,{origin.x+delta.x,origin.y+delta.y},
                    static_cast<int>(std::lround(angle*180/std::numbers::pi)))) return limit;
                ids.push_back(static_cast<int>(doc.shapes.size()));
                doc.shapes.push_back(std::move(piece));
            }
        }
        return {};
    }
    if (verb==L"prop") {
        std::optional<double> fields[7];
        for (auto& v:fields) {
            if (end(in)) break;
            std::wstring token;
            in>>token;
            if (token==L"-") continue;
            std::wistringstream value(token);
            if (!(value>>v.emplace()) || !end(value) || !(std::abs(*v)<=1e6)) return bad;
        }
        const auto& [x,y,width,height,angle,stroke,alpha]=fields;
        if (!end(in) || (angle && *angle!=std::floor(*angle)) ||
            (alpha && (*alpha<0 || *alpha>100 || *alpha!=std::floor(*alpha))) ||
            (stroke && (*stroke<0 || *stroke>maxStrokeWidth))) return bad;
        const auto b=selection_bounds(doc,group);
        const double w=b.right-b.left,h=b.bottom-b.top;
        if ((width && (!w || *width<=0)) || (height && (!h || *height<=0))) return limit;
        double sx=width?*width/w:1,sy=height?*height/h:1;
        if (has_group(doc,group)) {
            if (width && height && std::abs(sx-sy)>1e-5) return L"묶음은 너비와 높이 중 하나만 변경하세요.";
            sx=sy=width?sx:sy;
        }
        const int rotation=angle ? static_cast<int>(*angle)-(group.size()==1?doc.shapes[group.front()].rotationDegrees:0) : 0;
        const Point pivot{b.left+w*sx/2,b.top+h*sy/2};
        for (int i:group) {
            auto& s=doc.shapes[i];
            if (s.connector && (x||y||width||height||angle)) return bad;
            if ((sx!=1 && !scale_about(s,false,b.left,sx)) || (sy!=1 && !scale_about(s,true,b.top,sy)) ||
                !rotate_about(s,pivot,rotation)) return limit;
            if (stroke) s.strokeWidth=*stroke;
            if (alpha) s.transparency=static_cast<int>(*alpha);
        }
        const auto after=selection_bounds(doc,group);
        for (int i:group) move(doc.shapes[i],{x?*x-after.left:0,y?*y-after.top:0});
        ids=group;
        return {};
    }
    if (verb==L"pin" || verb==L"unpin") {
        if (verb==L"unpin") {
            if (!end(in)) return bad;
            for (int i:ids) if (doc.shapes[i].features) edit(doc.shapes[i]).pin={};
            return {};
        }
        if (ids.size()==1) {
            const auto& f=doc.shapes[ids.front()].features;
            if (f && f->pin.parent) {
                auto map=lookup(doc);
                if (auto found=map.find(f->pin.parent);found!=map.end()) ids.insert(ids.begin(),found->second);
            }
        }
        if (ids.size()<2) return L"기준 도형을 먼저 선택하고 고정할 도형을 추가로 선택하세요.";
        std::wstring anchor;
        Pin pin;
        in>>anchor;
        const auto a=std::ranges::find(anchors,anchor);
        if (a==std::end(anchors)) return bad;
        pin.anchor=static_cast<int>(a-anchors);
        if (!end(in) && !(in>>pin.dx>>pin.dy)) return bad;
        for (auto ratio:{&pin.width,&pin.height}) if (!end(in)) {
            std::wstring token;
            in>>token;
            if (token==L"-") continue;
            if (!token.ends_with(L"%")) return bad;
            std::wistringstream part(token.substr(0,token.size()-1));
            if (!(part>>*ratio) || !end(part) || !(*ratio>=.001 && *ratio<=100000)) return bad;
            *ratio/=100;
        }
        if (!end(in) || !(std::abs(pin.dx)<=1e6 && std::abs(pin.dy)<=1e6)) return bad;
        auto& parent=doc.shapes[ids.front()];
        if (parent.connector) return bad;
        pin.parent=edit(parent).id;
        for (int i:std::span(ids).subspan(1)) {
            auto& s=doc.shapes[i];
            if (s.connector) return bad;
            edit(s).pin=pin;
        }
        if (!dependencies_valid(doc)) return L"서로를 기준으로 고정할 수 없습니다.";
        return {};
    }
    if (verb==L"master" || verb==L"instance") {
        double dx=span(selection_bounds(doc,group))+16,dy=0,scale=1;
        int angle=0;
        if (!end(in) && (verb==L"master" || !(in>>dx>>dy) || (!end(in) && !(in>>scale)) ||
            (!end(in) && !(in>>angle)) || !end(in) || !(scale>0) || std::abs(double(angle))>36000)) return bad;
        auto component=doc.shapes[group.front()].component;
        if (group.size()>1 && (!component || std::ranges::any_of(group,[&](int i){return doc.shapes[i].component!=component;})))
            component=std::make_shared<const Component>(Component::custom);
        for (int i:group) {
            auto& s=doc.shapes[i];
            if (s.connector || (s.features && s.features->source)) return L"연결선과 인스턴스를 제외하고 원본을 선택하세요.";
            s.component=component;
            if (!s.features || !s.features->master) edit(s).master=true;
        }
        ids=group;
        if (verb==L"master") return {};
        auto copies=duplicate_shapes(doc,group,{});
        if (copies.empty()) return limit;
        const auto pivot=center(selection_bounds(doc,group));
        ids.clear();
        for (size_t j=0;j<copies.size();++j) {
            auto& copy=copies[j];
            edit(copy).source=doc.shapes[group[j]].features->id;
            if (!scale_uniform(copy,pivot,scale) || !rotate_about(copy,pivot,angle)) return limit;
            move(copy,{dx,dy});
            ids.push_back(static_cast<int>(doc.shapes.size()));
            doc.shapes.push_back(std::move(copy));
        }
        return {};
    }
    if ((verb==L"detach" || verb==L"reset") && end(in)) {
        auto map=lookup(doc);
        for (int i:group) {
            auto& s=doc.shapes[i];
            if (!s.features || (!s.features->master && !s.features->source)) return bad;
            auto& f=edit(s);
            if (verb==L"reset") {
                if (!map.contains(f.source)) return bad;
                inherit(s,doc.shapes[map.at(f.source)],0);
            } else { f.source.reset(); f.master=false; }
            f.overrides=0;
        }
        ids=group;
        return {};
    }
    return bad;
}
} // namespace

// Sort references without recursion even for a 5,000-object chain.
static bool order_links(const Document& doc,const Lookup& map,std::vector<int>& order) {
    std::vector<int> degree(doc.shapes.size());
    std::vector<std::vector<int>> children(doc.shapes.size());
    for (int i=0;i<static_cast<int>(doc.shapes.size());++i) {
        if (const auto& f=doc.shapes[i].features)
            for (auto ref:{f->source,f->pin.parent,f->parent}) if (auto it=map.find(ref);it!=map.end()) {
                children[it->second].push_back(i);
                ++degree[i];
            }
        if (!degree[i]) order.push_back(i);
    }
    for (size_t i=0;i<order.size();++i)
        for (int j:children[order[i]]) if (!--degree[j]) order.push_back(j);
    return order.size()==doc.shapes.size();
}
bool dependencies_valid(const Document& doc) {
    std::vector<int> order;
    return order_links(doc,lookup(doc),order);
}
static std::wstring solve_pins(Document& doc,const Lookup& map,Changes& effects) {
    if (std::ranges::none_of(doc.shapes,[](auto& s){return s.features && s.features->pin.parent;})) return {};
    std::vector<int> order;
    if (!order_links(doc,map,order)) return L"순환 연결은 만들 수 없습니다.";
    for (int i:order) {
        auto& s=doc.shapes[i];
        if (!s.features || !s.features->pin.parent) continue;
        const auto& pin=s.features->pin;
        auto it=map.find(pin.parent);
        if (it==map.end()) {
            effects.emplace_back(i,s);
            edit(s).pin={};
            continue;
        }
        const auto parent=bounds(doc.shapes[it->second]);
        auto child=bounds(s);
        Shape next=s;
        if (pin.width || pin.height) {
            auto w=child.right-child.left,h=child.bottom-child.top;
            if ((pin.width && (!w || !scale_about(next,false,child.left,pin.width*(parent.right-parent.left)/w))) ||
                (pin.height && (!h || !scale_about(next,true,child.top,pin.height*(parent.bottom-parent.top)/h)))) return limit;
            child=bounds(next);
        }
        auto delta=difference(center(parent),center(child));
        switch (pin.anchor) {
        case 1:delta.x=parent.left-child.left;break;
        case 2:delta.x=parent.right-child.right;break;
        case 3:delta.y=parent.top-child.top;break;
        case 4:delta.y=parent.bottom-child.bottom;break;
        case 5:delta.x=parent.left-child.right;break;
        case 6:delta.x=parent.right-child.left;break;
        case 7:delta.y=parent.top-child.bottom;break;
        case 8:delta.y=parent.bottom-child.top;break;
        }
        move(next,{delta.x+pin.dx,delta.y+pin.dy});
        if (!valid(next)) return limit;
        if (next.points!=s.points) effects.emplace_back(i,std::exchange(s,std::move(next)));
    }
    return {};
}
template<class F> static void transform(Curves& paths,F fn) {
    for (auto& path:paths) for (auto& k:path)
        for (auto p:{&k.p,&k.in,&k.out}) *p=fn(*p);
}
Curves nodes(const Shape& s) {
    if (s.features && s.features->curves) {
        auto curves=*s.features->curves;
        transform(curves,[&](Point p){return contour_point(s,p);});
        return curves;
    }
    Curves curves;
    if (!has_fill(s.kind)) return curves;
    if (s.kind==Kind::ellipse) {
        const auto b=frame_bounds(s);
        const auto c=center(b);
        const double rx=(b.right-b.left)/2,ry=(b.bottom-b.top)/2,k=.5522847498307936;
        auto& path=curves.emplace_back();
        for (int i=0;i<4;++i) {
            const double a=i*std::numbers::pi/2;
            Point p{rx*std::cos(a),ry*std::sin(a)},t{-k*rx*std::sin(a),k*ry*std::cos(a)};
            path.push_back({p,difference(p,t),{p.x+t.x,p.y+t.y}});
        }
        const double a=s.frameDegrees*std::numbers::pi/180;
        transform(curves,[&](Point p){return Point{c.x+p.x*std::cos(a)-p.y*std::sin(a),c.y+p.x*std::sin(a)+p.y*std::cos(a)};});
    } else if (s.kind==Kind::compound) {
        for (auto& part:*s.contours) {
            auto& path=curves.emplace_back();
            for (auto q:part) {auto p=contour_point(s,q);path.push_back({p,p,p});}
        }
    } else if (is_polygon(s.kind)) {
        auto& path=curves.emplace_back();
        const int n=point_count(s.kind);
        for (int i=0;i<n;++i) {
            const Point p=s.points[i];
            auto tangent=[&](Point q) {
                const auto d=std::hypot(q.x-p.x,q.y-p.y);
                const double t=d?std::min(.5,s.radius/d):0;
                return Point{std::lerp(p.x,q.x,t),std::lerp(p.y,q.y,t)};
            };
            Point a=tangent(s.points[(i+n-1)%n]),b=tangent(s.points[(i+1)%n]);
            if (a==b) path.push_back({p,p,p});
            else {
                path.push_back({a,a,{(a.x+2*p.x)/3,(a.y+2*p.y)/3}});
                path.push_back({b,{(b.x+2*p.x)/3,(b.y+2*p.y)/3},b});
            }
        }
    }
    return curves;
}
static void normalize_nodes(Shape& shape,Curves paths) {
    auto a=shape.points[0],b=shape.points[1];
    transform(paths,[&](Point p){return Point{(p.x-a.x)/(b.x-a.x),(p.y-a.y)/(b.y-a.y)};});
    edit(shape).curves=std::make_shared<const Curves>(std::move(paths));
}
void transform_nodes(const Shape& old,Shape& next,Point pivot,double c,double s,bool flipX,bool flipY) {
    auto paths=nodes(old);
    transform(paths,[&](Point p) {
        auto d=difference(p,pivot);
        if (flipX) d.x=-d.x;
        if (flipY) d.y=-d.y;
        return Point{pivot.x+c*d.x-s*d.y,pivot.y+s*d.x+c*d.y};
    });
    normalize_nodes(next,std::move(paths));
}
static Point mix(Point a,Point b,double t=.5) {return {std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};}
bool node_edit(Curves& paths,std::wstring_view args) {
    std::wistringstream in{std::wstring(args)};
    unsigned row{},index{};
    std::wstring action;
    if (!(in>>row>>index>>action) || !row || row>paths.size()) return false;
    auto& path=paths[row-1];
    if (!index || index>path.size()) return false;
    auto& a=path[index-1];
    auto& b=path[index%path.size()];
    if (action==L"move") {
        Point p;
        if (!(in>>p.x>>p.y)) return false;
        auto d=difference(a.p,p);
        a.p=p; a.in=difference(a.in,d); a.out=difference(a.out,d);
    } else if (action==L"curve") {
        if (!(in>>a.out.x>>a.out.y>>b.in.x>>b.in.y)) return false;
    } else if (action==L"straight") {
        a.out=a.p; b.in=b.p;
    } else if (action==L"del" && path.size()>3) {
        path.erase(path.begin()+index-1);
    } else if (action==L"add") {
        double t=.5;
        if ((!end(in) && !(in>>t)) || !(t>0 && t<1)) return false;
        if (a.out==a.p && b.in==b.p) {
            auto p=mix(a.p,b.p,t);
            path.insert(path.begin()+index,Features::Knot{p,p,p});
        } else {
            const auto d=mix(a.out,b.in,t);
            a.out=mix(a.p,a.out,t); b.in=mix(b.in,b.p,t);
            const auto e=mix(a.out,d,t),f=mix(d,b.in,t);
            path.insert(path.begin()+index,Features::Knot{mix(e,f,t),e,f});
        }
    } else return false;
    return end(in);
}
bool set_nodes(Shape& shape,Curves paths) {
    if (shape.locked || !has_fill(shape.kind)) return false;
    Contours result;
    size_t total=0;
    for (auto& path:paths) {
        if (path.size()<3) return false;
        auto& pts=result.emplace_back();
        auto flatten=[&](auto&& self,Point a,Point b,Point c,Point d,int depth)->bool {
            const auto distance=[](Point p,Point q){return std::hypot(p.x-q.x,p.y-q.y);};
            if (depth==14 || (a==b && c==d) ||
                (distance(b,mix(a,d,1./3))<.08 && distance(c,mix(a,d,2./3))<.08)) {
                if (++total>maxContourPoints) return false;
                pts.push_back(a);
                return true;
            }
            const auto ab=mix(a,b),bc=mix(b,c),cd=mix(c,d),e=mix(ab,bc),f=mix(bc,cd),mid=mix(e,f);
            return self(self,a,ab,e,mid,depth+1) && self(self,mid,f,cd,d,depth+1);
        };
        for (size_t i=0;i<path.size();++i) {
            auto& a=path[i]; auto& b=path[(i+1)%path.size()];
            for (auto p:{a.p,a.in,a.out}) if (!(std::abs(p.x)<=1e6 && std::abs(p.y)<=1e6)) return false;
            if (!flatten(flatten,a.p,a.out,b.in,b.p,0)) return false;
        }
    }
    auto compound=make_compound(std::move(result));
    if (!compound) return false;
    auto next=shape;
    next.kind=Kind::compound; next.points=compound->points; next.contours=compound->contours;
    next.radius=0; next.frameDegrees=0;
    normalize_nodes(next,std::move(paths));
    if (!valid(next)) return false;
    shape=std::move(next);
    return true;
}
void unique_names(const Document& doc,std::vector<Shape>& incoming) {
    if (std::ranges::none_of(incoming,[](auto& s){return s.features && !s.features->name.empty();})) return;
    std::unordered_set<std::wstring> names;
    for (auto& s:doc.shapes) if (s.features) names.insert(s.features->name);
    for (auto& s:incoming) if (s.features && !s.features->name.empty() && !names.insert(s.features->name).second) {
        auto& name=edit(s).name;
        auto base=name.substr(0,maxLabelLength-8);
        if (!base.empty() && base.back()>=0xd800 && base.back()<=0xdbff) base.pop_back();
        for (int i=2;;++i) {
            name=base+L"-"+std::to_wstring(i);
            if (names.insert(name).second) break;
        }
    }
}
void copy_features(std::vector<Shape>& shapes) {
    for (auto& s:shapes) if (s.features) {
        auto& f=edit(s);
        f.name.clear();
        f.parent.reset();
        f.id=std::make_shared<ObjectKey>();
        f.pin={};
        f.master=false;
        f.source.reset();
        f.overrides=0;
    }
}
bool linked(const Document& doc) {
    return std::ranges::any_of(doc.shapes,[](auto& s){return s.features && (s.features->source || s.features->pin.parent);});
}
std::wstring propagate(Document& doc,const Document& old,Changes& effects) {
    if (!linked(doc)) return {};
    const auto current=lookup(doc), previous=lookup(old);
    std::unordered_map<const void*,std::vector<int>> sets;
    for (int i=0;i<static_cast<int>(doc.shapes.size());++i) {
        auto& s=doc.shapes[i];
        if (!s.features || !s.features->source) continue;
        const void* key=s.component ? static_cast<const void*>(s.component.get()) : s.features->id.get();
        sets[key].push_back(i);
    }
    for (const auto& [key,ids]:sets) {
        std::vector<int> masters;
        Changes saved;
        int angle=0;
        bool changed=false;
        for (int i:ids) {
            auto& s=doc.shapes[i];
            const auto& f=*s.features;
            const auto ref=f.source;
            saved.emplace_back(i,s);
            if (!current.contains(ref) || !doc.shapes[current.at(ref)].features->master) {
                auto& local=edit(s);
                local.source.reset(); local.overrides=0;
                continue;
            }
            const int index=current.at(ref);
            const auto& master=doc.shapes[index];
            if (masters.empty()) angle=s.rotationDegrees-(previous.contains(ref)?old.shapes[previous.at(ref)].rotationDegrees:master.rotationDegrees);
            masters.push_back(index);
            if (!previous.contains(f.id) || !previous.contains(ref)) continue;
            auto& was=old.shapes[previous.at(f.id)];
            const auto& original=old.shapes[previous.at(ref)];
            changed|=geometry_changed(original,master);
            auto flags=f.overrides;
            if (was.features==s.features) {
                if (fill_changed(s,was)) flags|=1;
                if (stroke_changed(s,was)) flags|=2;
            }
            if (flags!=f.overrides) edit(s).overrides=flags;
            if (!(master==original)) inherit(s,master,flags);
        }
        if (changed && masters.size()==ids.size() && !rebuild(doc,ids,masters,angle)) return limit;
        for (auto& [i,was]:saved) {
            if (!valid(doc.shapes[i])) return limit;
            if (!(was==doc.shapes[i])) effects.emplace_back(i,std::move(was));
        }
    }
    return solve_pins(doc,current,effects);
}
bool tool_command(std::wstring_view line) {
    const auto first=line.find_first_not_of(L" ,\t");
    if (first==line.npos) return false;
    auto word=line.substr(first,line.find_first_of(L" ,\t",first)-first);
    return word==L"meta" || word==L"bool" || word==L"node" || word==L"array" || word==L"ring" || word==L"path" ||
        word==L"prop" || word==L"master" || word==L"instance" || word==L"detach" || word==L"reset" || word==L"pin" || word==L"unpin";
}
std::wstring run_tool(Document& doc,std::vector<int>& selection,std::wstring_view line,BatchUndo& before) {
    auto next=doc;
    auto indices=selection;
    if (auto error=command(next,indices,line);!error.empty()) return error;
    if (!dependencies_valid(next)) return L"순환 연결은 만들 수 없습니다.";
    Changes applied;
    if (auto error=solve_pins(next,lookup(next),applied);!error.empty()) return error;
    if (!image_fill_fits(next,{},{})) return limit;
    for (const auto& s:next.shapes) if (!valid(s)) return limit;
    for (int i=0;i<static_cast<int>(next.shapes.size());++i) {
        if (static_cast<size_t>(i)<doc.shapes.size()) {
            if (next.shapes[i]==doc.shapes[i]) continue;
            before.insert.emplace_back(i,std::move(doc.shapes[i]));
        }
        before.erase.push_back(i);
    }
    for (size_t i=next.shapes.size();i<doc.shapes.size();++i) before.insert.emplace_back(static_cast<int>(i),std::move(doc.shapes[i]));
    if (before.erase.empty() && before.insert.empty()) return L"변경 사항이 없습니다.";
    doc.shapes.swap(next.shapes);
    selection.swap(indices);
    return {};
}
} // namespace fw3::design
