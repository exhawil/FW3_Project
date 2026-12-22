#include "workflow.hpp"
#include "Fw3Save.hpp"
#include <objidl.h>
#include <sstream>
#include <shlwapi.h>
#include "draw.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace edit {
bool is_show(const std::filesystem::path& path) {
    return _wcsicmp(path.extension().c_str(),L".fw3show")==0;
}

namespace {
constexpr size_t showLimit=16*1024*1024;
ShowCamera camera_target(std::wstring_view op,const DrawingShow& show) {
    std::wstring args(op.substr(7));
    std::replace(args.begin(),args.end(),L',',L' ');
    std::wistringstream input(args);
    ShowCamera c;
    std::wstring extra;
    if(op.starts_with(L"camera:fit,")) input>>extra>>c.ms;
    else if(!(input>>c.x>>c.y>>c.height)||c.height<1||c.height>show.height||
            c.x<0||c.x>=show.width||c.y<0||c.y>=show.height)
        throw std::invalid_argument("Expected camera:X,Y,HEIGHT,MS");
    else input>>c.ms;
    if(!input||c.ms<0||c.ms>5000||(input>>extra)) throw std::invalid_argument("Invalid camera duration");
    return c;
}
void validate_show(DrawingShow& show) {
    if(!size_valid(show.width,show.height)||show.interval<0||show.interval>5000||
       show.commands.size()>100000) throw std::invalid_argument("Invalid drawing show dimensions, interval or length");
    // Only self-contained painting commands. Never resolve paths from a downloaded show.
    constexpr std::wstring_view allowed[]{
        L"stroke",L"taper",L"stabilize",L"erase",L"pencil",L"clone",L"clone-merged",L"shape",
        L"text",L"styled-text",L"font",L"paragraph",L"ink-style",L"fill",L"gradient",L"pattern",
        L"bucket",L"clear-pixels",L"select-rect",L"select-ellipse",L"select-lasso",L"select-wand",
        L"select-clear",L"select-all",L"select-invert",L"select-reselect",L"select-grow",
        L"select-shrink",L"select-border",L"select-round",L"select-fill-holes",L"select-alpha",
        L"select-luma",L"select-layer-bounds"
    };
    show.frames=0;
    for(const auto& op:show.commands) {
        if(op.starts_with(L"camera:")) {
            if(op.find_first_of(L"\r\n\0",0,3)!=op.npos) throw std::invalid_argument("Invalid camera");
            (void)camera_target(op,show);
            continue;
        }
        auto key=std::wstring_view(op).substr(0,op.find(L':'));
        if(op.find_first_of(L"\r\n\0",0,3)!=op.npos||std::find(std::begin(allowed),std::end(allowed),key)==std::end(allowed))
            throw std::invalid_argument("Unsupported drawing show command");
        if(!key.starts_with(L"select-")) ++show.frames;
    }
    if(!show.frames) throw std::invalid_argument("Empty drawing show");
}
}

DrawingShow read_show(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    const auto size=file.tellg();
    if(!file||size<=0||size>std::streamoff(showLimit)) throw std::invalid_argument("Invalid drawing show size");
    std::string bytes(size_t(size),'\0');
    file.seekg(0);
    if(!file.read(bytes.data(),std::streamsize(bytes.size()))) throw std::runtime_error("Read drawing show");
    std::istringstream input(std::move(bytes));
    std::string line,magic,color,extra;
    std::getline(input,line);
    std::istringstream header(line);
    DrawingShow show;
    int version{};
    if(!(header>>magic>>version>>show.width>>show.height>>color>>show.interval)||
       magic!="FW3SHOW"||version!=1||(header>>extra)) throw std::invalid_argument("Invalid drawing show header or version");
    show.background=parse_color(std::wstring(color.begin(),color.end()));
    recipe_lines(input,[&](const std::wstring& op){
        if(show.commands.size()>=100000) throw std::invalid_argument("Too many drawing show commands");
        show.commands.push_back(op);
    });
    validate_show(show);
    return show;
}

