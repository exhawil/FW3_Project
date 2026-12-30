#include "draw.hpp"
#include <dwrite_1.h>
#include "codec.hpp"
#include "selection.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace edit {
namespace {
using Microsoft::WRL::ComPtr;
constexpr std::wstring_view shapes[]{L"line",L"rect",L"ellipse",L"rect-fill",L"ellipse-fill",L"arrow",L"highlight",
    L"round-rect",L"round-rect-fill"};
static_assert(std::size(shapes)==unsigned(InkKind::text));

void check(HRESULT hr,const char* step) {
    if(FAILED(hr)) throw std::runtime_error(step);
}

std::wstring_view next(std::wstring_view& args,wchar_t delimiter=L':') {
    const auto index=args.find(delimiter);
    if(index==args.npos) throw std::invalid_argument("Missing drawing parameter");
    const auto value=args.substr(0,index);
    args.remove_prefix(index+1);
    return value;
}

int integer(std::wstring_view input,int lower,int upper) {
    size_t used{};
    const int value=std::stoi(std::wstring(input),&used);
    if(used!=input.size()||value<lower||value>upper) throw std::invalid_argument("Drawing parameter out of range");
    return value;
}
POINT point(std::wstring_view x,std::wstring_view y) {
    return {integer(x,-maxSide,maxSide*2),integer(y,-maxSide,maxSide*2)};
}

std::wstring escape(std::wstring_view text) {
    std::wstring result;
    for(const auto ch : text) {
        if(ch==L'\r') result+=L"\\r";
        else if(ch==L'\n') result+=L"\\n";
        else if(ch==L'\t') result+=L"\\t";
        else if(ch==L'\\') result+=L"\\\\";
        else result+=ch;
    }
    return result;
}

std::wstring unescape(std::wstring_view text) {
    std::wstring result;
    for(size_t i=0;i<text.size();++i) {
        const auto c=text[i];
        if(c!=L'\\') {result+=c;continue;}
        if(++i==text.size()) throw std::invalid_argument("Unfinished text escape");
        switch(text[i]) {
        case L'r':result+=L'\r';break;
        case L'n':result+=L'\n';break;
        case L't':result+=L'\t';break;
        case L'\\':result+=L'\\';break;
        default:throw std::invalid_argument("Unknown text escape");
        }
    }
    return result;
}

constexpr size_t familyNameLimit=128;

std::wstring read_family(std::wstring_view field) {
    std::wstring family;
    for(size_t i=0;i<field.size();++i) {
        auto c=field[i];
        if(c==L'%') {
            const auto code=field.substr(i,3);
            if(code==L"%25") c=L'%';
            else if(code==L"%3A") c=L':';
            else throw std::invalid_argument("Use %25 for % and %3A for a colon in the font name");
            i+=2;
        }
        if(c<32||family.size()==familyNameLimit) throw std::invalid_argument("Invalid font family name");
        family+=c;
    }
    if(family.empty()) throw std::invalid_argument("Provide a font family name");
    return family==defaultTextFamily?std::wstring{}:family;
}

std::wstring font_prefix(std::wstring_view family) {
    if(family.empty()) return {};
    std::wstring command=L"font:";
    for(const auto c:family) {
        if(c==L'%') command+=L"%25";
        else if(c==L':') command+=L"%3A";
        else command+=c;
    }
    return command+L":";
}

Pixel blend(Pixel source,unsigned a,Pixel dest) {
    if(a==255||!(dest>>24)) return (a<<24)|(source&0xffffffu);
    const unsigned back=(dest>>24)*(255-a),front=a*255,opacity=front+back;
    Pixel result=((opacity+127)/255)<<24;
    for(unsigned bit=0;bit<24;bit+=8)
        result|=((((source>>bit)&255)*front+((dest>>bit)&255)*back+opacity/2)/opacity)<<bit;
    return result;
}

auto copy_layer(Document& doc) {
    const auto& layer=doc.current();
    if(!layer.image) doc.require_capacity(size_t(doc.width)*doc.height);
    auto output=allocate(doc.width,doc.height);
    if(layer.image) {
        const auto r=layer.content;
        for(int y=r.top;y<r.bottom;++y)
            std::copy(layer.image->row(y)+r.left,layer.image->row(y)+r.right,output->row(y)+r.left);
    }
    return output;
}

D2D1::Matrix3x2F affine(const std::array<float,6>& m) {
    return {m[0],m[1],m[2],m[3],m[4],m[5]};
}

bool paint_region(Document& doc,const Ink& ink,const Selection* selection,const Image* merged,std::stop_token stop,
                  SelectionPtr* bucketRegion) {
    if(stop.stop_requested()) return false;
    Selection region;
    const bool recoloring=ink.kind==InkKind::bucket&&bucketRegion&&*bucketRegion;
    if(ink.kind==InkKind::bucket) {
        if(!bucketRegion||!*bucketRegion) {
            const auto compositeImage=ink.merged&&!merged?composite(doc):nullptr;
            region=match_region(doc.bounds(),ink.start,ink.tolerance,ink.global,
                ink.merged?(merged?merged:compositeImage.get()):doc.current().image.get(),selection,stop);
            if(bucketRegion) *bucketRegion=std::make_shared<Selection>(std::move(region));
        }
        selection=bucketRegion?bucketRegion->get():&region;
    }
    const auto area=selection?selection->bounds:doc.bounds();
    if(IsRectEmpty(&area)) return false;
    if(recoloring&&selection->mask.empty()&&(ink.color>>24)==255) {
        auto& layer=doc.current();
        const auto bounds=doc.bounds();
        if(EqualRect(&area,&bounds)) {
            if(!layer.image) doc.require_capacity(size_t(doc.width)*doc.height);
            layer.image=create(doc.width,doc.height,ink.color);
        } else {
            auto output=copy_layer(doc);
            for(int y=area.top;y<area.bottom;++y)
                std::fill(output->row(y)+area.left,output->row(y)+area.right,ink.color);
            layer.image=std::move(output);
        }
        UnionRect(&layer.content,&layer.content,&area);
        return true;
    }
    const bool differentColors=ink.color!=ink.endColor;
    const bool gradient=ink.kind==InkKind::gradient&&differentColors&&
        (ink.start.x!=ink.end.x||ink.start.y!=ink.end.y);
    const bool patterned=ink.kind==InkKind::pattern&&differentColors;
    std::optional<GradientRamp> ramp;
    if(gradient) ramp.emplace(ink);
    const int tile=patterned?ink.size:1;
    const int period=patterned&&ink.pattern!=PatternKind::dots?tile*2:tile;
    const auto phase=[&](int value) {return (value%period+period)%period;};
    std::vector<Pixel> texture;
    if(patterned) {
        texture.resize(size_t(period)*period);
        for(int y=0;y<period;++y) for(int x=0;x<period;++x) {
            texture[size_t(y)*period+x]=pattern_pixel(ink,x,y);
        }
    }
    const int leftPhase=patterned?phase(area.left-ink.start.x):0;
    const auto output=copy_layer(doc);
    RECT updated{area.right,area.bottom,area.left,area.top};
    const bool masked=selection&&!selection->mask.empty();
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return false;
        auto dest=output->row(y);
        const auto allowed=masked?selection->mask_row(area.left,y):nullptr;
        const auto patternRow=patterned?texture.data()+size_t(phase(y-ink.start.y))*period:nullptr;
        int column=leftPhase;
        int first=area.right,last=area.left;
        for(int x=area.left;x<area.right;++x) {
            Pixel pixel=ink.color;
            if(patternRow) {
                pixel=patternRow[column];
                if(++column==period) column=0;
            }
            if(allowed&&!allowed[x-area.left]) continue;
            if(gradient) pixel=ramp->at(x,y);
            if(!(pixel>>24)) continue;
            const auto value=blend(pixel,pixel>>24,dest[x]);
            if(value==dest[x]) continue;
            dest[x]=value;
            first=std::min(first,x);last=x+1;
        }
        if(first<last) {
            updated.left=std::min(updated.left,LONG(first));
            updated.top=std::min(updated.top,LONG(y));
            updated.right=std::max(updated.right,LONG(last));
            updated.bottom=y+1;
        }
    }
    if(IsRectEmpty(&updated)) return false;
    auto& layer=doc.current();
    UnionRect(&layer.content,&layer.content,&updated);
    layer.image=output;
    return true;
}

IDWriteFactory& text_factory() {
    static const auto factory=[] {
        ComPtr<IDWriteFactory> result;
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(result.GetAddressOf())),"Open text renderer");
        return result;
    }();
    return *factory.Get();
}

ComPtr<IDWriteTextFormat> text_format(const Ink& ink) {
    auto& factory=text_factory();
    ComPtr<IDWriteTextFormat> format;
    constexpr DWRITE_FONT_WEIGHT weights[]{DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_WEIGHT_LIGHT,DWRITE_FONT_WEIGHT_BOLD};
    const wchar_t* family=defaultTextFamily;
    ComPtr<IDWriteFontCollection> fonts;
    if(!ink.textStyle.family.empty()) {
        check(factory.GetSystemFontCollection(&fonts),"Open system fonts");
        UINT32 index{};
        BOOL found{};
        check(fonts->FindFamilyName(ink.textStyle.family.c_str(),&index,&found),"Find text font");
        if(found) family=ink.textStyle.family.c_str();
    }
    check(factory.CreateTextFormat(family,fonts.Get(),weights[unsigned(ink.textStyle.weight)],
        ink.textStyle.italic?DWRITE_FONT_STYLE_ITALIC:DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,float(ink.size),L"ko-KR",&format),"Set text font");
    check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP),"Set text wrapping");
    return format;
}

