#include "raster.hpp"
#include "selection.hpp"
#include "Fw3Ui.hpp"
#include <emmintrin.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace edit {
namespace {
constexpr int tileSide = 64;
Pixel encode_gain(double linear,double gain) {
    const double corrected=std::min(1.0,linear*gain);
    const double srgb=corrected<=.0031308?12.92*corrected:1.055*std::pow(corrected,1.0/2.4)-.055;
    return Pixel(std::lround(srgb*255));
}

double decode_srgb(int channel) {
    const double encoded=channel/255.0;
    return encoded<=.04045?encoded/12.92:std::pow((encoded+.055)/1.055,2.4);
}

Pixel lookup_rgb(Pixel p,const Pixel* red,const Pixel* green,const Pixel* blue) {
    return (p&0xff000000u)|(red[(p>>16)&255]<<16)|(green[(p>>8)&255]<<8)|blue[p&255];
}

struct ToneMix {unsigned scale,bias;};
constexpr unsigned toneOne=1u<<16;

ToneMix tone_mix(int luminance,int shadows,int highlights) {
    // Smoothly fade each adjustment to zero at mid-gray. The cap keeps
    // the neutral-gray ramp ordered even at the strongest settings.
    const double distance=std::abs(2*luminance-255)/255.0;
    const auto strength=luminance<128?shadows:highlights;
    const int amount=int(std::lround(strength*(toneOne*.30/100)*distance*distance*(3-2*distance)));
    return {toneOne-unsigned(std::abs(amount)),255u*unsigned(std::max(0,amount))+toneOne/2};
}

std::wstring format_tenths(int value) {
    const int magnitude=std::abs(value);
    return (value<0?L"-":L"")+std::to_wstring(magnitude/10)+L"."+std::to_wstring(magnitude%10);
}
constexpr std::wstring_view anchors[]{L"top-left",L"top",L"top-right",L"left",L"center",L"right",
    L"bottom-left",L"bottom",L"bottom-right"};
int number(std::wstring_view text, int minimum, int maximum) {
    if (text.empty() || (text.front() != L'-' && text.front() < L'0'))
        throw std::invalid_argument("Expected an integer");
    size_t used{};
    const int result = std::stoi(std::wstring(text), &used);
    if (used != text.size() || result < minimum || result > maximum)
        throw std::invalid_argument("Integer out of range");
    return result;
}

std::vector<std::wstring_view> split(std::wstring_view text, wchar_t separator) {
    std::vector<std::wstring_view> parts;
    for (;;) {
        const auto end = text.find(separator);
        parts.push_back(text.substr(0, end));
        if (end == text.npos) return parts;
        text.remove_prefix(end + 1);
    }
}

}

std::shared_ptr<Image> transpose_pixels(const Image& image,bool flipX,bool flipY) {
    auto result=allocate(image.height,image.width);
    const int stride=flipY?-image.height:image.height;
    for(int top=0;top<image.height;top+=tileSide) {
        const int bottom=std::min(top+tileSide,image.height);
        for(int left=0;left<image.width;left+=tileSide) {
            const int right=std::min(left+tileSide,image.width);
            const int blockRight=right-(right-left)%4;
            int y=top;
            for(;y+4<=bottom;y+=4) {
                const auto first=flipX?y+3:y;
                const int step=flipX?-1:1;
                const int outputX=flipX?image.height-y-4:y;
                for(int x=left;x<blockRight;x+=4) {
                    // Transpose four BGRA rows without interpreting their channels.
                    const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(image.row(first)+x));
                    const auto b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(image.row(first+step)+x));
                    const auto c=_mm_loadu_si128(reinterpret_cast<const __m128i*>(image.row(first+2*step)+x));
                    const auto d=_mm_loadu_si128(reinterpret_cast<const __m128i*>(image.row(first+3*step)+x));
                    const auto abLo=_mm_unpacklo_epi32(a,b),abHi=_mm_unpackhi_epi32(a,b);
                    const auto cdLo=_mm_unpacklo_epi32(c,d),cdHi=_mm_unpackhi_epi32(c,d);
                    auto* target=result->row(flipY?image.width-1-x:x)+outputX;
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(target),_mm_unpacklo_epi64(abLo,cdLo));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(target+stride),_mm_unpackhi_epi64(abLo,cdLo));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(target+2*stride),_mm_unpacklo_epi64(abHi,cdHi));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(target+3*stride),_mm_unpackhi_epi64(abHi,cdHi));
                }
                for(int x=blockRight;x<right;++x) {
                    auto* target=result->row(flipY?image.width-1-x:x)+outputX;
                    for(int i=0;i<4;++i) target[i]=image.row(first+i*step)[x];
                }
            }
            for(;y<bottom;++y) {
                const int outputX=flipX?image.height-1-y:y;
                for(int x=left;x<right;++x)
                    result->row(flipY?image.width-1-x:x)[outputX]=image.row(y)[x];
            }
        }
    }
    return result;
}

bool size_valid(int width, int height) {
    return width > 0 && height > 0 && width <= maxSide && height <= maxSide &&
           size_t(width) * height <= maxPixels;
}

std::shared_ptr<Image> allocate(int width, int height) {
    if (!size_valid(width, height)) throw std::invalid_argument("Image exceeds the size limit");
    auto image = std::make_shared<Image>();
    image->width = width;
    image->height = height;
    image->pixels.reset(static_cast<Pixel*>(VirtualAlloc(nullptr,image->count()*sizeof(Pixel),
                                                       MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)));
    if (!image->pixels) throw std::bad_alloc();
    return image;
}

std::shared_ptr<Image> create(int width, int height, Pixel color) {
    auto image = allocate(width, height);
    if (color) std::fill_n(image->pixels.get(), image->count(), color);
    return image;
}

static RECT copy_translated_pixels(const Image& image,Image& output,RECT region,POINT delta) {
    const auto bounds=output.bounds();
    OffsetRect(&region,delta.x,delta.y);
    if(!IntersectRect(&region,&region,&bounds)) return {};
    static constexpr std::array<Pixel,1024> zero{};
    const int width=region.right-region.left;
    for(int y=region.top;y<region.bottom;++y) {
        const auto src=image.row(y-delta.y)+(region.left-delta.x);
        const auto dst=output.row(y)+region.left;
        if(src[0]&&src[width/2]&&src[width-1]) {
            std::copy_n(src,width,dst);
            continue;
        }
        for(int x=0;x<width;x+=int(zero.size())) {
            const auto bytes=sizeof(Pixel)*std::min(width-x,int(zero.size()));
            // A fresh allocation already contains zeros. Compare raw words to
            // preserve stored RGB in source pixels with zero alpha.
            if(std::memcmp(src+x,zero.data(),bytes)!=0) std::memcpy(dst+x,src+x,bytes);
        }
    }
    return region;
}

std::pair<std::shared_ptr<Image>,RECT> translate_pixels(const Image& image,RECT region,POINT delta) {
    auto output=allocate(image.width,image.height);
    region=copy_translated_pixels(image,*output,region,delta);
    return {std::move(output),region};
}

void mask_gray_row(const Pixel* source,Pixel* output,int count) {
    std::transform(source,source+count,output,[](Pixel p){return 0xff000000u|(p>>24)*0x010101u;});
}

Pixel parse_color(std::wstring_view text) {
    if (!text.empty() && text.front() == L'#') text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8) throw std::invalid_argument("Use RRGGBB or AARRGGBB");
    Pixel result = 0;
    for (auto digit : text) {
        unsigned value;
        if (digit >= L'0' && digit <= L'9') value = digit - L'0';
        else if (digit >= L'a' && digit <= L'f') value = digit - L'a' + 10;
        else if (digit >= L'A' && digit <= L'F') value = digit - L'A' + 10;
        else throw std::invalid_argument("Invalid hex color");
        result = (result << 4) | value;
    }
    return text.size() == 6 ? result | 0xff000000u : result;
}

std::wstring color_text(Pixel color) {
    wchar_t text[10]{};
    swprintf_s(text, L"%08X", color);
    return text;
}

POINT StrokeStabilizer::advance(POINT point,int strength) {
    if(point.x!=endpoint.x||point.y!=endpoint.y) {
        const double step=1.-.008*strength;
        x+=(point.x-x)*step;
        y+=(point.y-y)*step;
        endpoint=point;
    }
    return {LONG(std::lround(x)),LONG(std::lround(y))};
}

bool taper_end(Operation& op,int percent) {
    if(op.kind!=Kind::stroke||!percent||op.points.size()<2||op.brush<2) return false;
    const auto distance=[](POINT a,POINT b){return std::hypot(a.x-b.x,a.y-b.y);};
    double total=0;
    for(size_t i=1;i<op.points.size();++i) total+=distance(op.points[i-1],op.points[i]);
    if(total<2) return false;
    const double length=std::min(total*.74,std::max(3.,op.brush*(.78+.047*percent)));
    const double step=std::max({1.,length/18, length/std::max(2.,std::sqrt(double(op.brush)))});
    std::vector<POINT> points;
    std::vector<uint16_t> widths;
    points.reserve(op.points.size()+20); widths.reserve(op.points.size()+20);
    double left=total;
    const auto size=[&](size_t i){return op.diameters.empty()?op.brush:int(op.diameters[i]);};
    points.push_back(op.points.front());
    widths.push_back(uint16_t(size(0)));
    for(size_t i=1;i<op.points.size();++i) {
        const auto a=op.points[i-1],b=op.points[i];
        const double span=distance(a,b),end=std::max(0.,left-span);
        const int count=end>=length||!span?0:int(std::ceil((std::min(left,length)-end)/step));
        for(int j=count;j>=0;--j) {
            const double d=j?std::lerp(end,std::min(left,length),double(j)/count):end;
            const double t=span?std::clamp((left-d)/span,0.,1.):1.;
            const POINT p=j?POINT{LONG(std::lround(std::lerp(a.x,b.x,t))),LONG(std::lround(std::lerp(a.y,b.y,t)))}:b;
            const double f=std::min(1.,d/length);
            int w=int(std::lround(std::lerp(size(i-1),size(i),t)*f*(1.45-.45*f)));
            if(d<length) w=std::min(w,int(widths.back()));
            if(p.x!=points.back().x||p.y!=points.back().y) {
                points.push_back(p);widths.push_back(uint16_t(std::max(1,w)));
            }
        }
        left=end;
    }
    widths.back()=1;
    op.points.swap(points);op.diameters.swap(widths);op.smoothStroke=true;
    return true;
}