Document render_show(const DrawingShow& show,const ShowFrame& present,std::stop_token stop) {
    auto doc=make_document(show.width,show.height,show.background);
    WorkflowState state;
    size_t frame=0;
    if(present) present(doc,0,show.frames,show.interval,doc.bounds(),nullptr);
    for(const auto& op:show.commands) {
        if(stop.stop_requested()) break;
        if(op.starts_with(L"camera:")) {
            const auto camera=camera_target(op,show);
            if(present) present(doc,frame,show.frames,0,{},&camera);
            continue;
        }
        apply_operation(doc,state,op,stop);
        if(present&&!op.starts_with(L"select-")&&!stop.stop_requested())
            present(doc,++frame,show.frames,show.interval,state.dirty,nullptr);
    }
    return doc;
}

void save_show(const std::filesystem::path& path,DrawingShow& show,bool replace) {
    if(!is_show(path)) throw std::invalid_argument("Expected .fw3show output");
    validate_show(show);
    std::wstring text=L"FW3SHOW 1 "+std::to_wstring(show.width)+L" "+std::to_wstring(show.height)+L" "+
        color_text(show.background)+L" "+std::to_wstring(show.interval)+L"\n";
    for(const auto& op:show.commands) {
        if(text.size()+op.size()+1>showLimit) throw std::invalid_argument("Drawing show exceeds 16 MiB");
        text+=op;
        text+=L'\n';
    }
    const auto count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    if(count<=0||size_t(count)>showLimit) throw std::invalid_argument("Invalid drawing show text or size");
    std::string bytes(count,'\0');
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),bytes.data(),count,nullptr,nullptr))
        throw std::runtime_error("Encode drawing show");
    (void)render_show(show); // Validate operation arguments and selection semantics before publishing.
    fw3::ui::SaveSelection selection{std::filesystem::absolute(path),0,replace,{}};
    auto hr=fw3::ui::write_save_file(selection,[](IStream* stream,void* data)->HRESULT {
        const auto& value=*static_cast<std::string*>(data);
        ULONG written{};
        const auto result=stream->Write(value.data(),ULONG(value.size()),&written);
        return FAILED(result)?result:written==value.size()?S_OK:STG_E_WRITEFAULT;
    },&bytes);
    if(FAILED(hr)) throw HResultError(hr,"Save drawing show");
}
std::wstring from_utf8(const std::string& src) {
    if(src.empty()) return {};
    const auto length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,src.data(),int(src.size()),nullptr,0);
    if(!length) throw std::invalid_argument("Recipe must be UTF-8");
    std::wstring result(length,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,src.data(),int(src.size()),result.data(),length);
    return result;
}