struct GlyphGeometry final : IDWriteTextRenderer {
    ID2D1Factory& factory;
    std::vector<ComPtr<ID2D1TransformedGeometry>> runs;
    explicit GlyphGeometry(ID2D1Factory& owner):factory(owner){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** result) override {
        if(!result) return E_POINTER;
        *result=nullptr;
        if(iid!=__uuidof(IUnknown)&&iid!=__uuidof(IDWritePixelSnapping)&&iid!=__uuidof(IDWriteTextRenderer))
            return E_NOINTERFACE;
        *result=static_cast<IDWriteTextRenderer*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++references;}
    ULONG STDMETHODCALLTYPE Release() override {return --references;}
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*,BOOL* out) override {*out=TRUE;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*,DWRITE_MATRIX* out) override {*out={1,0,0,1,0,0};return S_OK;}
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*,FLOAT* out) override {*out=1;return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*,FLOAT,FLOAT,const DWRITE_UNDERLINE*,IUnknown*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*,FLOAT,FLOAT,const DWRITE_STRIKETHROUGH*,IUnknown*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*,FLOAT,FLOAT,IDWriteInlineObject*,BOOL,BOOL,IUnknown*) override {return S_OK;}
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*,FLOAT x,FLOAT y,DWRITE_MEASURING_MODE,const DWRITE_GLYPH_RUN* run,
                                         const DWRITE_GLYPH_RUN_DESCRIPTION*,IUnknown*) override {
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        auto hr=factory.CreatePathGeometry(&path);
        if(SUCCEEDED(hr)) hr=path->Open(&sink);
        if(SUCCEEDED(hr)) hr=run->fontFace->GetGlyphRunOutline(run->fontEmSize,run->glyphIndices,run->glyphAdvances,
            run->glyphOffsets,run->glyphCount,run->isSideways,(run->bidiLevel&1)!=0,sink.Get());
        if(SUCCEEDED(hr)) hr=sink->Close();
        ComPtr<ID2D1TransformedGeometry> placed;
        if(SUCCEEDED(hr)) hr=factory.CreateTransformedGeometry(path.Get(),D2D1::Matrix3x2F::Translation(x,y),&placed);
        if(SUCCEEDED(hr)) {
            try {runs.push_back(std::move(placed));}
            catch(const std::bad_alloc&) {return E_OUTOFMEMORY;}
        }
        return hr;
    }
private:
    ULONG references=1;
};
}

std::vector<TextFamily> list_text_families() {
    ComPtr<IDWriteFontCollection> collection;
    check(text_factory().GetSystemFontCollection(&collection,TRUE),"List system fonts");
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};
    GetUserDefaultLocaleName(locale,LOCALE_NAME_MAX_LENGTH);
    const auto localized=[](IDWriteLocalizedStrings& names,const wchar_t* localeName) {
        UINT32 index=0,length{};
        BOOL found{};
        if(!localeName[0]||FAILED(names.FindLocaleName(localeName,&index,&found))||!found) {
            if(FAILED(names.FindLocaleName(L"en-us",&index,&found))||!found) index=0;
        }
        if(FAILED(names.GetStringLength(index,&length))||!length||length>familyNameLimit) return std::wstring{};
        std::wstring name(length+1,L'\0');
        if(FAILED(names.GetString(index,name.data(),length+1))) return std::wstring{};
        name.resize(length);
        if(std::any_of(name.begin(),name.end(),[](wchar_t c){return c<32;})) return std::wstring{};
        return name;
    };
    std::vector<TextFamily> families;
    const auto count=collection->GetFontFamilyCount();
    families.reserve(size_t(count)+1);
    for(UINT32 i=0;i<count;++i) {
        ComPtr<IDWriteFontFamily> family;
        ComPtr<IDWriteLocalizedStrings> names;
        if(FAILED(collection->GetFontFamily(i,&family))||FAILED(family->GetFamilyNames(&names))) continue;
        auto name=localized(*names.Get(),L"en-us");
        if(name.empty()||name==defaultTextFamily) continue;
        auto label=localized(*names.Get(),locale);
        if(label.empty()) label=name;
        families.push_back({std::move(name),std::move(label)});
    }
    std::sort(families.begin(),families.end(),[](const TextFamily& a,const TextFamily& b) {
        const int order=CompareStringEx(LOCALE_NAME_USER_DEFAULT,NORM_IGNORECASE,a.label.c_str(),-1,b.label.c_str(),-1,nullptr,nullptr,0);
        return order==CSTR_EQUAL||!order?a.name<b.name:order==CSTR_LESS_THAN;
    });
    families.insert(families.begin(),TextFamily{L"",L"Segoe UI"});
    return families;
}

Ink parse_ink(std::wstring_view args) {
    Ink ink;
    auto type=next(args);
    std::wstring_view objectStyle;
    if(type==L"ink-style") {
        objectStyle=next(args);
        if(objectStyle.empty()) throw std::invalid_argument("Missing object style");
        type=next(args);
        if(type!=L"shape"&&type!=L"text"&&type!=L"styled-text"&&type!=L"font"&&type!=L"paragraph")
            throw std::invalid_argument("Object style requires a shape or text");
    }
    if(type==L"font") {
        ink.textStyle.family=read_family(next(args));
        type=next(args);
        if(type!=L"text"&&type!=L"styled-text"&&type!=L"paragraph")
            throw std::invalid_argument("Font must prefix a text drawing command");
    }
    if(type==L"paragraph") {
        auto fields=next(args);
        const auto alignment=next(fields,L',');
        if(alignment==L"center") ink.textStyle.align=TextAlign::center;
        else if(alignment==L"right") ink.textStyle.align=TextAlign::right;
        else if(alignment!=L"left") throw std::invalid_argument("Expected left, center or right");
        ink.textStyle.lineSpacing=integer(next(fields,L','),50,300);
        ink.textStyle.tracking=integer(fields,-64,128);
        type=next(args);
        if(type!=L"text"&&type!=L"styled-text") throw std::invalid_argument("Paragraph requires text");
    }
    if(type==L"fill") {
        ink.kind=InkKind::fill;ink.color=parse_color(args);return ink;
    }
    if(type==L"bucket") {
        ink.kind=InkKind::bucket;
        ink.color=parse_color(next(args));
        ink.tolerance=integer(next(args),0,100);
        ink.global=integer(next(args),0,1)!=0;
        ink.merged=integer(next(args),0,1)!=0;
        const auto x=next(args,L',');
        ink.start=point(x,args);
        return ink;
    }
    if(type==L"gradient") {
        ink.kind=InkKind::gradient;
        const auto mode=next(args);
        if(mode!=L"linear"&&mode!=L"radial") throw std::invalid_argument("Expected linear or radial");
        ink.radial=mode==L"radial";
        ink.color=parse_color(next(args));
        ink.endColor=parse_color(next(args));
        const auto stopSeparator=args.find(L':');
        auto coordinates=args.substr(0,stopSeparator);
        const auto x=next(coordinates,L','),y=next(coordinates,L','),x2=next(coordinates,L',');
        ink.start=point(x,y);ink.end=point(x2,coordinates);
        if(stopSeparator==args.npos) return ink;
        args.remove_prefix(stopSeparator+1);
        for(;;) {
            const auto comma=args.find(L',');
            auto stop=args.substr(0,comma);
            const int percent=integer(next(stop,L'='),1,99);
            if(ink.gradientStops.size()==gradientStopLimit||
               (!ink.gradientStops.empty()&&percent<=ink.gradientStops.back().percent))
                throw std::invalid_argument("Gradient stops must be distinct and in increasing order");
            ink.gradientStops.push_back({percent,parse_color(stop)});
            if(comma==args.npos) break;
            args.remove_prefix(comma+1);
        }
        return ink;
    }
    if(type==L"pattern") {
        ink.kind=InkKind::pattern;
        const auto style=next(args);
        if(style==L"checker") ink.pattern=PatternKind::checker;
        else if(style==L"stripes") ink.pattern=PatternKind::stripes;
        else if(style==L"dots") ink.pattern=PatternKind::dots;
        else throw std::invalid_argument("Expected checker, stripes or dots");
        ink.size=integer(next(args),2,256);
        ink.color=parse_color(next(args));
        ink.endColor=parse_color(next(args));
        const auto x=next(args,L',');
        ink.start=point(x,args);
        return ink;
    }
    if(type==L"text"||type==L"styled-text") ink.kind=InkKind::text;
    else {
        if(type!=L"shape") throw std::invalid_argument("Expected shape or text");
        const auto name=next(args);
        const auto found=std::find(std::begin(shapes),std::end(shapes),name);
        if(found==std::end(shapes)) throw std::invalid_argument("Unknown shape");
        ink.kind=InkKind(found-std::begin(shapes));
    }
    const auto aa=next(args);
    if(aa!=L"aa"&&aa!=L"pixel") throw std::invalid_argument("Expected aa or pixel");
    ink.antialias=aa==L"aa";
    ink.size=integer(next(args),1,256);
    ink.color=parse_color(next(args));
    auto first=next(args,L',');
    if(ink.kind==InkKind::text) {
        const auto y=next(args);
        ink.start=point(first,y);
        if(type==L"styled-text") {
            auto style=next(args);
            ink.textStyle.weight=TextWeight(integer(next(style,L','),0,2));
            ink.textStyle.italic=integer(next(style,L','),0,1)!=0;
            ink.textStyle.outline=integer(next(style,L','),0,32);
            ink.textStyle.outlineColor=parse_color(next(style,L','));
            if(style.find(L',')==style.npos) ink.textStyle.effect=TextEffect(integer(style,0,4));
            else {
                ink.textStyle.effect=TextEffect(integer(next(style,L','),0,4));
                ink.textStyle.effectStrength=integer(next(style,L','),0,200);
                ink.textStyle.effectOpacity=integer(style,0,100);
            }
        }
        ink.text=unescape(args);
        if(ink.text.empty()||ink.text.size()>4096) throw std::invalid_argument("Text needs 1 to 4096 characters");
    } else {
        const auto separator=args.find(L':');
        if(separator!=args.npos) {
            if(!filled_shape(ink.kind))
                throw std::invalid_argument("Only filled shapes accept an outline color");
            const auto style=args.substr(separator+1);
            const auto comma=style.find(L',');
            ink.endColor=parse_color(style.substr(0,comma));
            ink.outline=comma==style.npos||integer(style.substr(comma+1),0,1)!=0;
            ink.outlineColorSet=true;
            args=args.substr(0,separator);
        }
        const auto y=next(args,L',');
        const auto x2=next(args,L',');
        ink.start=point(first,y);
        if(rounded_shape(ink.kind)) {
            const auto y2=next(args,L',');
            ink.end=point(x2,y2);
            ink.cornerRadius=integer(args,0,maxCornerRadius);
        } else ink.end=point(x2,args);
    }
    if(!objectStyle.empty()) {
        auto& style=ink.textStyle;
        style.effect=TextEffect(integer(next(objectStyle,L','),0,4));
        style.effectStrength=integer(next(objectStyle,L','),0,200);
        style.effectOpacity=integer(next(objectStyle,L','),0,100);
        const auto color=next(objectStyle,L',');
        if(color!=L"default") style.effectColor=parse_color(color);
        ink.strokePattern=StrokePattern(integer(next(objectStyle,L','),0,4));
        const auto start=integer(next(objectStyle,L','),-1,5),end=integer(objectStyle,-1,5);
        if((start>=0||end>=0)&&!line_shape(ink.kind)) throw std::invalid_argument("Arrowheads require a line");
        if(ink.strokePattern!=StrokePattern::solid&&ink.kind>=InkKind::text)
            throw std::invalid_argument("Stroke patterns require a shape");
        if(start>=0) ink.startHead=Arrowhead(start);
        if(end>=0) ink.endHead=Arrowhead(end);
    }
    return ink;
}

