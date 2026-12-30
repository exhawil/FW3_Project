#include "document.hpp"
#include "raster_simd.hpp"
#include "../FW3 UI_Core/Fw3PreviewWire.hpp"
#include <fcntl.h>
#include <io.h>
#include "../FW3 UI_Core/Fw3AppLaunch.hpp"
#include "draw.hpp"
#include "workflow.hpp"
#include "live.hpp"
#include <cstring>
#include <objbase.h>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace edit;
void help() {
    std::cout <<
        "FW3 ImageEdit 1.0.111\n"
        "  Drawing show camera: camera:X,Y,HEIGHT,MS or camera:fit,MS (0..5000 ms)\n"
        "  Brush diameter 1..1024 px. For variable widths use stroke:MAX,100,100,smooth:ARGB:X,Y,D;X,Y,D;...\n"
        "  fw3imgedit show-create WIDTH HEIGHT AARRGGBB OUTPUT.fw3show RECIPE|- [MS] (default 180)\n"
        "  Open .fw3show in FW3ImageEdit.exe to play. Use info or export for headless inspection or rendering.\n"
        "  fw3imgedit info INPUT | layers INPUT | selections INPUT\n"
        "  fw3imgedit preview INPUT WIDTH HEIGHT (binary FWP1, up to 2048 per side)\n"
        "  fw3imgedit frame INPUT NUMBER OUTPUT (1 = first frame)\n"
        "  fw3imgedit fonts\n"
        "  fw3imgedit sample INPUT X Y [RADIUS] [LAYER]\n"
        "  fw3imgedit pick-object INPUT X Y [RADIUS] (returns a layer index or null)\n"
        "  fw3imgedit edit INPUT OUTPUT [OP ...] [--recipe FILE|-]\n"
        "  fw3imgedit new WIDTH HEIGHT RRGGBB OUTPUT [OP ...] [--recipe FILE|-]\n"
        "    Insert --live MS immediately after OUTPUT in new or edit to show operations in ImageEdit (0..5000 ms).\n"
        "  fw3imgedit batch INPUT_FOLDER OUTPUT_FOLDER RECIPE|- [--format png|jpeg|bmp|tiff|fw3edit]\n"
        "    Ctrl+C stops the batch after the current write. Each failed file is reported to stderr.\n"
        "  fw3imgedit recover-list RECOVERY_FOLDER\n"
        "  fw3imgedit recover RECOVERY_FOLDER NEW_OUTPUT.fw3edit [INDEX]\n"
        "  fw3imgedit export INPUT OUTPUT [WIDTHxHEIGHT|preset:N] [--jpeg-quality N]\n"
        "  fw3imgedit export-preset SLOT [png|jpeg|bmp|tiff WIDTHxHEIGHT [QUALITY]]\n"
        "  fw3imgedit extract INPUT OUTPUT active|merged|mask [SELECT_OP ...] [--origin]\n"
        "    --origin adds x and y (canvas coordinates) to the extraction result.\n"
        "Output: .fw3edit retains layers; PNG, JPEG, BMP and TIFF flatten visible layers.\n"
        "For JPEG output, edit, new, extract, frame and batch accept --jpeg-quality N (0..100, default 92)\n"
        "and --jpeg-background RRGGBB (default FFFFFF).\n"
        "Operations run in order. Recipe files or stdin contain UTF-8 operations, one per line.\n"
        "  select-save:NAME | select-load:NAME | select-remove:NAME (named project selections)\n"
        "  levels:rgb|red|green|blue:BLACK,GAMMA_PERCENT,WHITE | curves:CHANNEL:0,Y;X,Y;255,Y\n"
        "  vector-group:LAYERS:move:DX,DY | vector-group:LAYERS:duplicate\n"
        "    LAYERS are comma-separated layer indices. Alignment accepts left, horizontal-center, right,\n"
        "    top, vertical-center, bottom; distribution accepts space-horizontal or space-vertical.\n"
        "  layer-add[:NAME] | layer-import:PATH | layer-select:N (1 = bottom)\n"
        "  layer-import-frame:NUMBER:PATH (import a numbered frame as a raster layer)\n"
        "  layer-delete | layer-duplicate | layer-copy-selection[:NAME] (requires a raster selection)\n"
        "  layer-cut-selection[:NAME] (moves selected pixels to a new layer in place)\n"
        "  layer-up | layer-down | layer-merge-down\n"
        "  layer-move-to:N (1 = bottom, moves the active layer)\n"
        "  layer-flatten | layer-stamp[:NAME] (stamp keeps the source layers hidden)\n"
        "  layer-visible:0|1 | layer-opacity:0..100 | layer-rename:NAME\n"
        "  layer-show-only | layer-show-all\n"
        "  layer-lock:0|1\n"
        "  layer-flip-x | layer-flip-y | layer-rotate-180\n"
        "  layer-align:left|horizontal-center|right|top|vertical-center|bottom|center\n"
        "    Align the active layer to the selection bounds or canvas; its mask moves with it.\n"
        "  layer-mode:normal|multiply|screen|overlay|darken|lighten|difference|exclusion|hard-light\n"
        "             |additive|color-dodge|color-burn|soft-light|subtract|divide\n"
        "  layer-properties:OPACITY,VISIBLE,MODE:NAME\n"
        "  select-rect:MODE:X,Y,WIDTH,HEIGHT | select-ellipse:MODE:X,Y,WIDTH,HEIGHT\n"
        "  select-lasso:MODE:X,Y;X,Y;... | select-wand:MODE:X,Y,TOLERANCE,GLOBAL,MERGED\n"
        "  MODE = replace|add|subtract|intersect|xor. GLOBAL and MERGED are 0 or 1.\n"
        "  select-all | select-invert | select-clear | select-reselect | clear-pixels | move:X,Y\n"
        "  select-grow:RADIUS | select-shrink:RADIUS (1..256 px)\n"
        "  select-border:WIDTH (1..256 px, extra pixel on the inside for odd widths)\n"
        "  select-round:RADIUS (1..256 px, round selection corners)\n"
        "  select-fill-holes (fill enclosed gaps in the selection)\n"
        "  select-alpha:MODE:MINIMUM[,X,Y] (1..255, optional connected object at X,Y)\n"
        "  select-luma:MODE:MIN,MAX,MERGED (0..255 inclusive; MERGED=0 active layer, 1 composite)\n"
        "  select-layer-bounds (active layer's rectangular bounds before mask and opacity)\n"
        "  rotate90 | rotate90-ccw | rotate180 | flip-x | flip-y | invert | invert-alpha | grayscale | trim\n"
        "  rotate:DEGREES[:clip|expand[:quality|nearest]] (-180..180; one decimal)\n"
        "  resize:WIDTHxHEIGHT[:quality|nearest] | crop:X,Y,WIDTH,HEIGHT\n"
        "  canvas:WIDTHxHEIGHT[:top-left|top|top-right|left|center|right|bottom-left|bottom|bottom-right]\n"
        "  adjust:BRIGHTNESS,CONTRAST,HUE,SATURATION,BLACK,WHITE\n"
        "  blur:RADIUS | sharpen:RADIUS,STRENGTH (radius 1..64 px, strength 1..200%)\n"
        "  posterize:LEVELS (2..256 levels per RGB channel)\n"
        "  threshold:MIN[,MAX] (inclusive brightness range, 0..255)\n"
        "  pixelate:SIZE (square blocks, 2..128 px)\n"
        "  sepia:STRENGTH (0..100 percent)\n"
        "  color-to-alpha:RRGGBB[,STRENGTH] (0..100 percent, default 100)\n"
        "  white-balance:TEMPERATURE,TINT (-100..100 percent each; positive = warmer/magenta)\n"
        "  exposure:EV (-4.0..4.0; one decimal place)\n"
        "  auto-level (use the active layer or its selected pixels to estimate black and white points)\n"
        "  shadows-highlights:SHADOWS,HIGHLIGHTS (-100..100 percent each)\n"
        "  vignette:X,Y,RADIUS,STRENGTH (percent; inner radius 0..99, others 0..100)\n"
        "  repeat-effect (repeat the last applied effect in this edit or recipe)\n"
        "  mask-set | mask-remove | mask-invert | mask-apply | mask-stroke:... | mask-erase:...\n"
        "  mask-from-selection:RADIUS[,invert] (0..64 px, replace mask, keep selection)\n"
        "  mask-feather:RADIUS (0..64 px, soften the active layer mask)\n"
        "  mask-properties:DENSITY,ENABLED (0..100 percent, enabled 0 or 1)\n"
        "  mask-import:luma:FILE | mask-import:alpha:FILE (fit to document dimensions)\n"
        "  paste-file:new|active|object:X,Y:PATH | paste-file:object:center:PATH (fit without enlarging)\n"
        "    PATH may be an image or a .fw3edit project (use the visible composite).\n"
        "  pixels-quality:A,B,C,D,X,Y\n"
        "  stroke:DIAMETER[,OPACITY[,HARDNESS[,smooth|pixel]]]:AARRGGBB:X,Y;X,Y;...\n"
        "  start-width:PERCENT:stroke:... (0..100, may follow taper:PERCENT:)\n"
        "  taper:PERCENT:stroke:... (thin the end, 0 disables)\n"
        "  stroke:D,OPACITY,HARDNESS,smooth|flat|ink,PICKUP,GRAIN:ARGB:X,Y;... (pickup and grain 0..100)\n"
        "  stabilize:STRENGTH:stroke:... (path smoothing, 0..100 percent)\n"
        "  erase:DIAMETER[,OPACITY[,HARDNESS[,smooth|pixel]]]:X,Y;X,Y;...\n"
        "    Opacity and hardness range from 0 to 100. Mask strokes and erasers use the same settings.\n"
        "  pencil:AARRGGBB:X,Y;X,Y;... (1 px; replaces pixels, including alpha)\n"
        "  keep-alpha:stroke:... | keep-alpha:pencil:... (preserve layer alpha, skip transparent pixels)\n"
        "  clone:DIAMETER[,STRENGTH[,HARDNESS[,smooth|pixel]]]:SOURCE_X,SOURCE_Y:X,Y;X,Y;... (active raster layer)\n"
        "  heal | heal-merged (same arguments as clone, match surrounding color while copying texture)\n"
        "  clone-merged:DIAMETER[,STRENGTH[,HARDNESS[,smooth|pixel]]]:SOURCE_X,SOURCE_Y:X,Y;X,Y;... (visible composite)\n"
        "    Strength and hardness range from 0 to 100 (both default to 100).\n"
        "  shape:KIND:aa|pixel:WIDTH:AARRGGBB:X1,Y1,X2,Y2[:OUT_AARRGGBB[,0|1]]\n"
        "    KIND = line|rect|ellipse|rect-fill|ellipse-fill|arrow|highlight|round-rect|round-rect-fill\n"
        "    For round-rect and round-rect-fill, append ,RADIUS (0..8192 px) to X1,Y1,X2,Y2.\n"
        "    For filled shapes, append ,0 after OUT_AARRGGBB to save the color with the outline off.\n"
        "  fill:AARRGGBB | bucket:AARRGGBB:TOLERANCE:GLOBAL:MERGED:X,Y\n"
        "  pattern:checker|stripes|dots:SIZE:AARRGGBB:AARRGGBB:X,Y (size 2..256; anchor X,Y)\n"
        "  gradient:linear|radial:START_AARRGGBB:END_AARRGGBB:X1,Y1,X2,Y2[:POS=AARRGGBB,...]\n"
        "  vector-add:DRAW | vector-edit:DRAW | layer-rasterize\n"
        "  styled-text:aa|pixel:SIZE:ARGB:X,Y:WEIGHT,ITALIC,OUTLINE,OUT_ARGB,EFFECT[,STRENGTH,OPACITY]:TEXT\n"
        "  font:FAMILY:TEXT_DRAW (optional prefix for text or styled-text, use %3A for : and %25 for %)\n"
        "  paragraph:left|center|right,LINE_SPACING,TRACKING:TEXT_DRAW (50..300 percent, -64..128 px)\n"
        "    WEIGHT: 0 regular, 1 light, 2 bold.\n"
        "  ink-style:EFFECT,STRENGTH,OPACITY,ARGB|default,DASH,START_HEAD,END_HEAD:DRAW\n"
        "    EFFECT: 0 none, 1 shadow, 2 banded neon, 3 emboss, 4 smooth neon.\n"
        "    STRENGTH: 0..200. OPACITY: 0..100. Both default to 100.\n"
        "    DASH: 0 solid, 1 dash, 2 dot, 3 dash-dot, 4 dash-dot-dot.\n"
        "    HEAD: -1 default, 0 none, 1 triangle, 2 open, 3 stealth, 4 diamond, 5 oval.\n"
        "    Arrowheads apply to line and arrow shapes. Use -1,-1 for other shapes and text.\n"
        "  vector-transform:A,B,C,D,X,Y | pixels-transform:A,B,C,D,X,Y | bounds-transform:A,B,C,D,X,Y\n"
        "  vector-duplicate:A,B,C,D,X,Y (copy and transform the active vector)\n"
        "  vector-snap-move:DX,DY,RADIUS (snap to a nearby visible shape anchor; document pixels)\n"
        "  vector-add:constrain:shape:... (create a square, circle, or horizontal/vertical line)\n"
        "    Vector DRAW accepts the drawing operations above, optionally prefixed with matrix:A,B,C,D,X,Y:\n"
        "  text:aa|pixel:SIZE:AARRGGBB:X,Y:TEXT (escape newline as \\n)\n"
        "Quote operations containing spaces or semicolons. Colors accept RRGGBB or AARRGGBB.\n";
}