Operation parse_operation(std::wstring_view text) {
    if(text.starts_with(L"taper:")) {
        text.remove_prefix(6);
        const auto end=text.find(L':');
        if(end==text.npos||!text.substr(end+1).starts_with(L"stroke:"))
            throw std::invalid_argument("Use taper:PERCENT:stroke:...");
        auto op=parse_operation(text.substr(end+1));
        taper_end(op,number(text.substr(0,end),0,100));
        return op;
    }
    if(text.starts_with(L"stabilize:")) {
        text.remove_prefix(10);
        const auto end=text.find(L':');
        if(end==text.npos||!text.substr(end+1).starts_with(L"stroke:"))
            throw std::invalid_argument("Use stabilize:STRENGTH:stroke:...");
        const int strength=number(text.substr(0,end),0,100);
        auto op=parse_operation(text.substr(end+1));
        if(strength) {
            StrokeStabilizer filter(op.points.front());
            for(auto& p:op.points) p=filter.advance(p,strength);
            if(op.points.back().x!=filter.endpoint.x||op.points.back().y!=filter.endpoint.y) {
                op.points.push_back(filter.endpoint);
                if(!op.diameters.empty()) op.diameters.push_back(op.diameters.back());
            }
        }
        return op;
    }
    const auto parts = split(text, L':');
    Operation op;
    if (parts.size() == 1) {
        if (text == L"rotate90") op.kind = Kind::rotate;
        else if(text==L"rotate90-ccw") op.kind=Kind::rotateCounterclockwise;
        else if(text==L"rotate180") op.kind=Kind::rotate180;
        else if (text == L"flip-x") op.kind = Kind::flipX;
        else if (text == L"flip-y") op.kind = Kind::flipY;
        else if (text == L"grayscale") op.kind = Kind::gray;
        else if (text == L"invert") op.kind = Kind::invert;
        else if (text == L"invert-alpha") op.kind = Kind::invertAlpha;
        else if (text == L"auto-level") op.kind = Kind::autoLevel;
        else if (text == L"trim") op.kind = Kind::trim;
        else throw std::invalid_argument("Unknown operation");
        return op;
    }
    if ((parts.size()==2||parts.size()==3) && (parts[0]==L"resize"||parts[0]==L"canvas")) {
        const auto size = split(parts[1], L'x');
        if (size.size()!=2) throw std::invalid_argument("Expected WIDTHxHEIGHT");
        op.kind=parts[0]==L"canvas"?Kind::canvasSize:Kind::resize;
        op.width = number(size[0], 1, maxSide);
        op.height = number(size[1], 1, maxSide);
        if(parts.size()==3) {
            if(op.kind==Kind::canvasSize) {
                const auto anchor=std::find(std::begin(anchors),std::end(anchors),parts[2]);
                if(anchor==std::end(anchors)) throw std::invalid_argument("Unknown canvas anchor");
                op.anchor=Anchor(anchor-std::begin(anchors));
            } else {
                if(parts[2]!=L"quality"&&parts[2]!=L"nearest") throw std::invalid_argument("Expected quality or nearest");
                op.quality=parts[2]==L"quality";
            }
        }
        return op;
    }
    if(parts[0]==L"rotate"&&parts.size()>=2&&parts.size()<=4) {
        op.kind=Kind::rotateAngle;
        if(!fw3::ui::parse_decimal_tenths(parts[1],op.angleTenths)||op.angleTenths < -1800||op.angleTenths > 1800)
            throw std::invalid_argument("Rotation angle must be between -180 and 180 degrees with at most one decimal");
        if(parts.size()>=3) {
            if(parts[2]!=L"clip"&&parts[2]!=L"expand") throw std::invalid_argument("Expected clip or expand");
            op.expandRotation=parts[2]==L"expand";
        }
        op.quality=true;
        if(parts.size()==4) {
            if(parts[3]!=L"quality"&&parts[3]!=L"nearest") throw std::invalid_argument("Expected quality or nearest");
            op.quality=parts[3]==L"quality";
        }
        return op;
    }
    if(parts.size()==2 && parts[0]==L"adjust") {
        const auto fields=split(parts[1],L',');
        if(fields.size()!=6) throw std::invalid_argument("Use adjust:BRIGHTNESS,CONTRAST,HUE,SATURATION,BLACK,WHITE");
        op.kind=Kind::adjust;
        op.brightness=number(fields[0],-100,100);op.contrast=number(fields[1],-100,100);
        op.hue=number(fields[2],-180,180);op.saturation=number(fields[3],-100,100);
        op.black=number(fields[4],0,254);op.white=number(fields[5],op.black+1,255);
        return op;
    }
    if(parts.size()==3&&(parts[0]==L"levels"||parts[0]==L"curves")) {
        const auto channel=std::find(std::begin(toneChannels),std::end(toneChannels),parts[1]);
        if(channel==std::end(toneChannels)) throw std::invalid_argument("Expected rgb, red, green or blue");
        op.toneChannel=ToneChannel(channel-std::begin(toneChannels));
        if(parts[0]==L"levels") {
            op.kind=Kind::levels;
            const auto values=split(parts[2],L',');
            if(values.size()!=3) throw std::invalid_argument("Use levels:CHANNEL:BLACK,GAMMA,WHITE");
            op.black=number(values[0],0,254);op.gamma=number(values[1],10,500);
            op.white=number(values[2],op.black+1,255);
        } else {
            op.kind=Kind::curves;
            const auto points=split(parts[2],L';');
            if(points.size()<2||points.size()>16) throw std::invalid_argument("A curve needs 2 to 16 points");
            for(const auto point:points) {
                const auto values=split(point,L',');
                if(values.size()!=2) throw std::invalid_argument("Expected X,Y curve point");
                op.curve.push_back({number(values[0],op.curve.empty()?0:int(op.curve.back().x)+1,255),
                    number(values[1],0,255)});
            }
            if(op.curve.front().x!=0||op.curve.back().x!=255)
                throw std::invalid_argument("Curve input must start at 0 and end at 255");
        }
        return op;
    }
    if(parts.size()==2&&parts[0]==L"posterize") {
        op.kind=Kind::posterize;
        op.levels=number(parts[1],2,256);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"sepia") {
        op.kind=Kind::sepia;
        op.strength=number(parts[1],0,100);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"color-to-alpha") {
        const auto fields=split(parts[1],L',');
        if(fields.size()>2) throw std::invalid_argument("Use color-to-alpha:RRGGBB[,STRENGTH]");
        op.kind=Kind::colorToAlpha;
        op.color=parse_color(fields[0])|0xff000000u;
        if(fields.size()==2) op.strength=number(fields[1],0,100);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"white-balance") {
        const auto fields=split(parts[1],L',');
        if(fields.size()!=2) throw std::invalid_argument("Use white-balance:TEMPERATURE,TINT");
        op.kind=Kind::whiteBalance;
        op.temperature=number(fields[0],-100,100);
        op.tint=number(fields[1],-100,100);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"shadows-highlights") {
        const auto fields=split(parts[1],L',');
        if(fields.size()!=2) throw std::invalid_argument("Use shadows-highlights:SHADOWS,HIGHLIGHTS");
        op.kind=Kind::shadowsHighlights;
        op.shadows=number(fields[0],-100,100);
        op.highlights=number(fields[1],-100,100);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"vignette") {
        const auto fields=split(parts[1],L',');
        if(fields.size()!=4) throw std::invalid_argument("Use vignette:CENTER_X,CENTER_Y,RADIUS,STRENGTH");
        op.kind=Kind::vignette;
        op.centerX=number(fields[0],0,100);
        op.centerY=number(fields[1],0,100);
        op.radius=number(fields[2],0,vignetteRadiusLimit);
        op.strength=number(fields[3],0,100);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"exposure") {
        op.kind=Kind::exposure;
        if(!fw3::ui::parse_decimal_tenths(parts[1],op.exposureTenths)||
           op.exposureTenths < -exposureLimitTenths||op.exposureTenths > exposureLimitTenths)
            throw std::invalid_argument("Use exposure:EV from -4.0 to 4.0 with at most one decimal place");
        return op;
    }
    if(parts.size()==2&&parts[0]==L"pixelate") {
        op.kind=Kind::pixelate;
        op.blockSize=number(parts[1],2,pixelateBlockLimit);
        return op;
    }
    if(parts.size()==2&&parts[0]==L"threshold") {
        const auto fields=split(parts[1],L',');
        if(fields.size()>2) throw std::invalid_argument("Use threshold:MIN[,MAX]");
        op.kind=Kind::threshold;
        op.thresholdMin=number(fields[0],0,255);
        if(fields.size()==2) op.thresholdMax=number(fields[1],op.thresholdMin,255);
        return op;
    }
    if(parts.size()==2&&(parts[0]==L"blur"||parts[0]==L"sharpen")) {
        const auto fields=split(parts[1],L',');
        const bool blur=parts[0]==L"blur";
        if(fields.size()!=(blur?1u:2u)) throw std::invalid_argument("Use blur:RADIUS or sharpen:RADIUS,STRENGTH");
        op.kind=blur?Kind::blur:Kind::sharpen;
        op.radius=number(fields[0],1,filterRadiusLimit);
        if(!blur) op.strength=number(fields[1],1,200);
        return op;
    }
    if (parts.size() == 2 && parts[0] == L"crop") {
        const auto rect = split(parts[1], L',');
        if (rect.size() != 4) throw std::invalid_argument("Use crop:X,Y,WIDTH,HEIGHT");
        op.kind = Kind::crop;
        const int x = number(rect[0], 0, maxSide - 1), y = number(rect[1], 0, maxSide - 1);
        op.area = {x, y, x + number(rect[2], 1, maxSide), y + number(rect[3], 1, maxSide)};
        return op;
    }
    const bool erase = parts[0] == L"erase";
    const bool pencil = parts[0] == L"pencil";
    const bool cloneMerged=parts[0]==L"clone-merged";
    const bool clone=cloneMerged||parts[0]==L"clone";
    if (((erase||pencil) && parts.size() == 3) || ((clone||parts[0] == L"stroke") && parts.size() == 4)) {
        op.kind = erase?Kind::erase:pencil?Kind::pencil:clone?Kind::clone:Kind::stroke;
        auto width=parts[1];
        if(!pencil) {
            const auto brush=split(width,L',');
            if(brush.size()>6||(brush.size()>4&&op.kind!=Kind::stroke)) throw std::invalid_argument("Invalid brush settings");
            width=brush[0];
            if(brush.size()>1) op.strength=number(brush[1],0,100);
            if(brush.size()>2) op.hardness=number(brush[2],0,100);
            if(brush.size()>=4) {
                if(op.kind==Kind::stroke&&brush[3]==L"flat") op.tip=Operation::Tip::flat;
                else if(op.kind==Kind::stroke&&brush[3]==L"ink") op.tip=Operation::Tip::ink;
                else if(brush[3]!=L"smooth"&&brush[3]!=L"pixel") throw std::invalid_argument("Use smooth, pixel, flat or ink");
                op.smoothStroke=op.tip!=Operation::Tip::round||brush[3]==L"smooth";
                if(brush.size()>4&&!op.smoothStroke) throw std::invalid_argument("Mixing and grain require smooth");
                if(brush.size()>4) op.pickup=number(brush[4],0,100);
                if(brush.size()>5) op.grain=number(brush[5],0,100);
            }
        }
        op.brush = pencil ? 1 : number(width, 1, maxBrushSize);
        if(clone) {
            op.cloneMerged=cloneMerged;
            const auto source=split(parts[2],L',');
            if(source.size()!=2) throw std::invalid_argument("Expected clone source X,Y");
            op.cloneSource={number(source[0],0,maxSide-1),number(source[1],0,maxSide-1)};
        } else if(!erase) op.color=parse_color(parts[pencil?1:2]);
        for (auto point : split(parts.back(), L';')) {
            const auto xy = split(point, L',');
            if(xy.size()==3&&op.kind==Kind::stroke&&op.smoothStroke&&op.diameters.size()==op.points.size())
                op.diameters.push_back(uint16_t(number(xy[2],1,op.brush)));
            else if(xy.size()!=2||!op.diameters.empty())
                throw std::invalid_argument("Expected consistent X,Y or smooth X,Y,DIAMETER brush points");
            op.points.push_back({number(xy[0], -maxSide, maxSide * 2), number(xy[1], -maxSide, maxSide * 2)});
        }
        return op;
    }
    throw std::invalid_argument("Invalid operation syntax");
}