std::wstring describe_ink(const Ink& ink) {
    const auto position=[](POINT p){return std::to_wstring(p.x)+L","+std::to_wstring(p.y);};
    if(ink.kind==InkKind::fill) return L"fill:"+color_text(ink.color);
    if(ink.kind==InkKind::pattern) {
        constexpr const wchar_t* patterns[]{L"checker",L"stripes",L"dots"};
        return L"pattern:"+std::wstring(patterns[unsigned(ink.pattern)])+L":"+std::to_wstring(ink.size)+L":"+
            color_text(ink.color)+L":"+color_text(ink.endColor)+L":"+std::to_wstring(ink.start.x)+L","+
            std::to_wstring(ink.start.y);
    }
    if(ink.kind==InkKind::bucket) return L"bucket:"+color_text(ink.color)+L":"+
        std::to_wstring(ink.tolerance)+L":"+std::to_wstring(ink.global)+L":"+
        std::to_wstring(ink.merged)+L":"+position(ink.start);
    if(ink.kind==InkKind::gradient) {
        auto result=std::wstring(ink.radial?L"gradient:radial:":L"gradient:linear:")+
            color_text(ink.color)+L":"+color_text(ink.endColor)+L":"+position(ink.start)+L","+position(ink.end);
        for(size_t i=0;i<ink.gradientStops.size();++i) {
            const auto& stop=ink.gradientStops[i];
            result+=(i?L",":L":")+std::to_wstring(stop.percent)+L"="+color_text(stop.color);
        }
        return result;
    }
    const bool text=ink.kind==InkKind::text;
    const auto& style=ink.textStyle;
    std::wstring prefix;
    if(style.effectColor||ink.strokePattern!=StrokePattern::solid||ink.startHead||ink.endHead||
       (!text&&(style.effect!=TextEffect::none||style.effectStrength!=100||style.effectOpacity!=100))) {
        prefix=L"ink-style:"+std::to_wstring(int(style.effect))+L","+std::to_wstring(style.effectStrength)+L","+
            std::to_wstring(style.effectOpacity)+L","+(style.effectColor?color_text(*style.effectColor):L"default")+L","+
            std::to_wstring(int(ink.strokePattern))+L","+std::to_wstring(ink.startHead?int(*ink.startHead):-1)+L","+
            std::to_wstring(ink.endHead?int(*ink.endHead):-1)+L":";
    }
    const bool styled=text&&(style.weight!=TextWeight::regular||style.italic||style.outline||
        style.effect!=TextEffect::none||style.effectStrength!=100||style.effectOpacity!=100);
    auto result=text?std::wstring(styled?L"styled-text:":L"text:"):L"shape:"+std::wstring(shapes[unsigned(ink.kind)])+L":";
    result+=std::wstring(ink.antialias?L"aa:":L"pixel:")+std::to_wstring(ink.size)+L":"+
        color_text(ink.color)+L":"+std::to_wstring(ink.start.x)+L","+std::to_wstring(ink.start.y);
    if(text) {
        if(styled) result+=L":"+std::to_wstring(unsigned(style.weight))+L","+std::to_wstring(style.italic)+L","+
            std::to_wstring(style.outline)+L","+color_text(style.outlineColor)+L","+std::to_wstring(unsigned(style.effect));
        if(styled&&(style.effectStrength!=100||style.effectOpacity!=100))
            result+=L","+std::to_wstring(style.effectStrength)+L","+std::to_wstring(style.effectOpacity);
        if(style.align!=TextAlign::left||style.lineSpacing!=100||style.tracking) {
            constexpr const wchar_t* names[]{L"left",L"center",L"right"};
            result=L"paragraph:"+std::wstring(names[unsigned(style.align)])+L","+
                std::to_wstring(style.lineSpacing)+L","+std::to_wstring(style.tracking)+L":"+result;
        }
        return prefix+font_prefix(style.family)+result+L":"+escape(ink.text);
    }
    result+=L","+position(ink.end);
    if(rounded_shape(ink.kind)) result+=L","+std::to_wstring(ink.cornerRadius);
    if(filled_shape(ink.kind)&&(ink.outline||ink.outlineColorSet)) {
        result+=L":"+color_text(ink.endColor);
        if(!ink.outline) result+=L",0";
    }
    return prefix+result;
}

Affine parse_affine(std::wstring_view values) {
    Affine matrix{};
    std::wistringstream input{std::wstring(values)};
    input.imbue(std::locale::classic());
    for(size_t i=0;i<matrix.size();++i) {
        float value{};
        if(!(input>>value) || !std::isfinite(value) || std::abs(value)>10000000.f ||
            (i+1<matrix.size() && input.get()!=L','))
            throw std::invalid_argument("Invalid affine transform");
        matrix[i]=value;
    }
    if(input.peek()!=std::char_traits<wchar_t>::eof()) throw std::invalid_argument("Invalid affine transform");
    return matrix;
}

Ink parse_vector(std::wstring_view args) {
    auto matrix=identityAffine;
    if(args.starts_with(L"matrix:")) {
        args.remove_prefix(7);
        matrix=parse_affine(next(args));
    }
    auto ink=parse_ink(args);
    if(ink.kind>InkKind::text) throw std::invalid_argument("Vector objects must be text or shapes");
    ink.matrix=matrix;
    return ink;
}

std::wstring describe_affine(const Affine& values) {
    std::wostringstream matrix;
    matrix.imbue(std::locale::classic());
    matrix<<std::setprecision(9)<<values[0];
    for(size_t i=1;i<values.size();++i) matrix<<L','<<values[i];
    return matrix.str();
}

static std::wstring vector_command(const Affine& matrix,std::wstring command) {
    if(matrix==identityAffine) return command;
    return L"matrix:"+describe_affine(matrix)+L":"+command;
}

std::wstring describe_bitmap_vector(const Affine& matrix,int width,int height) {
    return vector_command(matrix,L"bitmap:"+std::to_wstring(width)+L"x"+std::to_wstring(height));
}