void apply_operation(Document& doc,WorkflowState& state,std::wstring_view command,std::stop_token stop) {
    auto& selection=state.selection;
    state.dirty=doc.bounds();
    if(command.starts_with(L"select-save:")) {save_selection(doc,command.substr(12),selection);return;}
    if(command.starts_with(L"select-load:")) {selection=load_selection(doc,command.substr(12));return;}
    if(command.starts_with(L"select-remove:")) {remove_selection(doc,command.substr(14));return;}
    if(command.starts_with(L"vector-group:")) {(void)change_vector_group(doc,command.substr(13));return;}
    constexpr std::wstring_view snapMove=L"vector-snap-move:";
    if(command.starts_with(snapMove)) {
        auto args=command.substr(snapMove.size());
        const auto last=args.rfind(L',');
        if(last==args.npos) throw std::invalid_argument("Use vector-snap-move:DX,DY,RADIUS");
        if(!doc.current().vector||doc.current().vector->kind>=InkKind::text)
            throw std::invalid_argument("Select a vector shape to snap");
        const auto offset=parse_offset(args.substr(0,last));
        const auto radiusText=args.substr(last+1);
        size_t used{};
        const int radius=std::stoi(std::wstring(radiusText),&used);
        if(used!=radiusText.size()||radius<1||radius>256)
            throw std::invalid_argument("Snap radius must be between 1 and 256 pixels");
        auto delta=D2D1::Point2F(float(offset.x),float(offset.y));
        if(const auto snap=snap_shape_move(doc,delta,{1,1},float(radius))) delta=snap->delta;
        transform_vector(doc,{1,0,0,1,delta.x,delta.y});
        return;
    }
    constexpr std::wstring_view vectorTransform=L"vector-transform:",vectorDuplicate=L"vector-duplicate:";
    if(command.starts_with(vectorTransform)||command.starts_with(vectorDuplicate)) {
        if(!doc.current().vector) throw std::invalid_argument("Select a vector layer to transform");
        const bool duplicate=command.starts_with(vectorDuplicate);
        const auto matrix=parse_affine(command.substr(duplicate?vectorDuplicate.size():vectorTransform.size()));
        if(duplicate) {
            auto next=doc;
            change_layer(next,{LayerAction::duplicate,{}});
            transform_vector(next,matrix);
            doc=std::move(next);
        } else transform_vector(doc,matrix);
        return;
    }
    if(command.starts_with(L"pixels-transform:")||command.starts_with(L"pixels-quality:")||command.starts_with(L"bounds-transform:")) {
        if(!selection) throw std::invalid_argument("Select an area before transforming");
        const bool quality=command.starts_with(L"pixels-quality:");
        selection=transform_pixels(doc,*selection,parse_affine(command.substr(quality?15:17)),
            command.starts_with(L"bounds"),quality);
        return;
    }
    if(command.starts_with(L"mask-")) {
        edit_mask(doc,command,selection.get(),stop);
        return;
    }
    if(command.starts_with(L"paste-file:")) {
        auto args=command.substr(11);
        const auto mode=args.find(L':'),position=mode==args.npos?mode:args.find(L':',mode+1);
        const auto destination=args.substr(0,mode);
        if(position==args.npos||(destination!=L"new"&&destination!=L"active"&&destination!=L"object"))
            throw std::invalid_argument("Use paste-file:new|active|object:X,Y:PATH or paste-file:object:center:PATH");
        const std::filesystem::path path(args.substr(position+1));
        auto pixels=is_project(path)?composite(open_document(path)):load(path);
        const auto coordinates=args.substr(mode+1,position-mode-1);
        if(destination==L"object"&&coordinates==L"center") {
            place_object(doc,std::move(pixels));
            selection.reset();
            return;
        }
        const auto offset=parse_offset(coordinates);
        if(destination==L"object") {
            paste_object(doc,std::move(pixels),offset);
            selection.reset();
            return;
        }
        const auto area=paste_pixels(doc,pixels,destination==L"new",offset);
        SelectionOp crop;crop.shape=Shape::rectangle;crop.area=area;
        selection=select_region(doc.bounds(),nullptr,crop,nullptr);
        return;
    }
    if(command.starts_with(L"vector-add:")||command.starts_with(L"vector-edit:")) {
        const bool create=command.starts_with(L"vector-add:");
        auto args=command.substr(create?11:12);
        const bool constrain=create&&args.starts_with(L"constrain:");
        if(constrain) args.remove_prefix(10);
        auto ink=parse_vector(args);
        if(constrain) {
            if(ink.kind>=InkKind::text) throw std::invalid_argument("Constrain requires a vector shape");
            ink.end=constrained_shape_end(ink.kind,ink.start,ink.end);
        }
        if(!create && doc.current().vector && !args.starts_with(L"matrix:"))
            ink.matrix=doc.current().vector->matrix;
        change_vector(doc,std::move(ink),create);
        return;
    }
    if(command.starts_with(L"shape:") || command.starts_with(L"text:") || command.starts_with(L"styled-text:") ||
       command.starts_with(L"ink-style:") ||
       command.starts_with(L"font:") || command.starts_with(L"paragraph:") ||
       command.starts_with(L"fill:") ||
       command.starts_with(L"bucket:") || command.starts_with(L"gradient:") || command.starts_with(L"pattern:")) {
        if(doc.current().vector) throw std::invalid_argument("Rasterize the active layer before painting pixels");
        render_ink(doc,parse_ink(command),selection.get(),nullptr,nullptr,stop);
        return;
    }
    if(command.starts_with(L"layer-")) {
        change_layer(doc,parse_layer(command),selection.get());
        return;
    }
    if(command==L"select-reselect") {
        if(!selection) selection=state.deselected;
        return;
    }
    if(command.starts_with(L"select-")) {
        const auto op=parse_selection(command);
        if(op.shape==Shape::clear&&selection) state.deselected=selection;
        selection=select_document(doc,selection,op,nullptr,stop);
        return;
    }
    if(command==L"clear-pixels") {
        erase_selection(doc,selection.get());
        return;
    }
    if(command.starts_with(L"move:")) {
        const auto delta=parse_offset(command.substr(5));
        move_pixels(doc,selection.get(),delta);
        if(!doc.current().vector) selection=shift_selection(doc.bounds(),selection.get(),delta);
        return;
    }
    const bool repeat=command==L"repeat-effect";
    if(repeat&&!state.lastEffect) throw std::invalid_argument("Apply an effect before repeat-effect");
    const auto op=repeat?*state.lastEffect:parse_operation(command);
    if(is_stroke(op.kind)) {
        state.dirty={};
        size_t sampleIndex=0;
        auto previous=op.points.front();
        Patch original;
        StrokeCoverage coverage;
        const auto reference=op.cloneMerged&&op.strength?composite(doc):nullptr;
        const bool soft=feathered_brush(op);
        auto* snapshot=(blended_brush(op)||(op.kind==Kind::clone&&(!reference||reference==doc.current().image)))?
            &original:nullptr;
        for(const auto point : op.points) {
            if(stop.stop_requested()) return;
            const auto dirty=draw_segment(doc,op,previous,point,selection.get(),snapshot,
                {.image=reference.get(),.coverage=soft?&coverage:nullptr,.sampleIndex=sampleIndex++});
            UnionRect(&state.dirty,&state.dirty,&dirty);
            previous=point;
        }
    } else if(transform_document(doc,op,nullptr,selection.get(),stop)) {
        if(is_layer_adjustment(op.kind)) state.lastEffect=op;
        else {
            selection.reset();
            state.deselected.reset();
        }
    }
}