std::wstring describe(const Operation& op) {
    const auto n = [](int value) { return std::to_wstring(value); };
    switch (op.kind) {
    case Kind::rotate: return L"rotate90";
    case Kind::rotateCounterclockwise: return L"rotate90-ccw";
    case Kind::rotate180: return L"rotate180";
    case Kind::rotateAngle: {
        return L"rotate:"+format_tenths(op.angleTenths)+
            (op.expandRotation?L":expand":L":clip")+(op.quality?L":quality":L":nearest");
    }
    case Kind::flipX: return L"flip-x";
    case Kind::flipY: return L"flip-y";
    case Kind::gray: return L"grayscale";
    case Kind::invert: return L"invert";
    case Kind::invertAlpha: return L"invert-alpha";
    case Kind::trim: return L"trim";
    case Kind::crop: return L"crop:" + n(op.area.left) + L"," + n(op.area.top) + L"," +
                            n(op.area.right - op.area.left) + L"," + n(op.area.bottom - op.area.top);
    case Kind::resize: return L"resize:" + n(op.width) + L"x" + n(op.height)+(op.quality?L":quality":L"");
    case Kind::canvasSize: return L"canvas:"+n(op.width)+L"x"+n(op.height)+L":"+std::wstring(anchors[unsigned(op.anchor)]);
    case Kind::adjust: return L"adjust:"+n(op.brightness)+L","+n(op.contrast)+L","+n(op.hue)+L","+
        n(op.saturation)+L","+n(op.black)+L","+n(op.white);
    case Kind::blur: return L"blur:"+n(op.radius);
    case Kind::sharpen: return L"sharpen:"+n(op.radius)+L","+n(op.strength);
    case Kind::posterize:return L"posterize:"+n(op.levels);
    case Kind::sepia:return L"sepia:"+n(op.strength);
    case Kind::colorToAlpha:return L"color-to-alpha:"+color_text(op.color).substr(2)+L","+n(op.strength);
    case Kind::whiteBalance:return L"white-balance:"+n(op.temperature)+L","+n(op.tint);
    case Kind::exposure:return L"exposure:"+format_tenths(op.exposureTenths);
    case Kind::autoLevel:return L"auto-level";
    case Kind::levels:return L"levels:"+std::wstring(toneChannels[unsigned(op.toneChannel)])+L":"+
        n(op.black)+L","+n(op.gamma)+L","+n(op.white);
    case Kind::curves: {
        auto result=L"curves:"+std::wstring(toneChannels[unsigned(op.toneChannel)])+L":";
        for(const auto p:op.curve) result+=n(p.x)+L","+n(p.y)+L";";
        result.pop_back();
        return result;
    }
    case Kind::shadowsHighlights:return L"shadows-highlights:"+n(op.shadows)+L","+n(op.highlights);
    case Kind::vignette:return L"vignette:"+n(op.centerX)+L","+n(op.centerY)+L","+n(op.radius)+L","+n(op.strength);
    case Kind::threshold:return L"threshold:"+n(op.thresholdMin)+L","+n(op.thresholdMax);
    case Kind::pixelate:return L"pixelate:"+n(op.blockSize);
    case Kind::stroke:
    case Kind::pencil:
    case Kind::clone:
    case Kind::erase: {
        std::wstring result=op.kind==Kind::pencil?L"pencil:":
            (op.kind==Kind::erase?L"erase:":op.kind==Kind::clone?(op.cloneMerged?L"clone-merged:":L"clone:"):L"stroke:")+
                n(op.brush);
        if(op.kind!=Kind::pencil&&(op.strength!=100||op.hardness!=100||op.smoothStroke)) result+=L","+n(op.strength);
        if(op.kind!=Kind::pencil&&(op.hardness!=100||op.smoothStroke)) result+=L","+n(op.hardness);
        if(op.kind!=Kind::pencil&&op.smoothStroke) result+=op.tip==Operation::Tip::flat?L",flat":op.tip==Operation::Tip::ink?L",ink":L",smooth";
        if(op.pickup||op.grain) result+=L","+n(op.pickup)+L","+n(op.grain);
        result+=L":";
        if(op.kind==Kind::clone) result+=n(op.cloneSource.x)+L","+n(op.cloneSource.y)+L":";
        else if(op.kind!=Kind::erase) result += color_text(op.color) + L":";
        for(size_t i=0;i<op.points.size();++i) {
            result+=n(op.points[i].x)+L","+n(op.points[i].y);
            if(!op.diameters.empty()) result+=L","+n(op.diameters.at(i));
            result+=L";";
        }
        if (!op.points.empty()) result.pop_back();
        return result;
    }
    }
    return {};
}

namespace {
struct WeightedPixel {
    double alpha{},weight{},channels[3]{};
    void add(Pixel pixel,double amount) {
        const auto a=(pixel>>24)*amount;
        alpha+=a;weight+=amount;
        for(unsigned i=0;i<3;++i) channels[i]+=((pixel>>(i*8))&255)*a;
    }
    Pixel value() const {
        if(alpha<=0 || weight<=0) return 0;
        Pixel result=Pixel(std::clamp(std::lround(alpha/weight),0L,255L))<<24;
        if(!result) return 0;
        for(unsigned i=0;i<3;++i) result|=Pixel(std::clamp(std::lround(channels[i]/alpha),0L,255L))<<(i*8);
        return result;
    }
};

struct SampleSpan {
    double begin,end;
    int first,last;

    SampleSpan(int at,double scale,int limit) {
        // A one-pixel footprint gives bilinear weights. Wider footprints average source pixels.
        begin=scale>1?at*scale:std::clamp((at+.5)*scale-.5,0.,double(limit-1));
        end=std::min(double(limit),scale>1?(at+1)*scale:begin+1);
        first=int(begin);
        last=int(std::ceil(end));
    }

    double weight(int at) const {
        return std::min(end,at+1.)-std::max(begin,double(at));
    }
};
}