std::wstring describe_vector(const Ink& ink) {
    if(ink.kind==InkKind::bitmap) return describe_bitmap_vector(ink.matrix,ink.bitmap->width,ink.bitmap->height);
    return vector_command(ink.matrix,describe_ink(ink));
}

void refresh_vector(Document& doc,IDWriteTextLayout* textLayout) {
    auto& layer=doc.current();
    layer.image.reset();
    layer.content={};
    layer.vectorBounds={};
    if(!layer.vector) return;
    const auto& ink=*layer.vector;
    if(ink.kind!=InkKind::bitmap) {render_ink(doc,ink,nullptr,nullptr,textLayout);return;}
    const auto& source=*ink.bitmap;
    layer.vectorBounds=source.bounds();
    const SelectionMapping mapping(doc.bounds(),layer.vectorBounds,ink.matrix);
    if(IsRectEmpty(&mapping.bounds)) {doc.require_capacity(0);return;}
    doc.require_capacity(size_t(doc.width)*doc.height);
    auto image=allocate(doc.width,doc.height);
    const auto& r=mapping.bounds;
    const auto& m=ink.matrix;
    if(std::abs(m[0])==1&&m[1]==0&&m[2]==0&&std::abs(m[3])==1&&
       m[4]==std::floor(m[4])&&m[5]==std::floor(m[5])) {
        const bool flipX=m[0]<0,flipY=m[3]<0;
        const int offsetX=int(m[4]),offsetY=int(m[5]);
        const int left=flipX?offsetX-r.right:r.left-offsetX;
        const int width=r.right-r.left;
        const auto normalize=[](Pixel pixel){return pixel>>24?pixel:0u;};
        for(int y=r.top;y<r.bottom;++y) {
            const auto input=source.row(flipY?offsetY-1-y:y-offsetY)+left;
            const auto output=image->row(y)+r.left;
            if(flipX) std::transform(std::make_reverse_iterator(input+width),std::make_reverse_iterator(input),output,normalize);
            else if(flipY) std::transform(input,input+width,output,normalize);
            else std::copy_n(input,width,output);
        }
    } else {
        const bool exact=preserves_pixel_size(m);
        for(int y=r.top;y<r.bottom;++y) for(int x=r.left;x<r.right;++x) {
            double sx{},sy{};
            mapping.source_position(x,y,sx,sy);
            if(sx>=0&&sy>=0&&sx<source.width&&sy<source.height)
                image->row(y)[x]=exact?source.row(int(sy))[int(sx)]:interpolate(source,sx-.5,sy-.5);
        }
    }
    layer.image=std::move(image);
    layer.content=r;
}

static void add_image_object(Document& doc,std::shared_ptr<Image> image,const Affine& matrix) {
    doc.require_capacity(image->count());
    change_layer(doc,{LayerAction::add,L"이미지 객체"});
    Ink ink;
    ink.kind=InkKind::bitmap;
    ink.matrix=matrix;
    ink.bitmap=std::move(image);
    doc.current().vector=std::make_shared<const Ink>(std::move(ink));
    refresh_vector(doc);
}

void paste_object(Document& doc,std::shared_ptr<Image> image,POINT offset) {
    add_image_object(doc,std::move(image),{1,0,0,1,float(offset.x),float(offset.y)});
}

void place_object(Document& doc,std::shared_ptr<Image> image) {
    const float scale=std::min({1.f,float(doc.width)/image->width,float(doc.height)/image->height});
    const float x=std::max(0.f,std::floor((doc.width-image->width*scale)/2));
    const float y=std::max(0.f,std::floor((doc.height-image->height*scale)/2));
    add_image_object(doc,std::move(image),{scale,0,0,scale,x,y});
}

static std::wstring text_layer_name(std::wstring_view text) {
    std::wstring name=L"텍스트 : ";
    const auto prefix=name.size();
    size_t characters=0, truncatedAt=0;
    bool space=false;
    for(size_t i=0;i<text.size();++i) {
        const auto ch=text[i];
        if(ch<=L' ') {space=name.size()>prefix;continue;}
        if(space) {
            name+=L' ';
            if(++characters==12) truncatedAt=name.size();
            space=false;
        }
        name+=ch;
        if(ch>=0xd800&&ch<=0xdbff&&i+1<text.size()&&text[i+1]>=0xdc00&&text[i+1]<=0xdfff)
            name+=text[++i];
        if(++characters==12) truncatedAt=name.size();
        if(characters>15) {name.resize(truncatedAt);name+=L"...";break;}
    }
    if(name.size()==prefix) name=L"텍스트";
    return name;
}

static std::wstring_view shape_name_prefix(InkKind kind) {
    if(kind==InkKind::line) return L"직선 ";
    if(kind==InkKind::arrow) return L"화살표 ";
    if(kind==InkKind::highlighter) return L"강조 표시 ";
    if(rounded_shape(kind)) return L"둥근 사각형 ";
    if(kind==InkKind::rectangle||kind==InkKind::filledRectangle) return L"사각형 ";
    return L"원 ";
}

static int shape_name_number(std::wstring_view name,std::wstring_view prefix) {
    if(!name.starts_with(prefix)) return 0;
    name.remove_prefix(prefix.size());
    if(name.empty()||name.size()>6||name.front()==L'0') return 0;
    int result=0;
    for(const auto ch:name) {
        if(ch<L'0'||ch>L'9') return 0;
        result=result*10+ch-L'0';
    }
    return result;
}

static std::wstring shape_layer_name(const Document& doc,std::wstring_view prefix) {
    int latest=0;
    for(const auto& layer:doc.layers) latest=std::max(latest,shape_name_number(layer.name,prefix));
    return std::wstring(prefix)+std::to_wstring(latest+1);
}

std::wstring vector_layer_name(const Document& doc,const Ink& ink) {
    if(ink.kind==InkKind::bitmap) return L"이미지 객체";
    return ink.kind==InkKind::text?text_layer_name(ink.text):shape_layer_name(doc,shape_name_prefix(ink.kind));
}

void change_vector(Document& doc,Ink ink,bool create) {
    if(ink.kind>InkKind::text) throw std::invalid_argument("Expected a text or shape vector");
    const bool text=ink.kind==InkKind::text;
    if(create) {
        change_layer(doc,{LayerAction::add,vector_layer_name(doc,ink)});
    } else {
        auto& layer=doc.current();
        layer.require_unlocked();
        if(!layer.vector||layer.vector->kind==InkKind::bitmap)
            throw std::invalid_argument("Select a text or shape object");
        const auto& previous=*layer.vector;
        const bool wasText=previous.kind==InkKind::text;
        if(wasText&&(layer.name==L"텍스트"||layer.name==text_layer_name(previous.text))) {
            if(!text||previous.text!=ink.text) layer.name=vector_layer_name(doc,ink);
        } else if(!wasText&&(layer.name==L"도형"||shape_name_number(layer.name,shape_name_prefix(previous.kind)))) {
            if(text||shape_name_prefix(previous.kind)!=shape_name_prefix(ink.kind)) layer.name=vector_layer_name(doc,ink);
        }
    }
    doc.current().vector=std::make_shared<const Ink>(std::move(ink));
    refresh_vector(doc);
}

void transform_object_mask(Layer& layer,RECT canvas,const Affine& matrix) {
    const auto source=layer.maskSource?layer.maskSource:layer.mask;
    const auto m=affine(layer.maskSource?layer.maskMatrix:identityAffine)*affine(matrix);
    const Affine combined{m._11,m._12,m._21,m._22,m._31,m._32};
    if(std::any_of(combined.begin(),combined.end(),[](float x){return !std::isfinite(x)||std::abs(x)>1.e7f;}))
        throw std::invalid_argument("Object mask transform is outside the supported range");
    const auto bounds=source->bounds();
    if(combined==identityAffine&&EqualRect(&bounds,&canvas)) {
        layer.mask=source;
        layer.maskSource.reset();
        return;
    }
    std::shared_ptr<Image> mask;
    if(const auto delta=integer_translation(combined);delta&&EqualRect(&bounds,&canvas)) {
        mask=translate_pixels(*source,bounds,*delta).first;
    } else {
        mask=allocate(canvas.right,canvas.bottom);
        const SelectionMapping mapping(canvas,bounds,combined);
        for(int y=mapping.bounds.top;y<mapping.bounds.bottom;++y)
            for(int x=mapping.bounds.left;x<mapping.bounds.right;++x) {
                const auto point=mapping.source_at(x,y);
                if(PtInRect(&bounds,point)) mask->row(y)[x]=source->row(point.y)[point.x];
            }
    }
    layer.maskSource=source;
    layer.maskMatrix=combined;
    layer.mask=std::move(mask);
}

void transform_vector(Document& doc,const Affine& matrix,bool moveMask) {
    if(moveMask) doc.current().require_unlocked();
    Ink ink=*doc.current().vector;
    const auto result=affine(ink.matrix)*affine(matrix);
    ink.matrix={result._11,result._12,result._21,result._22,result._31,result._32};
    if(std::any_of(ink.matrix.begin(),ink.matrix.end(),[](float x){return !std::isfinite(x)||std::abs(x)>1.e7f;}))
        throw std::invalid_argument("Transformed vector is outside the supported range");
    if(moveMask&&doc.current().mask&&matrix!=identityAffine) {
        transform_object_mask(doc.current(),doc.bounds(),matrix);
        if(!ink.bitmap) doc.require_capacity(0);
    }
    doc.current().vector=std::make_shared<const Ink>(std::move(ink));
    refresh_vector(doc);
}