int number(std::wstring_view arg,int minimum,int maximum) {
    size_t used{};
    const int value=std::stoi(std::wstring(arg),&used);
    if(used!=arg.size() || value<minimum || value>maximum) throw std::invalid_argument("Number out of range");
    return value;
}

class LivePreview {
    HANDLE process_{},mapping_{};
    HWND window_{};
    void* pixels_{};
    size_t capacity_{};
    DWORD delay_{};
    ULONGLONG next_{};
    void release() {
        if(pixels_) UnmapViewOfFile(pixels_);
        if(mapping_) CloseHandle(mapping_);
        pixels_=nullptr;
        mapping_=nullptr;
    }
public:
    ~LivePreview() { release(); if(process_) CloseHandle(process_); }
    void start(const std::filesystem::path& output,int delay) {
        auto exe=fw3::app::executable();
        if(exe.empty()) throw std::runtime_error("Locate ImageEdit");
        exe.replace_filename(L"FW3ImageEdit.exe");
        const std::wstring args[]{L"--live-preview",std::to_wstring(GetCurrentProcessId()),
                                  std::filesystem::absolute(output).native()};
        if(!fw3::app::launch(exe,args,nullptr,&process_))
            throw std::runtime_error("Start ImageEdit preview");
        const auto childId=GetProcessId(process_);
        delay_=delay;
        const auto deadline=GetTickCount64()+10000;
        do {
            for(HWND w=nullptr;(w=FindWindowExW(nullptr,w,L"FW3ImageEdit.Window",nullptr));) {
                DWORD pid{};
                GetWindowThreadProcessId(w,&pid);
                if(pid==childId&&GetPropW(w,live::ready)) {window_=w;return;}
            }
        } while(GetTickCount64()<deadline&&WaitForSingleObject(process_,10)==WAIT_TIMEOUT);
        throw std::runtime_error("ImageEdit preview unavailable");
    }
    void show(const Document& doc) {
        if(!window_||WaitForSingleObject(process_,0)!=WAIT_TIMEOUT) return;
        const auto image=composite(doc);
        const auto bytes=image->count()*sizeof(Pixel);
        if(bytes!=capacity_) {
            release();
            auto name=live::mapping(GetCurrentProcessId(),bytes);
            mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,DWORD(bytes),name.c_str());
            if(!mapping_||GetLastError()==ERROR_ALREADY_EXISTS||
                !(pixels_=MapViewOfFile(mapping_,FILE_MAP_WRITE,0,0,bytes)))
                throw std::runtime_error("Allocate live preview");
            capacity_=bytes;
        }
        std::memcpy(pixels_,image->pixels.get(),bytes);
        const auto now=GetTickCount64();
        if(next_>now&&WaitForSingleObject(process_,DWORD(next_-now))!=WAIT_TIMEOUT) return;
        DWORD_PTR result{};
        if(!SendMessageTimeoutW(window_,live::frame,image->width,image->height,
            SMTO_ABORTIFHUNG|SMTO_BLOCK,5000,&result)||!result) {
            if(WaitForSingleObject(process_,100)==WAIT_OBJECT_0) {window_=nullptr;return;}
            throw std::runtime_error("Display live preview");
        }
        next_=GetTickCount64()+delay_;
    }
};