namespace {
Pixel bilinear(const Image& image,double x,double y,const Selection* selection,const RECT* limits) {
    const int left=int(std::floor(x)),top=int(std::floor(y));
    const double dx=x-left,dy=y-top;
    if(limits&&left>=limits->left&&left+1<limits->right&&top>=limits->top&&top+1<limits->bottom) {
        const auto upper=image.row(top)+left,lower=image.row(top+1)+left;
        const Pixel a=upper[0],b=upper[1],c=lower[0],d=lower[1];
        if(a==b&&a==c&&a==d) return a>>24?a:0;
        if((a&b&c&d)>=0xff000000u) {
            Pixel opaque=0xff000000u;
            for(int shift=0;shift<24;shift+=8) {
                const auto channel=[&](Pixel p){return double((p>>shift)&255);};
                const double upperChannel=std::lerp(channel(a),channel(b),dx);
                const double lowerChannel=std::lerp(channel(c),channel(d),dx);
                opaque|=Pixel(std::lerp(upperChannel,lowerChannel,dy)+.5)<<shift;
            }
            return opaque;
        }
    }
    WeightedPixel result;
    for(int j=0;j<2;++j) for(int i=0;i<2;++i) {
        const int sx=left+i,sy=top+j;
        const auto w=(i?dx:1-dx)*(j?dy:1-dy);
        if(limits) result.add(sx>=limits->left&&sx<limits->right&&sy>=limits->top&&sy<limits->bottom?image.row(sy)[sx]:0,w);
        else if(selection && !selection->contains(sx,sy)) result.add(0,w);
        else result.add(image.row(std::clamp(sy,0,image.height-1))[std::clamp(sx,0,image.width-1)],w);
    }
    return result.value();
}
}

Pixel interpolate(const Image& image,double x,double y,const Selection* selection) {
    return bilinear(image,x,y,selection,nullptr);
}

std::shared_ptr<Image> rotate_pixels(const Image& source,RECT& content,RECT canvas,const Affine& matrix,
                                     bool quality,std::stop_token stop) {
    if(stop.stop_requested()) return {};
    auto out=allocate(canvas.right,canvas.bottom);
    if(IsRectEmpty(&content)) return out;
    RECT footprint=content;
    if(quality) InflateRect(&footprint,1,1);
    const SelectionMapping mapping(canvas,footprint,matrix);
    const auto& area=mapping.bounds;
    double firstX{},firstY{},stepX{},stepY{};
    mapping.source_position(0,0,firstX,firstY);
    mapping.source_position(1,0,stepX,stepY);
    stepX-=firstX;
    stepY-=firstY;
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        double baseX{},baseY{};
        mapping.source_position(area.left,y,baseX,baseY);
        auto row=out->row(y)+area.left;
        for(int x=0;x<area.right-area.left;++x) {
            const double sx=baseX+x*stepX,sy=baseY+x*stepY;
            if(quality) row[x]=bilinear(source,sx-.5,sy-.5,nullptr,&content);
            else if(sx>=content.left&&sx<content.right&&sy>=content.top&&sy<content.bottom)
                row[x]=source.row(int(sy))[int(sx)];
        }
    }
    content=area;
    return out;
}

POINT canvas_offset(const Operation& op,int width,int height) {
    const int anchor=int(op.anchor);
    return {(op.width-width)*(anchor%3)/2,(op.height-height)*(anchor/3)/2};
}

std::shared_ptr<Image> transform(const std::shared_ptr<Image>& source,const Operation& op,const Selection* selection,
                                 std::stop_token stop) {
    const auto& input = *source;
    const int width = input.width, height = input.height;
    if(unchanged_size(op,width,height)) return source;
    const auto region=op.area;
    if(op.kind==Kind::crop) {
        if (region.left < 0 || region.top < 0 || region.right > width ||
            region.bottom > height || IsRectEmpty(&region))
            throw std::invalid_argument("Crop rectangle is outside the image");
        auto out = allocate(region.right - region.left, region.bottom - region.top);
        for (int y = 0; y < out->height; ++y)
            std::memcpy(out->row(y), input.row(y + region.top) + region.left, out->stride());
        return out;
    }
    if(op.kind==Kind::canvasSize) {
        auto out=allocate(op.width,op.height);
        copy_translated_pixels(input,*out,input.bounds(),canvas_offset(op,width,height));
        return out;
    }
    if (op.kind == Kind::resize) {
        auto out = allocate(op.width, op.height);
        if(op.quality) {
            const double sx=double(width)/op.width,sy=double(height)/op.height;
            std::vector<SampleSpan> columns;
            columns.reserve(op.width);
            for(int x=0;x<op.width;++x) columns.emplace_back(x,sx,width);
            for(int y=0;y<op.height;++y) {
                const SampleSpan rows(y,sy,height);
                auto dest=out->row(y);
                for(int x=0;x<op.width;++x) {
                    const auto& cols=columns[x];
                    WeightedPixel pixel;
                    for(int iy=rows.first;iy<rows.last;++iy) {
                        const auto wy=rows.weight(iy);
                        const auto src=input.row(iy);
                        for(int ix=cols.first;ix<cols.last;++ix) pixel.add(src[ix],cols.weight(ix)*wy);
                    }
                    dest[x]=pixel.value();
                }
            }
            return out;
        }
        // Nearest neighbor: precompute the horizontal sampling map once.
        std::vector<int> columns(op.width);
        for (int x = 0; x < op.width; ++x) columns[x] = int((2LL*x + 1) * width / (2LL*op.width));
        for (int y = 0; y < op.height; ++y) {
            const auto row = input.row(int((2LL*y + 1) * height / (2LL*op.height)));
            auto dst = out->row(y);
            for (int x = 0; x < op.width; ++x) dst[x] = row[columns[x]];
        }
        return out;
    }
    if(op.kind==Kind::rotate||op.kind==Kind::rotateCounterclockwise)
        return transpose_pixels(input,op.kind==Kind::rotate,op.kind==Kind::rotateCounterclockwise);
    if(op.kind==Kind::flipX||op.kind==Kind::flipY||op.kind==Kind::rotate180)
        return mirror_pixels(input,input.bounds(),
            op.kind==Kind::rotate180?Mirror::both:op.kind==Kind::flipX?Mirror::horizontal:Mirror::vertical);
    const bool reuse=!stop.stop_possible()&&source.use_count()==1;
    auto out=reuse?source:allocate(width,height);
    const auto color_rows=[&](auto row_effect) {
        auto r=input.bounds();
        if(selection) IntersectRect(&r,&r,&selection->bounds);
        const bool masked=selection&&!selection->mask.empty();
        for(int y=reuse?r.top:0;y<(reuse?r.bottom:height);++y) {
            if(stop.stop_requested()) return;
            const auto src=input.row(y);
            const auto dest=out->row(y);
            if(y<r.top||y>=r.bottom) {
                std::copy_n(src,width,dest);
                continue;
            }
            if(!reuse) {
                std::copy_n(src,r.left,dest);
                std::copy(src+r.right,src+width,dest+r.right);
            }
            row_effect(src,dest,r.left,r.right,y,masked?selection->mask_row(r.left,y):nullptr);
        }
    };
    const auto colors=[&](auto apply) {
        if(!selection&&!stop.stop_possible()) {
            std::transform(input.row(0),input.row(height),out->row(0),apply);
            return;
        }
        color_rows([&](const Pixel* src,Pixel* dest,int left,int right,int,const uint8_t* mask) {
            if(!mask) std::transform(src+left,src+right,dest+left,apply);
            else for(int x=left;x<right;++x) dest[x]=mask[x-left]?apply(src[x]):src[x];
        });
    };
    switch (op.kind) {
    case Kind::levels:case Kind::curves: {
        const auto lut=tone_lookup(op);
        const auto applies=[&](ToneChannel channel) {
            return op.toneChannel==ToneChannel::rgb||op.toneChannel==channel;
        };
        const auto red=applies(ToneChannel::red),green=applies(ToneChannel::green),blue=applies(ToneChannel::blue);
        colors([&](Pixel p) {
            const auto r=(p>>16)&255,g=(p>>8)&255,b=p&255;
            return (p&0xff000000u)|((red?lut[r]:r)<<16)|((green?lut[g]:g)<<8)|(blue?lut[b]:b);
        });
        return out;
    }
    case Kind::adjust:case Kind::posterize:case Kind::exposure: {
        Pixel lut[256];
        if(op.kind==Kind::posterize) {
            const int intervals=op.levels-1;
            for(int i=0;i<256;++i) {
                const int band=(i*intervals+127)/255;
                lut[i]=Pixel((band*255+intervals/2)/intervals);
            }
        } else if(op.kind==Kind::exposure) {
            const auto gain=std::exp2(op.exposureTenths/10.0);
            for(int i=0;i<256;++i) lut[i]=encode_gain(decode_srgb(i),gain);
        } else {
            const auto gain=(100.+op.contrast)/100.;
            for(int i=0;i<256;++i) lut[i]=Pixel(std::clamp(std::lround(
                ((i-op.black)*255./(op.white-op.black)-127.5)*gain+127.5+op.brightness*2.55),0L,255L));
        }
        if(op.kind!=Kind::adjust||(!op.hue&&!op.saturation)) {
            colors([&](Pixel p) { return lookup_rgb(p,lut,lut,lut); });
            break;
        }
        const double angle=op.hue*3.141592653589793/180.,c=std::cos(angle),s=std::sin(angle);
        const double saturation=1+op.saturation/100.;
        colors([&](Pixel p) {
            const double r=lut[(p>>16)&255],g=lut[(p>>8)&255],b=lut[p&255];
            const double l=.299*r+.587*g+.114*b,u=b-l,v=r-l;
            const auto nr=l+(v*c-u*s)*saturation,nb=l+(u*c+v*s)*saturation;
            const auto ng=(l-.299*nr-.114*nb)/.587;
            const auto pack=[](double channel){return Pixel(std::clamp(std::lround(channel),0L,255L));};
            return (p&0xff000000u)|(pack(nr)<<16)|(pack(ng)<<8)|pack(nb);
        });
        break;
    }
    case Kind::invert:
        colors([](Pixel p) { return p ^ 0x00ffffffu; });
        break;
    case Kind::invertAlpha:
        colors([](Pixel p) {return p^0xff000000u;});
        break;
    case Kind::colorToAlpha: {
        const int background[]{int(op.color&255),int((op.color>>8)&255),int((op.color>>16)&255)};
        static constexpr auto reciprocal=[] {
            std::array<uint32_t,256> table{};
            for(uint32_t alpha=1;alpha<table.size();++alpha)
                table[alpha]=((1u<<24)+alpha-1)/alpha;
            return table;
        }();
        uint8_t channelAlpha[3][256];
        for(int channel=0;channel<3;++channel) {
            const int key=background[channel];
            for(int value=0;value<256;++value) {
                const int span=value>key?255-key:key;
                // The minimum alpha keeps the recovered channel in gamut.
                const int minimum=value==key?0:(255*std::abs(value-key)+span-1)/span;
                channelAlpha[channel][value]=uint8_t(255-((255-minimum)*op.strength+50)/100);
            }
        }
        colors([&](Pixel p) {
            if(!(p>>24)) return p;
            const int b=p&255,g=(p>>8)&255,r=(p>>16)&255;
            const int alpha=std::max({channelAlpha[0][b],channelAlpha[1][g],channelAlpha[2][r]});
            if(alpha==255) return p;
            const auto combined=((p>>24)*alpha+127)/255;
            if(!combined) return Pixel{};
            const auto color=[&](int value,int channel) {
                const auto numerator=uint32_t(255*value-(255-alpha)*background[channel]+alpha/2);
                // For numerator < 256*alpha, the rounded-up reciprocal adds less
                // than 1/256 to the quotient. Integer division stays exact.
                return (numerator*reciprocal[alpha])>>24;
            };
            return (combined<<24)|(color(r,2)<<16)|(color(g,1)<<8)|color(b,0);
        });
        break;
    }
    case Kind::gray:
        colors([](Pixel p) {return (p&0xff000000u)|(pixel_brightness(p)*0x010101u);});
        break;
    case Kind::threshold:
        colors([&](Pixel p) {
            const int brightness=pixel_brightness(p);
            const bool white=brightness>=op.thresholdMin&&brightness<=op.thresholdMax;
            return (p&0xff000000u)|(white?0x00ffffffu:0u);
        });
        break;
    case Kind::sepia: {
        // Interpolate the Filter Effects sepia matrix with the identity in sRGB.
        constexpr int sepia[3][3]{{393,769,189},{349,686,168},{272,534,131}};
        int weights[3][3]{};
        for(int outChannel=0;outChannel<3;++outChannel)
            for(int inChannel=0;inChannel<3;++inChannel)
                weights[outChannel][inChannel]=sepia[outChannel][inChannel]*op.strength+
                    (outChannel==inChannel?(100-op.strength)*1000:0);
        colors([&](Pixel p) {
            const int r=int((p>>16)&255),g=int((p>>8)&255),b=int(p&255);
            const auto channel=[&](int i) {
                const auto& row=weights[i];
                return Pixel(std::min(255,(row[0]*r+row[1]*g+row[2]*b+50000)/100000));
            };
            return (p&0xff000000u)|(channel(0)<<16)|(channel(1)<<8)|channel(2);
        });
        break;
    }
    case Kind::whiteBalance: {
        const double temperature=op.temperature*.0045,tint=op.tint*.0015;
        const double gains[]{std::exp2(temperature+tint),std::exp2(-op.tint*.0035),std::exp2(tint-temperature)};
        Pixel lut[3][256];
        for(int i=0;i<256;++i) {
            const double linear=decode_srgb(i);
            for(int channel=0;channel<3;++channel) lut[channel][i]=encode_gain(linear,gains[channel]);
        }
        colors([&](Pixel p) { return lookup_rgb(p,lut[0],lut[1],lut[2]); });
        break;
    }
    case Kind::shadowsHighlights: {
        std::array<ToneMix,256> mixes;
        for(int i=0;i<256;++i) mixes[i]=tone_mix(i,op.shadows,op.highlights);
        colors([&](Pixel p) {
            const auto [scale,bias]=mixes[pixel_brightness(p)];
            const auto channel=[&](int shift) {return ((((p>>shift)&255)*scale+bias)>>16)<<shift;};
            return (p&0xff000000u)|channel(16)|channel(8)|channel(0);
        });
        break;
    }
    case Kind::vignette: {
        constexpr int distanceSteps=4096,fullGain=256;
        const auto distances=[](int size,int center) {
            std::vector<int> table(size);
            if(size==1) return table;
            for(int i=0;i<size;++i) {
                const double offset=2.*i/(size-1)-center/50.;
                table[i]=int(std::min(offset*offset,1.)*distanceSteps+.5);
            }
            return table;
        };
        const auto horizontal=distances(width,op.centerX);
        const auto vertical=distances(height,op.centerY);
        const double inner=op.radius/100.;
        std::array<unsigned,distanceSteps+1> gains;
        for(int i=0;i<=distanceSteps;++i) {
            const double fade=std::clamp((std::sqrt(double(i)/distanceSteps)-inner)/(1.-inner),0.,1.);
            const double smooth=fade*fade*(3.-2.*fade);
            gains[i]=fullGain-unsigned(fullGain*op.strength/100.*smooth+.5);
        }
        color_rows([&](const Pixel* src,Pixel* dest,int left,int right,int y,const uint8_t* mask) {
            const int rowDistance=vertical[y];
            const auto shade=[&](int x) {
                const Pixel p=src[x];
                const unsigned gain=gains[std::min(distanceSteps,horizontal[x]+rowDistance)];
                // Gain is at most 256, so red and blue can share one multiply
                // without carrying across their 16-bit lanes during rounding.
                constexpr Pixel redBlue=0x00ff00ffu,green=0x0000ff00u;
                const auto rb=(((p&redBlue)*gain+0x00800080u)>>8)&redBlue;
                const auto g=(((p&green)*gain+0x00008000u)>>8)&green;
                return (p&0xff000000u)|rb|g;
            };
            if(!mask) for(int x=left;x<right;++x) dest[x]=shade(x);
            else for(int x=left;x<right;++x) dest[x]=mask[x-left]?shade(x):src[x];
        });
        break;
    }
    default: throw std::invalid_argument("Expected a whole-image operation");
    }
    return stop.stop_requested()?nullptr:out;
}