Ink shape_outline(const Ink& shape) {
    Ink outline=shape;
    outline.kind=shape.kind==InkKind::filledRoundedRectangle?InkKind::roundedRectangle:
        shape.kind==InkKind::filledRectangle?InkKind::rectangle:InkKind::ellipse;
    outline.color=shape.endColor;
    outline.outline=false;
    return outline;
}

static float arrow_head_length(int width) {
    return std::max(9.f,float(width)*3.f);
}

GradientRamp::GradientRamp(const Ink& ink):
    origin_(ink.start),dx_(ink.end.x-ink.start.x),dy_(ink.end.y-ink.start.y),
    length_(dx_*dx_+dy_*dy_),radial_(ink.radial) {
    if(!length_||(ink.color==ink.endColor&&ink.gradientStops.empty())) {
        colors_.fill(ink.color);
        return;
    }
    colors_[0]=ink.color;
    factor_=256/(radial_?std::sqrt(length_):length_);
    if(ink.gradientStops.empty()) {
        for(unsigned i=1;i<colors_.size();++i) colors_[i]=mix_pixels(ink.color,ink.endColor,i);
        return;
    }
    GradientStop first{0,ink.color};
    size_t index=0;
    for(unsigned i=1;i<colors_.size();++i) {
        const int position=int(i)*100;
        while(index<ink.gradientStops.size()&&position>ink.gradientStops[index].percent*256)
            first=ink.gradientStops[index++];
        const GradientStop last=index<ink.gradientStops.size()?ink.gradientStops[index]:GradientStop{100,ink.endColor};
        const int span=last.percent-first.percent;
        colors_[i]=mix_pixels(first.color,last.color,(position-first.percent*256+span/2)/span);
    }
}

POINT constrained_shape_end(InkKind kind,POINT start,POINT end) {
    if(kind>=InkKind::text) return end;
    const LONG dx=end.x-start.x,dy=end.y-start.y;
    if(line_shape(kind)) {
        if(std::abs(dx)>=std::abs(dy)) end.y=start.y;
        else end.x=start.x;
        return end;
    }
    const auto side=std::max(std::abs(dx),std::abs(dy));
    return {start.x+(dx<0?-side:side),start.y+(dy<0?-side:side)};
}

std::span<const D2D1_POINT_2F> shape_anchors(const Ink& ink,std::array<D2D1_POINT_2F,4>& points) {
    if(ink.kind>=InkKind::text) return {};
    const auto start=D2D1::Point2F(float(ink.start.x),float(ink.start.y));
    const auto end=D2D1::Point2F(float(ink.end.x),float(ink.end.y));
    const auto& m=ink.matrix;
    const D2D1::Matrix3x2F world(m[0],m[1],m[2],m[3],m[4],m[5]);
    if(line_shape(ink.kind)) {
        points[0]=world.TransformPoint(start);
        points[1]=world.TransformPoint(end);
        return {points.data(),2};
    }
    const float x=(start.x+end.x)*.5f,y=(start.y+end.y)*.5f;
    if(ink.kind==InkKind::ellipse||ink.kind==InkKind::filledEllipse||rounded_shape(ink.kind))
        points={D2D1::Point2F(x,start.y),D2D1::Point2F(end.x,y),
                D2D1::Point2F(x,end.y),D2D1::Point2F(start.x,y)};
    else points={start,D2D1::Point2F(end.x,start.y),end,D2D1::Point2F(start.x,end.y)};
    for(auto& point:points) point=world.TransformPoint(point);
    return points;
}

std::optional<ShapeSnap> snap_shape_move(const Document& doc,D2D1_POINT_2F delta,D2D1_SIZE_F scale,float radius) {
    if(!doc.current().vector) return {};
    std::array<D2D1_POINT_2F,4> sourceAnchors,targetAnchors;
    const auto sources=shape_anchors(*doc.current().vector,sourceAnchors);
    if(sources.empty()) return {};
    std::optional<ShapeSnap> result;
    float closest=radius*radius;
    for(size_t i=0;i<doc.layers.size();++i) {
        const auto& layer=doc.layers[i];
        if(i==doc.active||!layer.visible||!layer.opacity||!layer.vector) continue;
        for(const auto target:shape_anchors(*layer.vector,targetAnchors)) {
            for(const auto source:sources) {
                const auto aligned=D2D1::Point2F(target.x-source.x,target.y-source.y);
                const float x=(aligned.x-delta.x)*scale.width,y=(aligned.y-delta.y)*scale.height;
                const float distance=x*x+y*y;
                if(distance>=closest) continue;
                closest=distance;
                result=ShapeSnap{aligned,target};
            }
        }
    }
    return result;
}

static float draw_arrowhead(ID2D1RenderTarget& target,ID2D1Brush& brush,Arrowhead head,
                            D2D1_POINT_2F tip,float dx,float dy,float length,float width,float spread) {
    if(head==Arrowhead::none) return 0;
    const float span=length*.55f;
    const auto point=[&](float along,float across) {
        return D2D1::Point2F(tip.x+dx*along-dy*across,tip.y+dy*along+dx*across);
    };
    if(head==Arrowhead::open) {
        target.DrawLine(point(length,span),tip,&brush,width);
        target.DrawLine(tip,point(length,-span),&brush,width);
        return 0;
    }
    ComPtr<ID2D1Factory> factory;
    target.GetFactory(&factory);
    if(head==Arrowhead::oval) {
        D2D1::Matrix3x2F world;
        target.GetTransform(&world);
        target.SetTransform(D2D1::Matrix3x2F(dx,dy,-dy,dx,tip.x,tip.y)*world);
        target.FillEllipse(D2D1::Ellipse(D2D1::Point2F(length*.5f,0),length*.5f+spread*.5f,
            span*.78f+spread*.5f),&brush);
        target.SetTransform(world);
        return length*.85f;
    }
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    check(factory->CreatePathGeometry(&path),"Build arrowhead");
    check(path->Open(&sink),"Open arrowhead");
    sink->BeginFigure(tip,D2D1_FIGURE_BEGIN_FILLED);
    const float edge=head==Arrowhead::diamond?length*.5f:length;
    sink->AddLine(point(edge,span));
    if(head==Arrowhead::diamond) sink->AddLine(point(length,0));
    if(head==Arrowhead::stealth) sink->AddLine(point(length*.62f,0));
    sink->AddLine(point(edge,-span));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    check(sink->Close(),"Close arrowhead");
    target.FillGeometry(path.Get(),&brush);
    if(spread>0) target.DrawGeometry(path.Get(),&brush,spread);
    return length*(head==Arrowhead::stealth?.62f:head==Arrowhead::diamond?.8f:1.f);
}