template<class Consume>
static void read_recipe_lines(std::istream& stream,Consume consume) {
    std::string line;
    while(std::getline(stream,line)) {
        if(line.starts_with("\xEF\xBB\xBF")) line.erase(0,3);
        if(line.ends_with('\r')) line.pop_back();
        if(!line.empty()&&line[0]!='#') consume(from_utf8(line));
    }
    if(stream.bad()) throw std::runtime_error("Read recipe");
}

void recipe_lines(std::istream& stream,const std::function<void(const std::wstring&)>& consume) {
    read_recipe_lines(stream,consume);
}

std::vector<std::wstring> read_recipe(std::istream& stream) {
    std::vector<std::wstring> commands;
    read_recipe_lines(stream,[&](std::wstring command){commands.push_back(std::move(command));});
    return commands;
}

BatchResult batch_recipe(const std::filesystem::path& input,const BatchOutput& output,
    const std::vector<std::wstring>& commands,bool preview,std::stop_token stop) {
    if(!preview && std::filesystem::equivalent(input,output.folder))
        throw std::invalid_argument("Choose a different output folder");
    const auto extension=format_extension(output.format);
    std::vector<std::filesystem::path> files;
    for(const auto& item:std::filesystem::directory_iterator(input)) {
        if(stop.stop_requested()) return {};
        if(!item.is_regular_file()) continue;
        if(!is_project(item.path())&&PathMatchSpecExW(item.path().filename().c_str(),rasterPattern,PMSF_MULTIPLE)!=S_OK)
            continue;
        files.push_back(item.path());
    }
    std::sort(files.begin(),files.end());
    BatchResult result;
    for(const auto& source:files) {
        if(stop.stop_requested()) break;
        try {
            const auto destination=preview?std::filesystem::path{}:output.folder/(source.filename().wstring()+extension);
            if(!preview&&std::filesystem::exists(destination))
                throw std::runtime_error("Output already exists");
            auto doc=open_document(source);
            WorkflowState state;
            for(const auto& command:commands) {
                if(stop.stop_requested()) return result;
                apply_operation(doc,state,command,stop);
            }
            if(stop.stop_requested()) break;
            if(preview) {
                auto image=composite(doc);
                Operation resize;resize.kind=Kind::resize;resize.quality=true;
                const auto scale=std::min({1.,240./image->width,180./image->height});
                resize.width=std::max(1,int(image->width*scale));resize.height=std::max(1,int(image->height*scale));
                auto sample=scale<1?transform(image,resize,nullptr,stop):std::move(image);
                if(stop.stop_requested()) break;
                result.previews.push_back(std::move(sample));
            } else if(output.format==Format::project) save_document(doc,destination,false);
            else save(*composite(doc),destination,output.format,false,output.jpeg);
            ++result.completed;
        } catch(const std::exception& e) {
            if(stop.stop_requested()) break;
            if(!result.failed) {
                result.firstFailed=source.filename();
                result.error=e.what();
            }
            ++result.failed;
        }
        if(preview && result.previews.size()==3) break;
    }
    return result;
}

}