std::array<Pixel,256> tone_lookup(const Operation& op) {
    std::array<Pixel,256> lut{};
    if(op.kind==Kind::levels) {
        for(int i=0;i<256;++i) {
            const auto value=std::clamp(double(i-op.black)/(op.white-op.black),0.,1.);
            lut[i]=Pixel(std::lround(255.*std::pow(value,100./op.gamma)));
        }
    } else {
        for(size_t j=1;j<op.curve.size();++j) {
            const auto a=op.curve[j-1],b=op.curve[j];
            const auto span=b.x-a.x;
            for(int x=a.x;x<=b.x;++x)
                lut[x]=Pixel((a.y*(b.x-x)+b.y*(x-a.x)+span/2)/span);
        }
    }
    return lut;
}

std::optional<Operation> automatic_levels(const Image& image,RECT content,const Selection* selection,
                                          std::stop_token stop) {
    const auto limit=selection?selection->bounds:image.bounds();
    if(!IntersectRect(&content,&content,&limit)) return {};
    uint64_t histogram[256]{},total=0;
    const bool masked=selection&&!selection->mask.empty();
    for(int y=content.top;y<content.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto pixels=image.row(y)+content.left;
        const auto record=[&](Pixel p) {
            const auto alpha=p>>24;
            if(!alpha) return;
            histogram[pixel_brightness(p)]+=alpha;
            total+=alpha;
        };
        const auto count=content.right-content.left;
        if(!masked) {
            for(int i=0;i<count;++i) record(pixels[i]);
        } else {
            const auto mask=selection->mask_row(content.left,y);
            for(int i=0;i<count;++i)
                if(mask[i]) record(pixels[i]);
        }
    }
    if(!total) return {};
    const auto quantile=[&](int first,int step) {
        uint64_t remaining=total/100;
        for(int i=first;;i+=step) {
            if(histogram[i]>remaining) return i;
            remaining-=histogram[i];
        }
    };
    Operation op{};
    op.kind=Kind::adjust;
    op.black=quantile(0,1);
    op.white=quantile(255,-1);
    if(op.white-op.black<8||neutral_adjustment(op)) return {};
    return op;
}

RECT mirror_bounds(RECT region,int width,int height,Mirror mirror) {
    if(IsRectEmpty(&region)) return {};
    if(mirror!=Mirror::vertical) {
        const LONG right=width-region.left;
        region.left=width-region.right;
        region.right=right;
    }
    if(mirror!=Mirror::horizontal) {
        const LONG bottom=height-region.top;
        region.top=height-region.bottom;
        region.bottom=bottom;
    }
    return region;
}

std::shared_ptr<Image> mirror_pixels(const Image& source,RECT region,Mirror mirror) {
    const auto shifted=mirror_bounds(region,source.width,source.height,mirror);
    auto result=allocate(source.width,source.height);
    const int length=region.right-region.left;
    for(int y=shifted.top;y<shifted.bottom;++y) {
        const auto row=source.row(mirror==Mirror::horizontal?y:source.height-1-y)+region.left;
        const auto output=result->row(y)+shifted.left;
        if(mirror==Mirror::vertical) std::copy_n(row,length,output);
        else std::reverse_copy(row,row+length,output);
    }
    return result;
}

namespace {
__m128i premultiplied(Pixel pixel) {
    const auto zero=_mm_setzero_si128();
    const auto channels=_mm_insert_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(pixel)),zero),255,3);
    return _mm_unpacklo_epi16(_mm_mullo_epi16(channels,_mm_set1_epi16(short(pixel>>24))),zero);
}