static void draw_shape_pass(ID2D1RenderTarget& target,ID2D1Brush& brush,const Ink& shape,
                             const D2D1_MATRIX_3X2_F* transform,float spread) {
    const auto p=[](POINT point){return D2D1::Point2F(float(point.x),float(point.y));};
    const auto a=p(shape.start),b=p(shape.end);
    target.SetAntialiasMode(shape.antialias?D2D1_ANTIALIAS_MODE_PER_PRIMITIVE:D2D1_ANTIALIAS_MODE_ALIASED);
    const float width=std::max(1.f,float(shape.size)+spread);
    ComPtr<ID2D1StrokeStyle> style;
    if(shape.strokePattern!=StrokePattern::solid&&!filled_shape(shape.kind)&&shape.kind!=InkKind::highlighter) {
        constexpr D2D1_DASH_STYLE patterns[]{D2D1_DASH_STYLE_SOLID,D2D1_DASH_STYLE_DASH,
            D2D1_DASH_STYLE_DOT,D2D1_DASH_STYLE_DASH_DOT,D2D1_DASH_STYLE_DASH_DOT_DOT};
        ComPtr<ID2D1Factory> factory;
        target.GetFactory(&factory);
        auto props=D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT,D2D1_CAP_STYLE_FLAT,
            D2D1_CAP_STYLE_ROUND,D2D1_LINE_JOIN_MITER,10.f,patterns[unsigned(shape.strokePattern)]);
        if(spread>0) {
            // Direct2D measures dashes in stroke widths. Keep their positions anchored to the original stroke.
            const float unit=float(shape.size)/width;
            const float dash=2*unit;
            const float dashes[]{shape.strokePattern==StrokePattern::dot?0.f:dash,dash,0.f,dash,0.f,dash};
            const UINT count=shape.strokePattern==StrokePattern::dashDotDot?6u:
                shape.strokePattern==StrokePattern::dashDot?4u:2u;
            props.dashStyle=D2D1_DASH_STYLE_CUSTOM;
            check(factory->CreateStrokeStyle(props,dashes,count,&style),"Create effect stroke");
        } else check(factory->CreateStrokeStyle(props,nullptr,0,&style),"Create dashed stroke");
    }
    if(line_shape(shape.kind)) {
        const auto* m=transform?D2D1::Matrix3x2F::ReinterpretBaseType(transform):nullptr;
        const auto start=m?m->TransformPoint(a):a,end=m?m->TransformPoint(b):b;
        const float dx=end.x-start.x,dy=end.y-start.y,length=std::hypot(dx,dy);
        if(length<.001f) return;
        const float ux=dx/length,uy=dy/length;
        const float head=std::min(length*.4f,arrow_head_length(shape.size));
        const auto first=shape.startHead.value_or(Arrowhead::none);
        const auto last=shape.endHead.value_or(shape.kind==InkKind::arrow?Arrowhead::open:Arrowhead::none);
        const float aTrim=draw_arrowhead(target,brush,first,start,ux,uy,head,width,spread);
        const float bTrim=draw_arrowhead(target,brush,last,end,-ux,-uy,head,width,spread);
        target.DrawLine(D2D1::Point2F(start.x+ux*aTrim,start.y+uy*aTrim),
                        D2D1::Point2F(end.x-ux*bTrim,end.y-uy*bTrim),&brush,width,style.Get());
        return;
    }
    const auto rect=D2D1::RectF(std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y));
    const float radius=std::min(float(shape.cornerRadius),std::min(rect.right-rect.left,rect.bottom-rect.top)*.5f);
    const auto rounded=D2D1::RoundedRect(rect,radius,radius);
    const auto ellipse=D2D1::Ellipse(D2D1::Point2F((rect.left+rect.right)/2,(rect.top+rect.bottom)/2),
        (rect.right-rect.left)/2,(rect.bottom-rect.top)/2);
    D2D1::Matrix3x2F world;
    if(transform) {
        const auto& m=*D2D1::Matrix3x2F::ReinterpretBaseType(transform);
        const bool sameWidth=std::abs(m._11*m._11+m._12*m._12-1.f)<1e-5f&&
            std::abs(m._21*m._21+m._22*m._22-1.f)<1e-5f&&std::abs(m._11*m._21+m._12*m._22)<1e-5f;
        if(!sameWidth&&(shape.kind==InkKind::rectangle||shape.kind==InkKind::ellipse||shape.kind==InkKind::roundedRectangle)) {
            ComPtr<ID2D1Factory> factory;
            target.GetFactory(&factory);
            ComPtr<ID2D1TransformedGeometry> geometry;
            if(shape.kind==InkKind::rectangle) {
                ComPtr<ID2D1RectangleGeometry> source;
                check(factory->CreateRectangleGeometry(rect,&source),"Build rectangle outline");
                check(factory->CreateTransformedGeometry(source.Get(),m,&geometry),"Transform rectangle outline");
            } else if(shape.kind==InkKind::roundedRectangle) {
                ComPtr<ID2D1RoundedRectangleGeometry> source;
                check(factory->CreateRoundedRectangleGeometry(rounded,&source),"Build rounded rectangle outline");
                check(factory->CreateTransformedGeometry(source.Get(),m,&geometry),"Transform rounded rectangle outline");
            } else {
                ComPtr<ID2D1EllipseGeometry> source;
                check(factory->CreateEllipseGeometry(ellipse,&source),"Build ellipse outline");
                check(factory->CreateTransformedGeometry(source.Get(),m,&geometry),"Transform ellipse outline");
            }
            target.DrawGeometry(geometry.Get(),&brush,width,style.Get());
            return;
        }
        target.GetTransform(&world);
        target.SetTransform(m*world);
    }
    switch(shape.kind) {
    case InkKind::rectangle:target.DrawRectangle(rect,&brush,width,style.Get());break;
    case InkKind::ellipse:target.DrawEllipse(ellipse,&brush,width,style.Get());break;
    case InkKind::filledRectangle:case InkKind::highlighter:target.FillRectangle(rect,&brush);break;
    case InkKind::filledEllipse:target.FillEllipse(ellipse,&brush);break;
    case InkKind::roundedRectangle:target.DrawRoundedRectangle(rounded,&brush,width,style.Get());break;
    case InkKind::filledRoundedRectangle:target.FillRoundedRectangle(rounded,&brush);break;
    default:break;
    }
    if(transform) target.SetTransform(world);
}

void draw_shape(ID2D1RenderTarget& target,ID2D1Brush& brush,const Ink& shape,
                const D2D1_MATRIX_3X2_F* transform) {
    draw_shape_pass(target,brush,shape,transform,0);
}

static D2D1_RECT_F transformed_bounds(POINT start,POINT end,const D2D1::Matrix3x2F& matrix,bool line=false) {
    const float x1=float(start.x),y1=float(start.y),x2=float(end.x),y2=float(end.y);
    const auto a=matrix.TransformPoint(D2D1::Point2F(x1,y1)),b=matrix.TransformPoint(D2D1::Point2F(x2,y2));
    if(line) return D2D1::RectF(std::min(a.x,b.x),std::min(a.y,b.y),std::max(a.x,b.x),std::max(a.y,b.y));
    const auto c=matrix.TransformPoint(D2D1::Point2F(x1,y2)),d=matrix.TransformPoint(D2D1::Point2F(x2,y1));
    return D2D1::RectF(std::min({a.x,b.x,c.x,d.x}),std::min({a.y,b.y,c.y,d.y}),
        std::max({a.x,b.x,c.x,d.x}),std::max({a.y,b.y,c.y,d.y}));
}

void TextArtwork::prepare(const Ink& ink) {
    const auto& style=ink.textStyle;
    if(!format_||size_!=ink.size||weight_!=style.weight||italic_!=style.italic||family_!=style.family) {
        format_=text_format(ink);
        size_=ink.size;
        weight_=style.weight;
        italic_=style.italic;
        family_=style.family;
    }
    ComPtr<IDWriteTextLayout> nextLayout;
    check(text_factory().CreateTextLayout(ink.text.data(),UINT32(ink.text.size()),format_.Get(),
        float(maxSide),float(maxSide),&nextLayout),"Measure text");
    if(style.tracking&&!ink.text.empty()) {
        ComPtr<IDWriteTextLayout1> spaced;
        check(nextLayout.As(&spaced),"Open character spacing");
        check(spaced->SetCharacterSpacing(0,float(style.tracking),0,{0,UINT32(ink.text.size())}),"Set character spacing");
    }
    if(style.lineSpacing!=100) {
        UINT32 count{};
        nextLayout->GetLineMetrics(nullptr,0,&count);
        if(count) {
            std::vector<DWRITE_LINE_METRICS> lines(count);
            check(nextLayout->GetLineMetrics(lines.data(),count,&count),"Measure line spacing");
            const float scale=style.lineSpacing/100.f;
            check(nextLayout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,lines[0].height*scale,
                lines[0].baseline*scale),"Set line spacing");
        }
    }
    if(style.align!=TextAlign::left) {
        DWRITE_TEXT_METRICS metrics{};
        check(nextLayout->GetMetrics(&metrics),"Measure paragraph width");
        check(nextLayout->SetMaxWidth(std::max(1.f,metrics.widthIncludingTrailingWhitespace)),"Set paragraph width");
        check(nextLayout->SetTextAlignment(style.align==TextAlign::center?DWRITE_TEXT_ALIGNMENT_CENTER:
            DWRITE_TEXT_ALIGNMENT_TRAILING),"Set paragraph alignment");
    }
    layout=std::move(nextLayout);
    geometry.Reset();
    glow={};
}

static float effect_radius(const Ink& ink) {
    const float basis=ink.kind==InkKind::text?std::clamp(ink.size*.18f,3.f,34.f):
        std::clamp(ink.size*.7f,7.f,34.f);
    return basis*ink.textStyle.effectStrength/100.f;
}

Pixel default_effect_color(TextEffect effect) {
    if(effect==TextEffect::shadow) return 0xff000000u;
    if(effect==TextEffect::emboss) return 0xff101926u;
    return 0xff50e9ffu;
}

static void blur_alpha(const float* source,float* dest,int lines,int length,int stride,int advance,int radius) {
    const float scale=1.f/(radius*2+1);
    for(int row=0;row<lines;++row,source+=advance,dest+=advance) {
        float sum=0;
        for(int i=0;i<=radius&&i<length;++i) sum+=source[i*stride];
        for(int i=0;i<length;++i) {
            dest[i*stride]=sum*scale;
            if(i>=radius) sum-=source[(i-radius)*stride];
            if(i+radius+1<length) sum+=source[(i+radius+1)*stride];
        }
    }
}