bool read_jpeg_option(JpegOptions& jpeg,Format format,int& index,int argc,wchar_t** argv) {
    const std::wstring_view key=argv[index];
    if(key!=L"--jpeg-quality"&&key!=L"--jpeg-background") return false;
    if(format!=Format::jpeg) throw std::invalid_argument("JPEG options require JPEG output");
    if(++index==argc) throw std::invalid_argument("JPEG option needs a value");
    if(key==L"--jpeg-quality") jpeg.quality=number(argv[index],0,100);
    else {
        const auto color=parse_color(argv[index]);
        if((color>>24)!=255) throw std::invalid_argument("JPEG background must be opaque");
        jpeg.background=color&0xffffffu;
    }
    return true;
}

Format batch_format(std::wstring_view value) {
    if(value==L"png") return Format::png;
    if(value==L"jpeg"||value==L"jpg") return Format::jpeg;
    if(value==L"bmp") return Format::bmp;
    if(value==L"tiff"||value==L"tif") return Format::tiff;
    if(value==L"fw3edit") return Format::project;
    throw std::invalid_argument("Expected png, jpeg, bmp, tiff or fw3edit");
}

std::string json(std::wstring_view text) {
    std::string result="\"";
    const auto length=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    std::string utf8(length,'\0');
    if(length) WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),utf8.data(),length,nullptr,nullptr);
    for(const auto c : utf8) {
        if (c=='"' || c=='\\') result+='\\';
        result+=c;
    }
    return result+'"';
}