template<class Read,class Write>
void blur_line(int count,int radius,Read read,Write write) {
    // Running sums on either side let the triangular weights advance without revisiting the kernel.
    auto sum=_mm_setzero_si128(),left=sum,right=sum;
    for(int i=-radius;i<=radius;++i) {
        const auto pixel=read(i);
        auto& side=i<=0?left:right;
        side=_mm_add_epi32(side,pixel);
        const auto weight=_mm_set1_ps(float(radius+1-std::abs(i)));
        sum=_mm_add_epi32(sum,_mm_cvtps_epi32(_mm_mul_ps(_mm_cvtepi32_ps(pixel),weight)));
    }
    right=_mm_add_epi32(right,read(radius+1));
    const auto scale=_mm_set1_ps(1.f/float((radius+1)*(radius+1)));
    for(int i=0;i<count;++i) {
        write(i,_mm_cvtps_epi32(_mm_mul_ps(_mm_cvtepi32_ps(sum),scale)));
        sum=_mm_add_epi32(sum,_mm_sub_epi32(right,left));
        const auto center=read(i+1);
        left=_mm_add_epi32(left,_mm_sub_epi32(center,read(i-radius)));
        right=_mm_add_epi32(right,_mm_sub_epi32(read(i+radius+2),center));
    }
}
template<class Read,class Write>
void feather_line(int count,int radius,Read read,Write write) {
    int64_t weighted=0,left=0,right=0;
    for(int i=-radius;i<=radius;++i) {
        const auto value=read(i);
        weighted+=int64_t(value)*(radius+1-std::abs(i));
        (i<=0?left:right)+=value;
    }
    right+=read(radius+1);
    for(int i=0;i<count;++i) {
        write(i,weighted);
        weighted+=right-left;
        const auto center=read(i+1);
        left+=center-read(i-radius);
        right+=read(i+radius+2)-center;
    }
}
}

std::shared_ptr<Image> feather_mask(const Image& source,RECT content,int radius,std::stop_token stop) {
    RECT region=content;
    InflateRect(&region,radius,radius);
    const auto bounds=source.bounds();
    IntersectRect(&region,&region,&bounds);
    auto result=allocate(source.width,source.height);
    constexpr int block=128;
    const auto normalization=int64_t(radius+1)*(radius+1)*(radius+1)*(radius+1);
    std::vector<int> horizontal(size_t(std::min(block,source.width))*(std::min(block,source.height)+2*radius));
    for(int top=region.top;top<region.bottom;top+=block) {
        const int height=std::min(block,int(region.bottom)-top);
        const int start=std::max(0,top-radius),end=std::min(source.height,top+height+radius);
        for(int left=region.left;left<region.right;left+=block) {
            if(stop.stop_requested()) return {};
            const int width=std::min(block,int(region.right)-left);
            for(int y=start;y<end;++y) {
                const auto input=source.row(y);
                const auto sums=horizontal.data()+size_t(y-start)*width;
                feather_line(width,radius,[&](int i) {return int(input[std::clamp(left+i,0,source.width-1)]>>24);},
                    [&](int i,int64_t weighted) {sums[i]=int(weighted);});
            }
            for(int x=0;x<width;++x) {
                feather_line(height,radius,[&](int i) {
                    return horizontal[size_t(std::clamp(top+i,start,end-1)-start)*width+x];
                },[&](int i,int64_t weighted) {
                    const Pixel alpha=Pixel((weighted+normalization/2)/normalization);
                    result->row(top+i)[left+x]=alpha?(alpha<<24)|0x00ffffffu:0;
                });
            }
        }
    }
    return result;
}

std::shared_ptr<Image> filter_pixels(const Image& source,RECT content,RECT region,const Operation& op,
                                    const Selection* selection,std::stop_token stop) {
    if(stop.stop_requested()) return {};
    auto result=allocate(source.width,source.height);
    if(selection) for(int y=content.top;y<content.bottom;++y)
        std::copy_n(source.row(y)+content.left,content.right-content.left,result->row(y)+content.left);
    if(op.kind==Kind::pixelate) {
        const int size=op.blockSize;
        const bool masked=selection&&!selection->mask.empty();
        for(int top=(region.top/size)*size;top<region.bottom;top+=size) {
            if(stop.stop_requested()) return {};
            const int y0=std::max(top,int(region.top)),y1=std::min(top+size,int(region.bottom));
            for(int left=(region.left/size)*size;left<region.right;left+=size) {
                const int x0=std::max(left,int(region.left)),x1=std::min(left+size,int(region.right));
                unsigned count=0,alpha=0,red=0,green=0,blue=0;
                for(int y=y0;y<y1;++y) {
                    const auto row=source.row(y);
                    for(int x=x0;x<x1;++x) {
                        if(masked&&!selection->contains(x,y)) continue;
                        const auto pixel=row[x],a=pixel>>24;
                        ++count;
                        alpha+=a;
                        red+=((pixel>>16)&255)*a;
                        green+=((pixel>>8)&255)*a;
                        blue+=(pixel&255)*a;
                    }
                }
                if(!count) continue;
                const auto averagedAlpha=(alpha+count/2)/count;
                Pixel value=0;
                if(averagedAlpha) {
                    const auto rounded=[=](unsigned channel){return (channel+alpha/2)/alpha;};
                    value=(averagedAlpha<<24)|(rounded(red)<<16)|(rounded(green)<<8)|rounded(blue);
                }
                for(int y=y0;y<y1;++y) {
                    auto row=result->row(y);
                    if(!masked) std::fill(row+x0,row+x1,value);
                    else for(int x=x0;x<x1;++x) if(selection->contains(x,y)) row[x]=value;
                }
            }
        }
        return result;
    }
    const bool sharpen=op.kind==Kind::sharpen;
    constexpr int block=128;
    std::vector<__m128i> horizontal(size_t(std::min<LONG>(block,region.right-region.left))*
                                    (std::min<LONG>(block,region.bottom-region.top)+2*op.radius));
    for(int top=region.top;top<region.bottom;top+=block) {
        const int height=std::min(block,int(region.bottom)-top);
        const int start=std::max(0,top-op.radius), end=std::min(source.height,top+height+op.radius);
        for(int left=region.left;left<region.right;left+=block) {
            if(stop.stop_requested()) return {};
            const int width=std::min(block,int(region.right)-left);
            for(int y=start;y<end;++y) {
                const auto input=source.row(y);
                auto output=horizontal.data()+size_t(y-start)*width;
                blur_line(width,op.radius,[&](int i){return premultiplied(input[std::clamp(left+i,0,source.width-1)]);},
                    [&](int i,__m128i pixel){output[i]=pixel;});
            }
            for(int x=0;x<width;++x) {
                blur_line(height,op.radius,
                    [&](int i){return horizontal[size_t(std::clamp(top+i,start,end-1)-start)*width+x];},
                    [&](int i,__m128i pixel) {
                        const int gx=left+x,gy=top+i;
                        if(selection&&!selection->contains(gx,gy)) return;
                        const auto weightedAlpha=_mm_cvtsi128_si32(_mm_srli_si128(pixel,12));
                        const Pixel original=sharpen?source.row(gy)[gx]:0;
                        const int alpha=sharpen?int(original>>24):(weightedAlpha+127)/255;
                        // A very faint pixel can disappear from the averaged kernel. Keep it when sharpening.
                        Pixel value=sharpen&&!weightedAlpha?original:Pixel(alpha)<<24;
                        if(alpha&&weightedAlpha) {
                            const auto numerator=_mm_add_epi32(_mm_sub_epi32(_mm_slli_epi32(pixel,8),pixel),
                                _mm_set1_epi32(weightedAlpha/2));
                            const auto rgb=_mm_cvttps_epi32(_mm_div_ps(_mm_cvtepi32_ps(numerator),
                                _mm_set1_ps(float(weightedAlpha))));
                            const auto words=_mm_packs_epi32(rgb,rgb);
                            const Pixel filtered=Pixel(_mm_cvtsi128_si32(_mm_packus_epi16(words,words)))&0xffffffu;
                            if(!sharpen) value|=filtered;
                            else {
                                for(int c=0;c<3;++c) {
                                    const int before=int((original>>(c*8))&255);
                                    const int color=int((filtered>>(c*8))&255);
                                    const int delta=(before-color)*op.strength;
                                    value|=Pixel(std::clamp(before+(delta+(delta<0?-50:50))/100,0,255))<<(c*8);
                                }
                            }
                        }
                        result->row(gy)[gx]=value;
                    });
            }
        }
    }
    return result;
}

void Patch::remember(const Image& image, RECT region) {
    if(region.left>=lastCaptured_.left&&region.top>=lastCaptured_.top&&
       region.right<=lastCaptured_.right&&region.bottom<=lastCaptured_.bottom) return;
    const RECT covered{(region.left/tileSide)*tileSide,(region.top/tileSide)*tileSide,
        ((region.right+tileSide-1)/tileSide)*tileSide,((region.bottom+tileSide-1)/tileSide)*tileSide};
    for(int y=covered.top;y<covered.bottom;y+=tileSide) {
        for(int x=covered.left;x<covered.right;x+=tileSide) {
            const int index = (y / tileSide) * (maxSide / tileSide) + x / tileSide;
            if (tiles_.contains(index)) continue;
            const int width = std::min(tileSide, image.width - x);
            const int height = std::min(tileSide, image.height - y);
            const auto count=size_t(width)*height;
            Tile tile{{x,y,x+width,y+height},std::make_unique_for_overwrite<Pixel[]>(count)};
            for (int i = 0; i < height; ++i)
                std::memcpy(tile.data.get()+size_t(i)*width,image.row(y+i)+x,size_t(width)*sizeof(Pixel));
            tiles_.emplace(index, std::move(tile));
            bytes_+=count*sizeof(Pixel);
        }
    }
    lastCaptured_=covered;
}

const Pixel* Patch::original_row(const Image& image,int x,int y) const {
    const int index=(y/tileSide)*(maxSide/tileSide)+x/tileSide;
    const auto found=tiles_.find(index);
    if(found==tiles_.end()) return image.row(y)+x;
    const auto& tile=found->second;
    return tile.data.get()+size_t(y-tile.area.top)*(tile.area.right-tile.area.left)+x-tile.area.left;
}