template<class Mask>
static void smooth_glow(ID2D1RenderTarget& target,GlowBitmap& cache,D2D1_RECT_F bounds,float radius,
                        Pixel color,float opacity,bool antialias,const Mask& mask) {
    color&=0xffffffu;
    if(!cache.image||cache.target!=&target||cache.radius!=radius||cache.color!=color||cache.antialias!=antialias) {
        const float margin=std::ceil(radius*1.3f)+5;
        bounds=D2D1::RectF(bounds.left-margin,bounds.top-margin,bounds.right+margin,bounds.bottom+margin);
        const float w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
        if(w<=0||h<=0) return;
        const float scale=std::min({1.f,4096.f/std::max(w,h),std::sqrt(1048576.f/(w*h))});
        const int width=std::max(1,int(std::ceil(w*scale))),height=std::max(1,int(std::ceil(h*scale)));
        const int kernel=std::max(1,int(std::lround(radius*scale*.36f)));
        std::optional<Apartment> com;
        APTTYPE apartment{};
        APTTYPEQUALIFIER qualifier{};
        if(CoGetApartmentType(&apartment,&qualifier)==CO_E_NOTINITIALIZED) com.emplace(COINIT_APARTMENTTHREADED);
        ComPtr<IWICImagingFactory> wic;
        check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)),"Open glow renderer");
        ComPtr<IWICBitmap> area;
        check(wic->CreateBitmap(width,height,GUID_WICPixelFormat32bppPBGRA,WICBitmapCacheOnLoad,&area),
            "Allocate glow mask");
        ComPtr<ID2D1Factory> factory;
        target.GetFactory(&factory);
        ComPtr<ID2D1RenderTarget> surface;
        const auto format=D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED);
        check(factory->CreateWicBitmapRenderTarget(area.Get(),D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,format,96,96),&surface),"Create glow mask");
        ComPtr<ID2D1SolidColorBrush> white;
        check(surface->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),&white),"Create glow brush");
        surface->BeginDraw();
        surface->Clear(D2D1::ColorF(0,0,0,0));
        surface->SetAntialiasMode(antialias?D2D1_ANTIALIAS_MODE_PER_PRIMITIVE:D2D1_ANTIALIAS_MODE_ALIASED);
        surface->SetTransform(D2D1::Matrix3x2F(scale,0,0,scale,-bounds.left*scale,-bounds.top*scale));
        mask(*surface.Get(),*white.Get());
        check(surface->EndDraw(),"Render glow mask");
        const size_t count=size_t(width)*height;
        std::vector<Pixel> pixels(count);
        check(area->CopyPixels(nullptr,width*4,UINT(count*4),reinterpret_cast<BYTE*>(pixels.data())),"Read glow mask");
        std::vector<float> alpha(count),temp(count);
        for(size_t i=0;i<count;++i) alpha[i]=float(pixels[i]>>24);
        for(int pass=0;pass<3;++pass) {
            blur_alpha(alpha.data(),temp.data(),height,width,1,width,kernel);
            blur_alpha(temp.data(),alpha.data(),width,height,width,1,kernel);
        }
        for(size_t i=0;i<count;++i) {
            const auto a=Pixel(std::clamp(std::lround(alpha[i]*1.65f),0l,255l));
            pixels[i]=(a<<24)|((((color>>16&255)*a+127)/255)<<16)|
                ((((color>>8&255)*a+127)/255)<<8)|((color&255)*a+127)/255;
        }
        GlowBitmap result;
        check(target.CreateBitmap(D2D1::SizeU(width,height),pixels.data(),width*4,
            D2D1::BitmapProperties(format,96,96),&result.image),"Upload smooth glow");
        result.target=&target;
        result.bounds=D2D1::RectF(bounds.left,bounds.top,bounds.left+width/scale,bounds.top+height/scale);
        result.radius=radius;
        result.color=color;
        result.antialias=antialias;
        cache=std::move(result);
    }
    target.DrawBitmap(cache.image.Get(),cache.bounds,opacity,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

template<class Stroke>
static void draw_effect(TextEffect effect,Pixel color,float radius,float opacity,const Stroke& stroke) {
    const auto rgb=color&0xffffffu;
    if(effect==TextEffect::neon) {
        for(int ring=8;ring>=1;--ring) stroke(rgb,opacity*(.045f+(8-ring)*.017f),radius*.29f*ring,0,0);
        stroke(rgb,.66f*opacity,std::max(1.f,radius*.33f),0,0);
    } else if(effect==TextEffect::shadow) {
        for(int ring=3;ring>=1;--ring) stroke(rgb,.16f*opacity,radius*.34f*ring,radius*.53f,radius*.64f);
        stroke(rgb,.52f*opacity,0,radius*.53f,radius*.64f);
    } else if(effect==TextEffect::emboss) {
        stroke(0xffffff,.65f*opacity,0,-radius*.3f,-radius*.3f);
        stroke(rgb,.73f*opacity,0,radius*.36f,radius*.36f);
    }
}

void paint_vector_shape(ID2D1RenderTarget& target,ID2D1SolidColorBrush& brush,const Ink& ink,
                        const D2D1_MATRIX_3X2_F* transform,float alpha,ShapeArtwork* artwork) {
    const auto tint=[&](Pixel color){brush.SetColor(D2D1::ColorF(color&0xffffffu,alpha*(color>>24)/255.f));};
    const auto& style=ink.textStyle;
    if(style.has_effect()) {
        D2D1::Matrix3x2F world;
        target.GetTransform(&world);
        const float radius=effect_radius(ink);
        const auto color=style.effectColor.value_or(default_effect_color(style.effect));
        const float opacity=alpha*style.effectOpacity*(color>>24)/25500.f;
        const bool filled=filled_shape(ink.kind)||ink.kind==InkKind::highlighter;
        if(opacity>0&&style.effect==TextEffect::smoothNeon) {
            auto m=transform?*D2D1::Matrix3x2F::ReinterpretBaseType(transform):D2D1::Matrix3x2F::Identity();
            const auto translation=D2D1::Matrix3x2F::Translation(m._31,m._32);
            m._31=m._32=0;
            const Affine linear{m._11,m._12,m._21,m._22,0,0};
            const float pad=ink.kind==InkKind::arrow||ink.startHead||ink.endHead
                ?arrow_head_length(ink.size):ink.size*.5f+2;
            auto bounds=transformed_bounds(ink.start,ink.end,m,line_shape(ink.kind));
            bounds.left-=pad;
            bounds.top-=pad;
            bounds.right+=pad;
            bounds.bottom+=pad;
            ShapeArtwork temporary;
            auto& cache=artwork?*artwork:temporary;
            if(cache.start.x!=ink.start.x||cache.start.y!=ink.start.y||cache.end.x!=ink.end.x||
               cache.end.y!=ink.end.y||cache.transform!=linear||cache.kind!=ink.kind||cache.size!=ink.size||
               cache.cornerRadius!=ink.cornerRadius||cache.outline!=ink.outline||cache.strokePattern!=ink.strokePattern||
               cache.startHead!=ink.startHead||cache.endHead!=ink.endHead) {
                cache={{},ink.start,ink.end,linear,ink.kind,ink.size,ink.cornerRadius,ink.outline,
                    ink.strokePattern,ink.startHead,ink.endHead};
            }
            target.SetTransform(translation*world);
            const auto local=linear==identityAffine?nullptr:&m;
            smooth_glow(target,cache.glow,bounds,radius,color,opacity,ink.antialias,[&](auto& surface,auto& white) {
                draw_shape(surface,white,ink,local);
                if(ink.outline) draw_shape(surface,white,shape_outline(ink),local);
            });
            target.SetTransform(world);
        } else if(opacity>0) {
            draw_effect(style.effect,color,radius,opacity,[&](UINT32 rgb,float amount,float spread,float x,float y) {
                target.SetTransform(D2D1::Matrix3x2F::Translation(x,y)*world);
                brush.SetColor(D2D1::ColorF(rgb,amount));
                if(filled&&spread>0) {
                    auto pass=ink.kind==InkKind::highlighter?ink:shape_outline(ink);
                    if(ink.kind==InkKind::highlighter) pass.kind=InkKind::rectangle;
                    pass.size=ink.outline?ink.size:0;
                    pass.strokePattern=StrokePattern::solid;
                    draw_shape_pass(target,brush,pass,transform,spread);
                } else draw_shape_pass(target,brush,ink,transform,spread);
            });
            target.SetTransform(world);
        }
    }
    tint(ink.color);
    draw_shape(target,brush,ink,transform);
    if(ink.outline) {
        const auto outline=shape_outline(ink);
        tint(outline.color);
        draw_shape(target,brush,outline,transform);
    }
}

void TextArtwork::draw(ID2D1RenderTarget& target,ID2D1SolidColorBrush& brush,const Ink& ink,bool mask) {
    target.SetTextAntialiasMode(ink.antialias?D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE:D2D1_TEXT_ANTIALIAS_MODE_ALIASED);
    const auto origin=D2D1::Point2F(float(ink.start.x),float(ink.start.y));
    const auto primary=brush.GetColor();
    const auto& style=ink.textStyle;
    if(style.decorated()) {
        if(!geometry) {
            ComPtr<ID2D1Factory> factory;
            target.GetFactory(&factory);
            GlyphGeometry builder(*factory.Get());
            check(layout->Draw(nullptr,&builder,0,0),"Build glyph outlines");
            if(!builder.runs.empty()) {
                std::vector<ID2D1Geometry*> paths;
                for(auto& run:builder.runs) paths.push_back(run.Get());
                check(factory->CreateGeometryGroup(D2D1_FILL_MODE_WINDING,paths.data(),UINT32(paths.size()),&geometry),
                    "Combine glyph outlines");
            }
            if(!roundedStroke) {
                const auto rounded=D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND,D2D1_CAP_STYLE_ROUND,
                    D2D1_CAP_STYLE_ROUND,D2D1_LINE_JOIN_ROUND);
                check(factory->CreateStrokeStyle(rounded,nullptr,0,&roundedStroke),"Create rounded text stroke");
            }
        }
        if(geometry) {
            D2D1::Matrix3x2F world;
            target.GetTransform(&world);
            target.SetAntialiasMode(ink.antialias?D2D1_ANTIALIAS_MODE_PER_PRIMITIVE:D2D1_ANTIALIAS_MODE_ALIASED);
            const float radius=effect_radius(ink);
            const auto effectColor=style.effectColor.value_or(default_effect_color(style.effect));
            const float effectAlpha=style.effectOpacity*(effectColor>>24)/25500.f;
            const auto stroke=[&](UINT32 rgb,float alpha,float width,float x=0,float y=0) {
                target.SetTransform(D2D1::Matrix3x2F::Translation(origin.x+x,origin.y+y)*world);
                brush.SetColor(D2D1::ColorF(rgb,alpha));
                if(width>0) target.DrawGeometry(geometry.Get(),&brush,width,roundedStroke.Get());
                else target.FillGeometry(geometry.Get(),&brush);
            };
            if(style.has_effect()&&effectAlpha>0&&style.effect==TextEffect::smoothNeon) {
                D2D1_RECT_F bounds{};
                check(geometry->GetBounds(nullptr,&bounds),"Measure glow bounds");
                target.SetTransform(D2D1::Matrix3x2F::Translation(origin.x,origin.y)*world);
                smooth_glow(target,glow,bounds,radius,effectColor,effectAlpha,ink.antialias,[&](auto& surface,auto& white) {
                    surface.FillGeometry(geometry.Get(),&white);
                });
            } else if(style.has_effect()&&effectAlpha>0) {
                draw_effect(style.effect,effectColor,radius,effectAlpha,stroke);
            }
            if(style.outline) stroke(style.outlineColor&0xffffffu,float(style.outlineColor>>24)/255,2.f*style.outline);
            target.SetTransform(world);
        }
    }
    brush.SetColor(mask?D2D1::ColorF(D2D1::ColorF::White):primary);
    target.DrawTextLayout(origin,layout.Get(),&brush);
}