void print_layers(const ProjectInfo& doc) {
    std::cout<<"{\"active\":"<<doc.active+1<<",\"layers\":[";
    for(size_t i=0;i<doc.layers.size();++i) {
        const auto& layer=doc.layers[i];
        if(i) std::cout<<',';
        std::cout<<"{\"index\":"<<i+1<<",\"name\":"<<json(layer.name)<<",\"visible\":"
            <<(layer.visible?"true":"false")<<",\"opacity\":"<<layer.opacity
            <<",\"blend\":"<<json(blend_name(layer.blend));
        if(!layer.object.empty()) std::cout<<",\"object\":"<<json(layer.object);
        if(layer.mask) std::cout<<",\"mask\":true,\"maskEnabled\":"<<(layer.maskEnabled?"true":"false")
                                <<",\"maskDensity\":"<<layer.maskDensity;
        if(layer.locked) std::cout<<",\"locked\":true";
        std::cout<<'}';
    }
    std::cout<<"]}\n";
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==1 || (argc==2 && std::wstring_view(argv[1])==L"--help")) {
            help();
            return argc==1?2:0;
        }
        const std::wstring_view command=argv[1];
        if(command==L"fonts"&&argc==2) {
            const auto families=list_text_families();
            std::cout<<"{\"fonts\":[";
            for(size_t i=0;i<families.size();++i) {
                const auto& family=families[i];
                if(i) std::cout<<',';
                std::cout<<"{\"name\":"<<json(family.name.empty()?defaultTextFamily:family.name)
                         <<",\"label\":"<<json(family.label)<<'}';
            }
            std::cout<<"]}\n";
            return 0;
        }
        Apartment com(COINIT_MULTITHREADED);
        if(command==L"preview") {
            namespace wire=fw3::preview_wire;
            if(argc!=5) throw std::invalid_argument("Expected preview INPUT WIDTH HEIGHT");
            const SIZE bounds{number(argv[3],1,wire::maxSide),number(argv[4],1,wire::maxSide)};
            auto image=open_preview(argv[2],bounds);
            // The temporary document has been released. Convert its final raster in place.
            premultiply(image->pixels.get(),image->pixels.get(),static_cast<int>(image->count()));
            const wire::ImageHeader header{wire::imageMagic,static_cast<UINT>(image->width),
                                           static_cast<UINT>(image->height),1};
            if(_setmode(_fileno(stdout),_O_BINARY)==-1 ||
               !wire::write_image(header,image->pixels.get(),image->count()*sizeof(Pixel)))
                throw std::runtime_error("Cannot write preview");
            return 0;
        }
        if(command==L"show-create"&&(argc==7||argc==8)) {
            DrawingShow show{number(argv[2],1,maxSide),number(argv[3],1,maxSide),parse_color(argv[4]),
                argc==8?number(argv[7],0,5000):180};
            std::ifstream file;
            if(std::wstring_view(argv[6])!=L"-") {
                file.open(std::filesystem::path(argv[6]),std::ios::binary);
                if(!file) throw std::runtime_error("Open recipe file");
            }
            show.commands=read_recipe(file.is_open()?static_cast<std::istream&>(file):std::cin);
            save_show(argv[5],show,true);
            std::cout<<"{\"width\":"<<show.width<<",\"height\":"<<show.height<<",\"frames\":"<<show.frames
                     <<",\"intervalMs\":"<<show.interval<<"}\n";
            return 0;
        }
        if(command==L"recover-list"&&argc==3) {
            const auto files=recovery_candidates(argv[2]);
            std::cout<<"{\"recoveries\":[";
            for(size_t i=0;i<files.size();++i) {
                if(i) std::cout<<',';
                WIN32_FILE_ATTRIBUTE_DATA attributes{};
                uint64_t unixTime{};
                if(GetFileAttributesExW(files[i].c_str(),GetFileExInfoStandard,&attributes)) {
                    const auto ticks=(uint64_t(attributes.ftLastWriteTime.dwHighDateTime)<<32)|
                        attributes.ftLastWriteTime.dwLowDateTime;
                    if(ticks>=116444736000000000ull) unixTime=(ticks-116444736000000000ull)/10000000;
                }
                std::cout<<"{\"index\":"<<i+1<<",\"path\":"<<json(files[i].wstring())
                    <<",\"modifiedUnix\":"<<unixTime<<'}';
            }
            std::cout<<"]}\n";
            return 0;
        }
        if(command==L"recover"&&(argc==4||argc==5)) {
            std::filesystem::path source;
            auto files=recovery_candidates(argv[2]);
            if(argc==5) {
                const auto index=number(argv[4],1,int(files.size()))-1;
                files={files[index]};
            }
            const auto doc=open_recovery(files,source);
            save_document(doc,argv[3],false);
            std::cout<<"{\"source\":"<<json(source.wstring())<<",\"width\":"<<doc.width<<
                ",\"height\":"<<doc.height<<",\"layers\":"<<doc.layers.size()<<"}\n";
            return 0;
        }
        if(command==L"export-preset"&&(argc==3||argc==5||argc==6)) {
            const auto slot=unsigned(number(argv[2],1,3));
            std::optional<ExportPreset> preset;
            if(argc>3) {
                const auto ext=std::wstring(L"preset.")+argv[3];
                const auto op=parse_operation(std::wstring(L"resize:")+argv[4]);
                preset=ExportPreset{op.width,op.height,argc==6?number(argv[5],0,100):defaultJpegQuality,format_of(ext)};
                if(!write_export_preset(slot,*preset)) throw std::runtime_error("Could not save export preset");
            } else preset=read_export_preset(slot);
            if(!preset) std::cout<<"null\n";
            else std::cout<<"{\"width\":"<<preset->width<<",\"height\":"<<preset->height<<",\"quality\":"<<
                preset->quality<<",\"extension\":"<<json(format_extension(preset->format))<<"}\n";
            return 0;
        }
        if(command==L"export"&&argc>=4) {
            const auto format=format_of(argv[3]);
            ExportPreset preset;
            int first=4;
            if(argc>4&&!std::wstring_view(argv[4]).starts_with(L"--")) {
                const std::wstring_view specification=argv[first++];
                if(specification.starts_with(L"preset:")) {
                    const auto saved=read_export_preset(unsigned(number(specification.substr(7),1,3)));
                    if(!saved||saved->format!=format) throw std::invalid_argument("Preset and output format must match");
                    preset=*saved;
                } else {
                    const auto size=parse_operation(L"resize:"+std::wstring(specification));
                    preset.width=size.width;preset.height=size.height;
                }
            }
            JpegOptions jpeg{preset.quality};
            for(int i=first;i<argc;++i)
                if(!read_jpeg_option(jpeg,format,i,argc,argv)) throw std::invalid_argument("Unknown export option");
            if(!is_show(argv[2])) {
                const SIZE target{preset.width,preset.height};
                auto image=is_project(argv[2])?resize_export(project_composite(argv[2]),target)
                    :preset.width?load_scaled(argv[2],target,ScaleMode::exact):load(argv[2]);
                preset.width=image->width;preset.height=image->height;
                save(*image,argv[3],format,true,jpeg);
            } else {
                const auto doc=open_document(argv[2]);
                if(!preset.width) {preset.width=doc.width;preset.height=doc.height;}
                if(preset.width==doc.width&&preset.height==doc.height) save_composite(doc,argv[3],format,true,jpeg);
                else save(*resize_export(composite(doc),{preset.width,preset.height}),argv[3],format,true,jpeg);
            }
            std::cout<<"{\"width\":"<<preset.width<<",\"height\":"<<preset.height<<"}\n";
            return 0;
        }
        if(command==L"batch" && argc>=5) {
            const std::filesystem::path input=argv[2],output=argv[3];
            BatchOutput target{output};
            bool jpegOptions=false;
            for(int i=5;i<argc;++i) {
                if(std::wstring_view(argv[i])==L"--format") {
                    if(++i==argc) throw std::invalid_argument("--format needs a value");
                    target.format=batch_format(argv[i]);
                } else if(read_jpeg_option(target.jpeg,Format::jpeg,i,argc,argv)) jpegOptions=true;
                else throw std::invalid_argument("Unknown batch option");
            }
            if(jpegOptions&&target.format!=Format::jpeg) throw std::invalid_argument("JPEG options require JPEG output");
            std::ifstream file;
            if(std::wstring_view(argv[4])!=L"-") {
                file.open(std::filesystem::path(argv[4]),std::ios::binary);
                if(!file) throw std::runtime_error("Open recipe file");
            }
            const auto commands=read_recipe(file.is_open()?static_cast<std::istream&>(file):std::cin);
            if(!std::filesystem::is_directory(input)) throw std::invalid_argument("Input folder does not exist");
            std::filesystem::create_directories(output);
            static std::stop_source cancel;
            const auto interrupt=+[](DWORD event)->BOOL {
                if(event!=CTRL_C_EVENT&&event!=CTRL_BREAK_EVENT) return FALSE;
                cancel.request_stop();
                return TRUE;
            };
            SetConsoleCtrlHandler(interrupt,TRUE);
            const auto result=batch_recipe(input,target,commands,false,cancel.get_token(),
                [](const std::filesystem::path& file,const char* error){
                    std::cerr<<"fw3imgedit: "<<json(file.wstring())<<": "<<error<<'\n';
                });
            SetConsoleCtrlHandler(interrupt,FALSE);
            const bool stopped=cancel.stop_requested();
            std::cout<<"{\"completed\":"<<result.completed<<",\"failed\":"<<result.failed<<
                (stopped?",\"cancelled\":true}\n":"}\n");
            if(stopped) return 130;
            return result.failed?1:0;
        }
        if(command==L"frame"&&argc>=5) {
            const auto index=UINT(number(argv[3],1,INT_MAX)-1);
            const bool project=is_project(argv[4]);
            const auto format=project?Format::project:format_of(argv[4]);
            JpegOptions jpeg;
            for(int i=5;i<argc;++i)
                if(!read_jpeg_option(jpeg,format,i,argc,argv)) throw std::invalid_argument("Unknown frame option");
            auto image=load_frame(argv[2],index);
            if(project) save_document(make_document(image),argv[4],true);
            else save(*image,argv[4],format,true,jpeg);
            std::cout<<"{\"width\":"<<image->width<<",\"height\":"<<image->height<<"}\n";
            return 0;
        }
        if(command==L"extract"&&argc>=5) {
            auto doc=open_document(argv[2]);
            const std::wstring_view mode=argv[4];
            if(mode!=L"active"&&mode!=L"merged"&&mode!=L"mask") throw std::invalid_argument("Expected active, merged or mask");
            const auto format=format_of(argv[3]);
            if(mode==L"mask"&&(!doc.current().mask||format==Format::jpeg))
                throw std::invalid_argument("Mask export requires a layer mask and PNG, BMP or TIFF output");
            WorkflowState state;
            JpegOptions jpeg;
            bool printOrigin=false;
            for(int i=5;i<argc;++i) {
                if(read_jpeg_option(jpeg,format,i,argc,argv)) continue;
                const std::wstring_view argument=argv[i];
                if(argument==L"--origin") {printOrigin=true;continue;}
                if(!argument.starts_with(L"select-")) throw std::invalid_argument("Expected selection operation");
                apply_operation(doc,state,argument);
            }
            const auto* selection=state.selection.get();
            const auto source=mode==L"active"?doc.current().image:
                mode==L"merged"?display_source(doc):nullptr;
            RECT output{};
            if(source) {
                const PixelExtraction pixels{*source,selection,mode==L"active"?&doc.current():nullptr};
                output=pixels.bounds();
                save(pixels,argv[3],format,true,jpeg);
            } else {
                const auto image=mode==L"mask"?extract_pixels(doc.current().mask,selection):
                    mode==L"active"?extract_layer_pixels(doc.current(),doc.bounds(),selection):
                        extract_composite_pixels(doc,selection);
                output=image->bounds();
                if(mode==L"mask") save_mask_image(*image,argv[3],format);
                else save(*image,argv[3],format,true,jpeg);
            }
            std::cout<<"{\"width\":"<<output.right-output.left<<",\"height\":"<<output.bottom-output.top;
            if(printOrigin) std::cout<<",\"x\":"<<(selection?selection->bounds.left:0)
                                    <<",\"y\":"<<(selection?selection->bounds.top:0);
            std::cout<<"}\n";
            return 0;
        }
        if(command==L"info" && argc==3) {
            if(is_show(argv[2])) {
                auto show=read_show(argv[2]);
                std::cout<<"{\"width\":"<<show.width<<",\"height\":"<<show.height<<",\"frames\":"<<show.frames
                         <<",\"intervalMs\":"<<show.interval<<",\"commands\":"<<show.commands.size()<<"}\n";
            } else if(is_project(argv[2])) {
                const auto doc=inspect_project(argv[2]);
                std::cout<<"{\"width\":"<<doc.width<<",\"height\":"<<doc.height
                         <<",\"frames\":1,\"layers\":"<<doc.layers.size()<<"}\n";
            } else {
                const auto info=inspect(argv[2]);
                std::cout<<"{\"width\":"<<info.width<<",\"height\":"<<info.height
                         <<",\"frames\":"<<info.frames<<"}\n";
            }
            return 0;
        }
        if(command==L"selections"&&argc==3) {
            const auto project=is_project(argv[2])?inspect_project(argv[2]):ProjectInfo{};
            std::cout<<"{\"selections\":[";
            for(size_t i=0;i<project.savedSelections.size();++i) {
                if(i) std::cout<<',';
                std::cout<<json(project.savedSelections[i]);
            }
            std::cout<<"]}\n";
            return 0;
        }
        if(command==L"layers" && argc==3) {
            if(is_project(argv[2])) print_layers(inspect_project(argv[2]));
            else {
                const auto doc=open_document(argv[2]);
                const auto& layer=doc.current();
                print_layers({doc.width,doc.height,0,{{layer.name,{},layer.opacity,
                    layer.visible,false,false,true,layer.blend,100}}});
            }
            return 0;
        }
        if(command==L"pick-object"&&argc>=5&&argc<=6) {
            const POINT point{number(argv[3],0,maxSide-1),number(argv[4],0,maxSide-1)};
            const auto picked=pick_object_file(argv[2],point,argc==6?number(argv[5],0,25):0);
            std::cout<<"{\"layer\":";
            if(!picked) std::cout<<"null";
            else std::cout<<picked;
            std::cout<<"}\n";
            return 0;
        }
        if(command==L"sample" && argc>=5 && argc<=7) {
            const POINT point{number(argv[3],0,maxSide-1),number(argv[4],0,maxSide-1)};
            const int radius=argc>=6?number(argv[5],0,25):0;
            const auto color=sample_file(argv[2],point,radius,argc==7?number(argv[6],1,int(layerLimit)):0);
            std::cout<<"{\"argb\":"<<json(color_text(color))<<"}\n";
            return 0;
        }
        Document doc;
        WorkflowState state;
        int out{};
        if(command==L"new" && argc>=6) {
            doc=make_document(number(argv[2],1,maxSide),number(argv[3],1,maxSide),parse_color(argv[4]));
            out=5;
        } else if(command==L"edit" && argc>=4) {
            out=3;
        } else throw std::invalid_argument("Invalid arguments. See --help");
        const bool project=is_project(argv[out]);
        const auto format=project?Format::project:format_of(argv[out]);
        JpegOptions jpeg;
        LivePreview preview;
        const int output=out;
        if(out+1<argc&&std::wstring_view(argv[out+1])==L"--live") {
            if(out+2>=argc) throw std::invalid_argument("--live needs milliseconds");
            if(doc.layers.empty()) doc=open_document(argv[2]);
            preview.start(argv[out],number(argv[out+2],0,5000));
            preview.show(doc);
            out+=2;
        }
        auto perform=[&](const std::wstring& op) {
            if(doc.layers.empty()) doc=begin_workflow(argv[2],state,op);
            else apply_operation(doc,state,op);
            if(!op.starts_with(L"select-")) preview.show(doc);
        };
        for(int i=out+1;i<argc;++i) {
            const std::wstring_view arg=argv[i];
            if(read_jpeg_option(jpeg,format,i,argc,argv)) continue;
            if(arg!=L"--recipe") {perform(argv[i]);continue;}
            if(++i==argc) throw std::invalid_argument("--recipe needs a path or -");
            if(std::wstring_view(argv[i])==L"-") recipe_lines(std::cin,perform);
            else {
                std::ifstream file(std::filesystem::path(argv[i]),std::ios::binary);
                if(!file) throw std::runtime_error("Open recipe file");
                recipe_lines(file,perform);
            }
        }
        if(doc.layers.empty()) doc=open_document(argv[2]);
        if(project) save_document(doc,argv[output],true);
        else save_composite(doc,argv[output],format,true,jpeg);
        std::cout<<"{\"width\":"<<doc.width<<",\"height\":"<<doc.height;
        if(project) std::cout<<",\"layers\":"<<doc.layers.size();
        std::cout<<"}\n";
        return 0;
    } catch(const std::invalid_argument& error) {
        std::cerr<<"fw3imgedit: "<<error.what()<<'\n';
        return 2;
    } catch(const std::out_of_range& error) {
        std::cerr<<"fw3imgedit: "<<error.what()<<'\n';
        return 2;
    } catch(const std::exception& error) {
        std::cerr<<"fw3imgedit: "<<error.what()<<'\n';
        return 1;
    }
}