uint8_t* StrokeCoverage::row(int x,int y) {
    const int index=(y/tileSide)*(maxSide/tileSide)+x/tileSide;
    auto found=tiles_.find(index);
    if(found==tiles_.end())
        found=tiles_.emplace(index,std::make_unique<uint8_t[]>(tileSide*tileSide)).first;
    return found->second.get()+(y%tileSide)*tileSide+x%tileSide;
}

uint16_t* StrokeCoverage::edge_row(int x,int y) {
    const int index=(y/tileSide)*(maxSide/tileSide)+x/tileSide;
    auto& tile=edges_[index];
    if(!tile) tile=std::make_unique<uint16_t[]>(tileSide*tileSide);
    return tile.get()+(y%tileSide)*tileSide+x%tileSide;
}

RECT Patch::swap(Image& image,bool restoreOnly) {
    RECT changed{};
    for (auto& [index, tile] : tiles_) {
        const auto& a = tile.area;
        const auto width = a.right - a.left;
        for (int y = a.top; y < a.bottom; ++y) {
            auto begin=tile.data.get()+size_t(y-a.top)*width;
            if(restoreOnly) std::copy_n(begin,width,image.row(y)+a.left);
            else std::swap_ranges(begin, begin + width, image.row(y) + a.left);
        }
        UnionRect(&changed, &changed, &a);
    }
    return changed;
}

static Pixel stroke_pixel(Pixel original,Pixel color,unsigned weight,bool paintOver) {
    if(!paintOver) return mix_pixels(original,color,weight);
    const unsigned alpha=((color>>24)*weight+128)/256;
    if(!alpha) return original;
    if(alpha==255||!(original>>24)) return (alpha<<24)|(color&0xffffffu);
    const unsigned back=(original>>24)*(255-alpha),front=alpha*255,total=front+back;
    Pixel result=((total+127)/255)<<24;
    for(unsigned shift=0;shift<24;shift+=8)
        result|=((((color>>shift)&255)*front+((original>>shift)&255)*back+total/2)/total)<<shift;
    return result;
}

static RECT feathered_stroke(Image& image,POINT a,POINT b,const Operation& op,RECT clip,Patch* undo,
                             const Selection* selection,const StrokeSource& source,unsigned strength) {
    const int diameter=op.brush;
    const bool paintOver=!source.mask&&op.kind==Kind::stroke;
    const bool variable=!op.diameters.empty();
    const auto index=source.sampleIndex;
    const float startRadius=variable?op.diameters.at(index?index-1:0)*.5f:diameter*.5f;
    const float endRadius=variable?op.diameters.at(index)*.5f:startRadius;
    const float delta=endRadius-startRadius;
    const float radius=std::max(startRadius,endRadius),bias=diameter%2?0.f:.5f;
    const bool aa=op.smoothStroke&&op.hardness==100;
    const float extent=radius+(aa?.54f:op.smoothStroke?.5f:0.f);
    const float startX=a.x+bias,startY=a.y+bias,dx=float(b.x-a.x),dy=float(b.y-a.y);
    // Project the flat nib into circular tip space. Keep the original bounds for clipping.
    const bool angled=op.tip!=Operation::Tip::round;
    const float aspect=op.tip==Operation::Tip::flat?3.f:op.tip==Operation::Tip::ink?1.45f:1.f;
    const auto nibX=[&](float x,float y){return angled?.8f*x-.6f*y:x;};
    const auto nibY=[&](float x,float y){return angled?(.6f*x+.8f*y)*aspect:y;};
    const float tx=nibX(dx,dy),ty=nibY(dx,dy),margin=aspect*.54f;
    const float lengthSquared=tx*tx+ty*ty;
    // Tangency of the two end circles gives the envelope of a continuous pressure stroke.
    const bool nested=lengthSquared<=delta*delta;
    const float slope=nested?0.f:delta/std::sqrt(lengthSquared-delta*delta);
    const float inverseLength=lengthSquared?1.f/lengthSquared:0.f;
    const float invDistance=op.grain?std::sqrt(inverseLength):0.f;
    Pixel first=op.color,last=op.color;
    if(op.pickup&&paintOver) {
        Pixel sample=0;
        unsigned count=0;
        const int offset=std::max(1,int(endRadius*.5f));
        for(int y=b.y-offset;y<=b.y+offset;y+=offset)
            for(int x=b.x-offset;x<=b.x+offset;x+=offset) {
                if(x<clip.left||y<clip.top||x>=clip.right||y>=clip.bottom||
                   (selection&&!selection->mask.empty()&&!*selection->mask_row(x,y))) continue;
                Pixel p=undo?*undo->original_row(image,x,y):
                    source.originalDestination?source.originalDestination->row(y)[x]:source.initialDestination;
                sample=mix_pixels(sample,p,256/++count);
            }
        auto& carried=source.coverage->pigment;
        Pixel prior=carried.value_or(sample);
        carried=mix_pixels(prior,sample,unsigned(256*(1-std::exp(-std::sqrt(lengthSquared)/(diameter*2.f)))));
        const auto mix=[&](Pixel p){
            unsigned ratio=((p>>24)*op.pickup*256+12750)/25500;
            return (op.color&0xff000000u)|(mix_pixels(op.color|0xff000000u,p|0xff000000u,ratio)&0xffffffu);
        };
        first=mix(prior);
        last=mix(*carried);
    }
    const float inner=std::min(radius*op.hardness/100.f,op.smoothStroke?radius-.5f:radius);
    const float outerSquared=extent*extent;
    const float inverseFade=1.f/(outerSquared-inner*inner);
    const int top=std::max(int(clip.top),int(std::ceil(std::min(startY,startY+dy)-extent)));
    const int bottom=std::min(int(clip.bottom),int(std::floor(std::max(startY,startY+dy)+extent))+1);
    const bool masked=selection&&!selection->mask.empty();
    RECT dirty{};
    for(int y=top;y<bottom;++y) {
        float from=0.f,to=1.f;
        if(dy) {
            const float low=(y-startY-extent)/dy,high=(y-startY+extent)/dy;
            from=std::clamp(std::min(low,high),0.f,1.f);
            to=std::clamp(std::max(low,high),0.f,1.f);
        }
        const float x1=startX+from*dx,x2=startX+to*dx;
        const int left=std::max(int(clip.left),int(std::ceil(std::min(x1,x2)-extent)));
        const int right=std::min(int(clip.right),int(std::floor(std::max(x1,x2)+extent))+1);
        if(left>=right) continue;
        const auto selected=masked?selection->mask_row(left,y):nullptr;
        auto dest=image.row(y);
        const int sourceY=y+source.offset.y;
        const float rowY=y-startY;
        for(int x=left;x<right;) {
            const int sourceX=x+source.offset.x;
            int length=std::min(right-x,tileSide-x%tileSide);
            if(source.snapshot) length=std::min(length,tileSide-sourceX%tileSide);
            const int end=x+length;
            const auto previous=source.coverage->row(x,y);
            // A fully covered part of this stroke cannot gain any more paint.
            if(length>=16&&previous[0]==255&&previous[length-1]==255&&
               std::all_of(previous,previous+length,[](uint8_t v){return v==255;})) {
                x=end;
                continue;
            }
            const Pixel* sampled=nullptr;
            const Pixel* original=nullptr;
            bool changed=false;
            for(int px=x;px<end;++px) {
                if(previous[px-x]==255||(selected&&!selected[px-left])) continue;
                const float column=nibX(px-startX,rowY),tipY=nibY(px-startX,rowY);
                const float along=column*tx+tipY*ty;
                const float t=delta==0?std::clamp(along*inverseLength,0.f,1.f):
                    nested?(delta>0?1.f:0.f):std::clamp((along+slope*std::abs(column*ty-tipY*tx))*inverseLength,0.f,1.f);
                const float u=column-t*tx,v=tipY-t*ty;
                uint8_t amount=255;
                if(aa) {
                    const float rad=startRadius+t*delta,dist=u*u+v*v;
                    if(dist>(rad+margin)*(rad+margin)) continue;
                    if(rad<margin||dist>(rad-margin)*(rad-margin)) {
                        // Union subsamples across segments before compositing the stroke.
                        unsigned bits=0;
                        for(int j=0;j<4;++j) for(int i=0;i<4;++i) {
                            const float ox=(i-1.5f)*.25f,oy=(j-1.5f)*.25f;
                            const float sx=column+nibX(ox,oy),sy=tipY+nibY(ox,oy);
                            const float q=nested?(delta>0?1.f:0.f):
                                std::clamp((sx*tx+sy*ty+startRadius*delta)/(lengthSquared-delta*delta),0.f,1.f);
                            const float w=startRadius+q*delta,xx=sx-q*tx,yy=sy-q*ty;
                            if(xx*xx+yy*yy<=w*w) bits|=1u<<(j*4+i);
                        }
                        if(!bits) continue;
                        auto edge=source.coverage->edge_row(px,y);
                        *edge|=uint16_t(bits);
                        amount=uint8_t((std::popcount(unsigned(*edge))*255+8)/16);
                    }
                } else {
                float fade;
                if(delta==0) fade=std::clamp((outerSquared-u*u-v*v)*inverseFade,0.f,1.f);
                else if(op.hardness<100) {
                    // Soft dabs peak at the smallest distance relative to the local
                    // radius. The outline tangent alone cuts notches into a taper.
                    const auto coverageAt=[&](float k) {
                        const float r=startRadius+k*delta;
                        const float core=std::min(r*op.hardness/100.f,r-.5f);
                        const float outer=(r+.5f)*(r+.5f);
                        const float xDist=column-k*tx,yDist=tipY-k*ty;
                        return (outer-xDist*xDist-yDist*yDist)/(outer-core*core);
                    };
                    const float denominator=(startRadius+.5f)*lengthSquared+delta*along;
                    const float numerator=(startRadius+.5f)*along+delta*(column*column+tipY*tipY);
                    fade=std::max(coverageAt(0),coverageAt(1));
                    if(denominator>0&&numerator>0&&numerator<denominator)
                        fade=std::max(fade,coverageAt(numerator/denominator));
                    if(t>0&&t<1) fade=std::max(fade,coverageAt(t));
                    fade=std::clamp(fade,0.f,1.f);
                } else {
                    const float r=startRadius+t*delta;
                    const float core=std::min(r*op.hardness/100.f,r-.5f);
                    const float outer=(r+.5f)*(r+.5f);
                    fade=std::clamp((outer-u*u-v*v)/(outer-core*core),0.f,1.f);
                }
                amount=uint8_t(fade*fade*(3.f-2.f*fade)*255.f+.5f);
                }
                if(op.grain) {
                    const float cross=lengthSquared?(column*ty-tipY*tx)*invDistance:rowY;
                    unsigned hash=unsigned(int(std::floor(cross*.69f)))*0x9e3779b9u;
                    hash=(hash^(hash>>16))*0x85ebca6bu;
                    const unsigned texture=(hash>>24)*3+((unsigned(px)*731u+unsigned(y)*337u)&255u);
                    amount=uint8_t((amount*(102400u-texture*op.grain)+51200)/102400);
                }
                if(amount<=previous[px-x]) continue;
                const unsigned weight=(strength*amount+127)/255;
                if(!weight) continue;
                if(!changed) {
                    if(undo) {
                        undo->remember(image,{x,y,end,y+1});
                        original=undo->original_row(image,x,y);
                    } else if(source.originalDestination) original=source.originalDestination->row(y)+x;
                    if(source.image)
                        sampled=source.snapshot?source.snapshot->original_row(*source.image,sourceX,sourceY):
                            source.image->row(sourceY)+sourceX;
                    const RECT change{x,y,end,y+1};
                    UnionRect(&dirty,&dirty,&change);
                    changed=true;
                }
                previous[px-x]=amount;
                dest[px]=stroke_pixel(original?original[px-x]:source.initialDestination,
                    sampled?sampled[px-x]:first==last?first:mix_pixels(first,last,unsigned(t*256)),weight,paintOver);
            }
            x=end;
        }
    }
    return dirty;
}