static int ink_padding(const Ink& ink) {
    int padding=ink.kind==InkKind::highlighter?2:ink.size/2+2;
    if(ink.kind==InkKind::arrow||ink.startHead||ink.endHead) padding+=int(std::ceil(arrow_head_length(ink.size)));
    if(ink.textStyle.has_effect()) padding+=int(std::ceil(effect_radius(ink)*1.3f))+5;
    return ink.kind==InkKind::text?std::max(padding,ink.textStyle.outline+4):padding;
}

RECT ink_bounds(const Ink& ink,IDWriteTextLayout* layout) {
    const int padding=ink_padding(ink);
    if(ink.kind==InkKind::text) {
        if(!layout) return {};
        DWRITE_TEXT_METRICS metrics{};
        check(layout->GetMetrics(&metrics),"Measure text");
        return {ink.start.x-padding,ink.start.y-padding,ink.start.x+LONG(std::ceil(metrics.width))+padding,
                ink.start.y+LONG(std::ceil(metrics.height))+padding};
    }
    return {std::min(ink.start.x,ink.end.x)-padding,std::min(ink.start.y,ink.end.y)-padding,
            std::max(ink.start.x,ink.end.x)+padding,std::max(ink.start.y,ink.end.y)+padding};
}

bool render_ink(Document& doc,const Ink& ink,const Selection* selection,const Image* merged,IDWriteTextLayout* textLayout,
                std::stop_token stop,SelectionPtr* bucketRegion) {
    if(!doc.current().vector) doc.current().require_unlocked();
    const bool decorated=ink.kind==InkKind::text?ink.textStyle.decorated():ink.textStyle.has_effect();
    const bool extraColor=ink.outline||ink.kind==InkKind::gradient||ink.kind==InkKind::pattern;
    const bool transparent=!decorated&&!(ink.color>>24)&&(!extraColor||!(ink.endColor>>24));
    if(transparent && !doc.current().vector) return false;
    if(ink.kind>InkKind::text) return paint_region(doc,ink,selection,merged,stop,bucketRegion);
    const auto clip=selection?selection->bounds:doc.bounds();
    TextArtwork text;
    if(ink.kind==InkKind::text) {
        if(textLayout) text.layout=textLayout;
        else text.prepare(ink);
    }
    RECT draw=ink_bounds(ink,text.layout.Get());
    if(doc.current().vector) UnionRect(&doc.current().vectorBounds,&doc.current().vectorBounds,&draw);
    if(transparent) return false;
    const auto matrix=affine(ink.matrix);
    if(ink.matrix!=identityAffine) {
        const float margin=text.layout?0.f:float(ink_padding(ink));
        const auto bounds=text.layout?transformed_bounds({draw.left,draw.top},{draw.right,draw.bottom},matrix):
            transformed_bounds(ink.start,ink.end,matrix,line_shape(ink.kind));
        draw={
            LONG(std::clamp(std::floor(bounds.left-margin),0.f,float(doc.width))),
            LONG(std::clamp(std::floor(bounds.top-margin),0.f,float(doc.height))),
            LONG(std::clamp(std::ceil(bounds.right+margin),0.f,float(doc.width))),
            LONG(std::clamp(std::ceil(bounds.bottom+margin),0.f,float(doc.height)))};
    }
    if(!IntersectRect(&draw,&draw,&clip)||stop.stop_requested()) return false;
    const int width=draw.right-draw.left,height=draw.bottom-draw.top;
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)),"Open image renderer");
    ComPtr<IWICBitmap> area;
    check(wic->CreateBitmap(UINT(width),UINT(height),GUID_WICPixelFormat32bppPBGRA,WICBitmapCacheOnLoad,&area),
        "Allocate drawing mask");
    ComPtr<ID2D1Factory> factory;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()),"Create shape renderer");
    ComPtr<ID2D1RenderTarget> target;
    const auto properties=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    check(factory->CreateWicBitmapRenderTarget(area.Get(),properties,&target),"Create drawing surface");
    ComPtr<ID2D1SolidColorBrush> brush;
    check(target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),&brush),"Create drawing brush");
    const auto offset=D2D1::Matrix3x2F::Translation(-float(draw.left),-float(draw.top));
    auto& layer=doc.current();
    std::shared_ptr<Image> output;
    RECT content{};
    const bool masked=selection&&!selection->mask.empty();
    const auto render=[&](const Ink& pass) {
        if(!decorated&&!(pass.color>>24)) return true;
        if(stop.stop_requested()) return false;
        target->BeginDraw();
        target->Clear(D2D1::ColorF(0,0,0,0));
        if(text.layout) {
            target->SetTransform(matrix*offset);
            if(decorated) brush->SetColor(D2D1::ColorF(pass.color&0xffffffu,float(pass.color>>24)/255));
            text.draw(*target.Get(),*brush.Get(),pass,!decorated);
        } else {
            target->SetTransform(offset);
            const auto transform=ink.matrix==identityAffine?nullptr:&matrix;
            if(decorated) paint_vector_shape(*target.Get(),*brush.Get(),pass,transform);
            else draw_shape(*target.Get(),*brush.Get(),pass,transform);
        }
        check(target->EndDraw(),"Draw pixels");
        ComPtr<IWICBitmapLock> lock;
        const WICRect all{0,0,width,height};
        check(area->Lock(&all,WICBitmapLockRead,&lock),"Read drawing pixels");
        UINT stride{},dataSize{};
        BYTE* data{};
        check(lock->GetStride(&stride),"Read drawing stride");
        check(lock->GetDataPointer(&dataSize,&data),"Read drawing mask");
        if(!output) output=copy_layer(doc);
        for(int y=0;y<height;++y) {
            if(stop.stop_requested()) return false;
            const auto dest=output->row(y+draw.top)+draw.left;
            const auto mask=reinterpret_cast<const Pixel*>(data+size_t(y)*stride);
            const auto selected=masked?selection->mask_row(draw.left,draw.top+y):nullptr;
            int first=width,last=0;
            for(int x=0;x<width;++x) {
                const auto a=mask[x]>>24;
                const auto alpha=decorated?a:(a*(pass.color>>24)+127)/255;
                if(!alpha||(selected&&!selected[x])) continue;
                Pixel rgb=pass.color;
                if(decorated) for(unsigned bit=0;bit<24;bit+=8)
                    rgb=(rgb&~(255u<<bit))|(std::min(255u,(((mask[x]>>bit)&255)*255+a/2)/a)<<bit);
                dest[x]=blend(rgb,alpha,dest[x]);
                first=std::min(first,x);last=x+1;
            }
            if(first<last) {
                const RECT row{draw.left+first,draw.top+y,draw.left+last,draw.top+y+1};
                UnionRect(&content,&content,&row);
            }
        }
        return true;
    };
    // Keep the integer blend order while sharing the surface and layer copy.
    if(!render(ink)||(!decorated&&ink.outline&&!render(shape_outline(ink)))) return false;
    if(IsRectEmpty(&content)) return false;
    UnionRect(&layer.content,&layer.content,&content);
    layer.image=std::move(output);
    return true;
}
}