RECT stroke(Image& image, POINT a, POINT b, const Operation& op, RECT clip, Patch* undo,
            const Selection* selection,StrokeSource source) {
    if(!op.strength) return {};
    const int diameter=op.brush;
    const Pixel color=op.color;
    const unsigned blend=(op.strength*256+50)/100;
    if(source.image) {
        auto reach=source.image->bounds();
        OffsetRect(&reach,-source.offset.x,-source.offset.y);
        if(!IntersectRect(&clip,&clip,&reach)) return {};
    }
    if(source.coverage&&feathered_brush(op))
        return feathered_stroke(image,a,b,op,clip,undo,selection,source,blend);
    const int radius = diameter / 2;
    const int offset = (diameter % 2 == 0) ? 1 : 0;
    const bool masked=selection&&!selection->mask.empty();
    const auto paint_span=[&](int y,int left,int right) {
        if(left>=right) return;
        auto row=image.row(y);
        if(source.image) {
            const int sourceY=y+source.offset.y;
            const auto selected=masked?selection->mask_row(left,y):nullptr;
            for(int x=left;x<right;) {
                const int sourceX=x+source.offset.x;
                int length=source.snapshot?std::min(right-x,tileSide-sourceX%tileSide):right-x;
                const auto original=source.snapshot?source.snapshot->original_row(*source.image,sourceX,sourceY):
                    source.image->row(sourceY)+sourceX;
                if(blend==256) {
                    if(!selected) std::copy_n(original,length,row+x);
                    else for(int i=0;i<length;++i) if(selected[x-left+i]) row[x+i]=original[i];
                } else {
                    // When the active layer starts empty, the window can undo
                    // by removing the new raster and doesn't need pixel tiles.
                    const auto destination=undo?undo->original_row(image,x,y):nullptr;
                    if(destination) length=std::min(length,tileSide-x%tileSide);
                    for(int i=0;i<length;++i) if(!selected||selected[x-left+i])
                        row[x+i]=mix_pixels(destination?destination[i]:0u,original[i],blend);
                }
                x+=length;
            }
        } else if(blended_brush(op)) {
            const auto selected=masked?selection->mask_row(left,y):nullptr;
            const bool paintOver=!source.mask&&op.kind==Kind::stroke;
            for(int x=left;x<right;) {
                const int length=std::min(right-x,tileSide-x%tileSide);
                const auto original=undo?undo->original_row(image,x,y):
                    source.originalDestination?source.originalDestination->row(y)+x:nullptr;
                for(int i=0;i<length;++i) if(!selected||selected[x-left+i])
                    row[x+i]=stroke_pixel(original?original[i]:source.initialDestination,color,blend,paintOver);
                x+=length;
            }
        } else if(!masked) std::fill(row+left,row+right,color);
        else {
            const auto selected=selection->mask_row(left,y);
            for(int i=0;i<right-left;++i) if(selected[i]) row[left+i]=color;
        }
    };
    struct Span {int left,right;};
    const auto reach=[&](int dy) -> Span {
        const int yy=2*dy-offset;
        const int span=int(std::sqrt(double(diameter*diameter-yy*yy)));
        return {-(span-offset)/2,(span+offset)/2+1};
    };
    const auto paint_row=[&](int y,int leftCenter,int rightCenter,int centerY,RECT area) {
        const auto edges=reach(y-centerY);
        paint_span(y,std::max(int(area.left),leftCenter+edges.left),
            std::min(int(area.right),rightCenter+edges.right));
    };
    if(a.x==b.x||a.y==b.y) {
        // With one moving axis, overlapping dabs form one interval per row.
        const int left=std::min(a.x,b.x),right=std::max(a.x,b.x);
        const int top=std::min(a.y,b.y),bottom=std::max(a.y,b.y);
        RECT area{left-radius+offset,top-radius+offset,right+radius+1,bottom+radius+1};
        if(!IntersectRect(&area,&area,&clip)) return {};
        if(undo) undo->remember(image,area);
        for(int y=area.top;y<area.bottom;++y)
            paint_row(y,left,right,std::clamp(y,top,bottom),area);
        return area;
    }
    const int dx = std::abs(b.x-a.x), dy = std::abs(b.y-a.y);
    const int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
    if(diameter>=8&&std::max(dx,dy)>=8) {
        const int top=std::max(int(clip.top),int(std::min(a.y,b.y))-radius+offset);
        const int bottom=std::min(int(clip.bottom),int(std::max(a.y,b.y))+radius+1);
        if(top>=bottom) return {};
        std::array<Span,maxBrushSize> widths;
        for(int i=0;i<diameter;++i) widths[i]=reach(i-radius+offset);
        std::vector<Span> rows(bottom-top,{int(clip.right),int(clip.left)});
        const bool horizontal=dx>=dy;
        const int major=std::max(dx,dy),minor=std::min(dx,dy);
        RECT dirty{};
        // At major step i, the Bresenham minor step is floor((i*minor+bias)/major).
        // Invert that rule to visit a whole horizontal or vertical run at once.
        const int bias=(major-1)/2;
        for(int step=0,first=0;step<=minor;++step) {
            const int next=int(std::min<int64_t>(major+1,
                (int64_t(step+1)*major-bias+minor-1)/minor));
            const POINT start{a.x+sx*(horizontal?first:step),a.y+sy*(horizontal?step:first)};
            const POINT end{a.x+sx*(horizontal?next-1:step),a.y+sy*(horizontal?step:next-1)};
            first=next;
            const auto leftCenter=std::min(start.x,end.x),rightCenter=std::max(start.x,end.x);
            const auto topCenter=std::min(start.y,end.y),bottomCenter=std::max(start.y,end.y);
            RECT runBounds{leftCenter-radius+offset,topCenter-radius+offset,
                rightCenter+radius+1,bottomCenter+radius+1};
            if(!IntersectRect(&runBounds,&runBounds,&clip)) continue;
            UnionRect(&dirty,&dirty,&runBounds);
            for(int y=runBounds.top;y<runBounds.bottom;++y) {
                const int nearest=std::clamp(LONG(y),topCenter,bottomCenter);
                const auto edges=widths[y-nearest+radius-offset];
                const int left=std::max(int(runBounds.left),int(leftCenter)+edges.left);
                const int right=std::min(int(runBounds.right),int(rightCenter)+edges.right);
                if(left>=right) continue;
                auto& row=rows[y-top];
                row.left=std::min(row.left,left);
                row.right=std::max(row.right,right);
            }
        }
        for(int y=top;y<bottom;++y) {
            const auto [left,right]=rows[y-top];
            if(left>=right) continue;
            if(undo) undo->remember(image,{left,y,right,y+1});
            paint_span(y,left,right);
        }
        return dirty;
    }
    auto center=a;
    int error=dx-dy;
    RECT dirty{};
    for(;;) {
        RECT dab{center.x-radius+offset,center.y-radius+offset,center.x+radius+1,center.y+radius+1};
        if(IntersectRect(&dab,&dab,&clip)) {
            if(undo) undo->remember(image,dab);
            for(int y=dab.top;y<dab.bottom;++y) paint_row(y,center.x,center.x,center.y,dab);
            UnionRect(&dirty,&dirty,&dab);
        }
        if(center.x==b.x&&center.y==b.y) return dirty;
        const int step=2*error;
        if(step>-dy) {error-=dy;center.x+=sx;}
        if(step<dx) {error+=dx;center.y+=sy;}
    }
}
}
