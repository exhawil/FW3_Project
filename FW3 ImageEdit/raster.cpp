#include "raster.hpp"
#include "raster_simd.hpp"
#include "raster_rows.hpp"
#include "selection.hpp"
#include "Fw3Ui.hpp"
#include <emmintrin.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <utility>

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

std::shared_ptr<Image> transpose_pixels(const Image& image,bool flipX,bool flipY,std::stop_token stop) {
    auto result=allocate(image.height,image.width);
    const int stride=flipY?-image.height:image.height;
    for(int top=0;top<image.height;top+=tileSide) {
        const int bottom=std::min(top+tileSide,image.height);
        for(int left=0;left<image.width;left+=tileSide) {
            if(stop.stop_requested()) return {};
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

static RECT copy_translated_pixels(const Image& image,Image& output,RECT region,POINT delta,std::stop_token stop={}) {
    const auto bounds=output.bounds();
    OffsetRect(&region,delta.x,delta.y);
    if(!IntersectRect(&region,&region,&bounds)) return {};
    static constexpr std::array<Pixel,1024> zero{};
    const int width=region.right-region.left;
    for(int y=region.top;y<region.bottom;++y) {
        if(stop.stop_requested()) return {};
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

// Keep the raw speed/pressure width independent of the entrance ramp.
void StrokeStart::append(Operation& op,POINT point,int width) {
    const double length=1.5*op.brush;
    const auto add=[&](POINT p,double raw,double travel) {
        // Ease into full pressure with a horizontal tangent at the join.
        const double t=std::min(1.,travel/length);
        const double scale=std::lerp(percent*.01,1.,t*(1.5-.5*t*t));
        op.points.push_back(p);
        op.diameters.push_back(uint16_t(std::max(1L,std::lround(raw*scale))));
    };
    if(percent<100&&distance<length) {
        op.smoothStroke=true;
        if(!op.points.empty()) {
            const POINT a=op.points.back();
            const double span=std::hypot(double(point.x)-a.x,double(point.y)-a.y);
            // Subdivide only the entrance when pointer samples are far apart.
            const double run=std::min(span,length-distance);
            const int count=int(std::ceil(run/std::max(2.,length/10)));
            for(int i=1;i<=count;++i) {
                const double offset=run*i/count;
                if(offset>=span) break;
                const double t=offset/span;
                const POINT mid{LONG(std::lround(std::lerp(a.x,point.x,t))),LONG(std::lround(std::lerp(a.y,point.y,t)))};
                const auto last=op.points.back();
                if((mid.x!=last.x||mid.y!=last.y)&&(mid.x!=point.x||mid.y!=point.y))
                    add(mid,std::lerp(previousWidth,width,t),distance+offset);
            }
            distance+=span;
        }
    }
    previousWidth=width;
    add(point,width,distance);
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
    if(text.starts_with(L"keep-alpha:")) {
        text.remove_prefix(11);
        if(!text.starts_with(L"stroke:")&&!text.starts_with(L"pencil:")&&
           !text.starts_with(L"taper:")&&!text.starts_with(L"start-width:")&&!text.starts_with(L"stabilize:"))
            throw std::invalid_argument("Expected a brush or pencil after keep-alpha");
        auto op=parse_operation(text);
        op.keepAlpha=true;
        return op;
    }
    if(text.starts_with(L"start-width:")) {
        text.remove_prefix(12);
        const auto end=text.find(L':');
        if(end==text.npos||!text.substr(end+1).starts_with(L"stroke:"))
            throw std::invalid_argument("Use start-width:PERCENT:stroke:...");
        StrokeStart start{number(text.substr(0,end),0,100)};
        auto op=parse_operation(text.substr(end+1));
        if(start.percent<100) {
            const auto points=std::exchange(op.points,{});
            const auto widths=std::exchange(op.diameters,{});
            op.points.reserve(points.size()+1);
            op.diameters.reserve(points.size()+1);
            for(size_t i=0;i<points.size();++i) start.append(op,points[i],widths.empty()?op.brush:widths[i]);
        }
        return op;
    }
    if(text.starts_with(L"taper:")) {
        text.remove_prefix(6);
        const auto end=text.find(L':');
        if(end==text.npos||(!text.substr(end+1).starts_with(L"stroke:")&&!text.substr(end+1).starts_with(L"start-width:")))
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
    const bool cloneMerged=parts[0]==L"clone-merged"||parts[0]==L"heal-merged";
    const bool clone=cloneMerged||parts[0]==L"clone"||parts[0]==L"heal";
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
            op.heal=parts[0].starts_with(L"heal");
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
            (op.kind==Kind::erase?L"erase:":op.heal?(op.cloneMerged?L"heal-merged:":L"heal:"):
             op.kind==Kind::clone?(op.cloneMerged?L"clone-merged:":L"clone:"):L"stroke:")+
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
        if(op.keepAlpha) result.insert(0,L"keep-alpha:");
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
    // All weights are non-negative. Split off the integer part before
    // rounding so a value just below 0.5 cannot round up on addition.
    static Pixel rounded(double value) {
        const auto whole=int(value);
        return Pixel(whole+(value-whole>=.5));
    }
    Pixel value() const {
        if(alpha<=0 || weight<=0) return 0;
        Pixel result=rounded(alpha/weight)<<24;
        if(!result) return 0;
        for(unsigned i=0;i<3;++i) result|=rounded(channels[i]/alpha)<<(i*8);
        return result;
    }
};

// A partial sum covers at most 65536 pixels, so even 255 * 255 fits per sample.
struct BoxSum { unsigned a,r,g,b; };
static BoxSum box_sum(const Image& image,int x,int y,int w,int h,const std::stop_token& stop) {
    const int pairs=w&~1;
    const auto zero=_mm_setzero_si128();
    const auto alphaBits=_mm_set_epi16(-1,0,0,0,-1,0,0,0);
    auto lanes=zero;
    unsigned a=0,r=0,g=0,b=0;
    for(int j=0;j<h;++j) {
        if(h>=128&&stop.stop_requested()) return {};
        const auto* row=image.row(y+j)+x;
        for(int i=0;i<pairs;i+=2) {
            const auto p=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(row+i));
            const auto bgra=_mm_unpacklo_epi8(p,zero);
            const auto coverage=_mm_shufflehi_epi16(_mm_shufflelo_epi16(bgra,255),255);
            const auto products=_mm_mullo_epi16(bgra,coverage);
            const auto weighted=_mm_or_si128(_mm_andnot_si128(alphaBits,products),_mm_and_si128(alphaBits,bgra));
            lanes=_mm_add_epi32(lanes,_mm_add_epi32(_mm_unpacklo_epi16(weighted,zero),
                                                   _mm_unpackhi_epi16(weighted,zero)));
        }
        if(w!=pairs) {
            const auto pixel=row[pairs],alpha=pixel>>24;
            a+=alpha;
            r+=((pixel>>16)&255)*alpha;
            g+=((pixel>>8)&255)*alpha;
            b+=(pixel&255)*alpha;
        }
    }
    a+=unsigned(_mm_cvtsi128_si32(_mm_srli_si128(lanes,12)));
    r+=unsigned(_mm_cvtsi128_si32(_mm_srli_si128(lanes,8)));
    g+=unsigned(_mm_cvtsi128_si32(_mm_srli_si128(lanes,4)));
    b+=unsigned(_mm_cvtsi128_si32(lanes));
    return {a,r,g,b};
}

// Integral footprints have identical weights. Keep alpha and channel
// products exact until the final division (at most 65536 * 255 * 255).
Pixel box_average(const Image& image,int x,int y,int w,int h,const std::stop_token& stop) {
    const unsigned count=w*h;
    if(w%4==0&&count<=256&&image.row(y)[x]>>24==255) {
        const auto sums=sum_bgra_block(image.row(y)+x,image.width,w,h);
        // Only a fully opaque block can attain the maximum alpha sum.
        if(unsigned(_mm_extract_epi16(sums,3))==255*count) {
            const auto avg=[&](unsigned sum){return (sum+count/2)/count;};
            return 0xff000000u|(avg(_mm_extract_epi16(sums,2))<<16)|
                (avg(_mm_extract_epi16(sums,1))<<8)|avg(_mm_extract_epi16(sums,0));
        }
    }
    const auto [a,r,g,b]=box_sum(image,x,y,w,h,stop);
    const auto alpha=(a+count/2)/count;
    if(!alpha) return 0;
    const auto channel=[&](unsigned sum){return (sum+a/2)/a;};
    return (alpha<<24)|(channel(r)<<16)|(channel(g)<<8)|channel(b);
}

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
    const int left=int(x)-(x<int(x)),top=int(y)-(y<int(y));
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
    const auto pixels=size_t(area.right-area.left)*(area.bottom-area.top);
    // A transparent colored pixel is never a bilinear result, so it can
    // represent a mixed block without an additional validity bitmap.
    constexpr Pixel mixed=1;
    constexpr int side=128;
    const int columns=source.width/side;
    std::vector<Pixel> flat;
    if(quality&&pixels>=512*1024&&columns) {
        flat.assign(columns*(source.height/side),mixed);
        size_t solid=0;
        for(int y=0;y+side<=source.height;y+=side) {
            if(stop.stop_requested()) return {};
            for(int x=0;x+side<=source.width;x+=side) {
                const auto color=source.row(y)[x];
                int i=0;
                while(i<side&&uniform_pixels(source.row(y+i)+x,side,color)) ++i;
                if(i==side) {
                    flat[(y/side)*columns+x/side]=color>>24?color:0;
                    ++solid;
                }
            }
        }
        if(solid*4<flat.size()) flat.clear();
    }
    if(!parallel_rows(area.top,area.bottom,pixels,stop,[&](int y) {
        double baseX{},baseY{};
        mapping.source_position(area.left,y,baseX,baseY);
        auto row=out->row(y)+area.left;
        const int width=area.right-area.left;
        int x=0;
        while(x<width) {
            int end=width;
            if(!flat.empty()&&x+16<=width) {
                end=x+16;
                // Affine coordinates are monotone along a row. Check both
                // ends including the full two-by-two sampling footprint.
                const double ax=baseX+x*stepX,bx=baseX+(end-1)*stepX;
                const double ay=baseY+x*stepY,by=baseY+(end-1)*stepY;
                const auto left=std::min(ax,bx),top=std::min(ay,by);
                const int col=int(left-.5)/side,r=int(top-.5)/side;
                if(left>=content.left+.5&&top>=content.top+.5&&col<columns&&r<source.height/side&&
                   std::max(ax,bx)<std::min<int>(content.right,(col+1)*side)-.5&&
                   std::max(ay,by)<std::min<int>(content.bottom,(r+1)*side)-.5) {
                    const auto color=flat[r*columns+col];
                    if(color!=mixed) {
                        if(color) std::fill_n(row+x,16,color);
                        x=end;
                        continue;
                    }
                }
            }
            for(;x<end;++x) {
                const double sx=baseX+x*stepX,sy=baseY+x*stepY;
                if(quality) {
                    // Outside the bilinear footprint the fresh VirtualAlloc pages are already clear.
                    if(sx>content.left-.5&&sx<content.right+.5&&sy>content.top-.5&&sy<content.bottom+.5)
                        row[x]=bilinear(source,sx-.5,sy-.5,nullptr,&content);
                }
                else if(sx>=content.left&&sx<content.right&&sy>=content.top&&sy<content.bottom)
                    row[x]=source.row(int(sy))[int(sx)];
            }
        }
    })) return {};
    content=area;
    return out;
}

// Preserve fractional sample order across decoder chunks. Integral weights allow
// exact SIMD partial sums. Round only after the entire footprint has arrived.
static WeightedPixel accumulate_area(WeightedPixel pixel,const Image& input,int origin,int first,int last,
                            const SampleSpan& rows,const SampleSpan& cols,bool integral,
                            const std::stop_token& stop) {
    if(integral) {
        const int w=cols.last-cols.first;
        while(first<last&&!stop.stop_requested()) {
            const int h=std::min(last-first,65536/w);
            const auto sums=box_sum(input,cols.first,first-origin,w,h,stop);
            pixel.weight+=w*h;
            pixel.alpha+=sums.a;
            pixel.channels[0]+=sums.b;
            pixel.channels[1]+=sums.g;
            pixel.channels[2]+=sums.r;
            first+=h;
        }
        return pixel;
    }
    // Vectorize channels, never successive samples. Keep the original order of
    // additions for fractional coverage, including across stripe boundaries.
    auto bg=_mm_loadu_pd(pixel.channels);
    auto ra=_mm_set_pd(pixel.alpha,pixel.channels[2]);
    double weight=pixel.weight;
    const auto add=[&](Pixel p,double amount) {
        const auto a=_mm_set1_pd((p>>24)*amount);
        const auto bytes=_mm_cvtsi32_si128(int((p&0xffffffu)|0x01000000u));
        const auto words=_mm_unpacklo_epi8(bytes,_mm_setzero_si128());
        const auto channels=_mm_unpacklo_epi16(words,_mm_setzero_si128());
        bg=_mm_add_pd(bg,_mm_mul_pd(_mm_cvtepi32_pd(channels),a));
        ra=_mm_add_pd(ra,_mm_mul_pd(_mm_cvtepi32_pd(_mm_srli_si128(channels,8)),a));
        weight+=amount;
    };
    const auto left=cols.weight(cols.first),right=cols.weight(cols.last-1);
    for(int iy=first;iy<last;++iy) {
        if((iy&63)==0&&stop.stop_requested()) return pixel;
        const auto wy=rows.weight(iy);
        const auto src=input.row(iy-origin);
        add(src[cols.first],left*wy);
        for(int ix=cols.first+1;ix<cols.last-1;++ix) add(src[ix],wy);
        if(cols.last>cols.first+1) add(src[cols.last-1],right*wy);
    }
    _mm_storeu_pd(pixel.channels,bg);
    pixel.channels[2]=_mm_cvtsd_f64(ra);
    pixel.alpha=_mm_cvtsd_f64(_mm_unpackhi_pd(ra,ra));
    pixel.weight=weight;
    return pixel;
}

static bool resize_rows(const Image& input,int height,int origin,Image& out,int begin,int end,
                        const std::stop_token& stop) {
    const int width=input.width;
    const auto pixels=std::max(input.count(),size_t(out.width)*(end-begin));
    // A scanline stripe can contain millions of source pixels but very few output rows.
    const auto run=[&](const auto& row) {
        if(end-begin<64) return parallel_rows<1>(begin,end,pixels,stop,row);
        return parallel_rows(begin,end,pixels,stop,row);
    };
    if(width==2*out.width&&height==2*out.height) {
        // Four equal weights. Preserve straight alpha by weighting
        // each channel before dividing by the total coverage.
        if(!run([&](int y) {
            const auto upper=input.row(2*y-origin),lower=input.row(2*y-origin+1);
            auto dest=out.row(y);
            for(int x=0;x<out.width;++x) {
                const auto a=upper[2*x],b=upper[2*x+1],c=lower[2*x],d=lower[2*x+1];
                if(a==b&&a==c&&a==d) {dest[x]=a>>24?a:0;continue;}
                const auto aa=a>>24,ab=b>>24,ac=c>>24,ad=d>>24;
                const auto total=aa+ab+ac+ad;
                Pixel result=((total+2)/4)<<24;
                if(result) for(unsigned shift=0;shift<24;shift+=8) {
                    const auto channel=[&](Pixel p){return (p>>shift)&255;};
                    const auto sum=channel(a)*aa+channel(b)*ab+channel(c)*ac+channel(d)*ad;
                    result|=((sum+total/2)/total)<<shift;
                }
                dest[x]=result;
            }
        })) return false;
        return true;
    }
    const bool integral=width%out.width==0&&height%out.height==0;
    if(integral) {
        const int w=width/out.width,h=height/out.height;
        if(w*h<=65536) {
            if(!run([&](int y) {
                auto dest=out.row(y);
                for(int x=0;x<out.width;++x) {
                    if((x&63)==0&&stop.stop_requested()) return;
                    dest[x]=box_average(input,x*w,y*h-origin,w,h,stop);
                }
            })) return false;
            return true;
        }
    }
    const double sx=double(width)/out.width,sy=double(height)/out.height;
    std::vector<SampleSpan> columns;
    columns.reserve(out.width);
    for(int x=0;x<out.width;++x) columns.emplace_back(x,sx,width);
    if(!run([&](int y) {
        const SampleSpan rows(y,sy,height);
        auto dest=out.row(y);
        for(int x=0;x<out.width;++x) {
            const auto& cols=columns[x];
            const auto pixel=accumulate_area({},input,origin,rows.first,rows.last,rows,cols,integral,stop);
            dest[x]=pixel.value();
        }
    })) return false;
    return true;
}

static int nearest_index(int index,int source,int target) {
    return int((2LL*index+1)*source/(2LL*target));
}

static std::vector<int> nearest_columns(int width,int target) {
    std::vector<int> columns(target);
    for(int x=0;x<target;++x) columns[x]=nearest_index(x,width,target);
    return columns;
}

static void nearest_row(const Pixel* source,Pixel* dest,const std::vector<int>& columns) {
    for(size_t x=0;x<columns.size();++x) dest[x]=source[columns[x]];
}

// One outstanding resize per decoder. The caller owns both buffers and must
// finish the previous job before reusing its source or changing job fields.
class StripeResize {
    const int height;
    Image& output;
    const std::stop_token& stop;
    const Image* source{};
    int origin{},begin{},end{};
    std::exception_ptr error;
    PTP_WORK work{};
    static void CALLBACK run(PTP_CALLBACK_INSTANCE,void* data,PTP_WORK) noexcept {
        auto& job=*static_cast<StripeResize*>(data);
        try {
            resize_rows(*job.source,job.height,job.origin,job.output,job.begin,job.end,job.stop);
        } catch(...) { job.error=std::current_exception(); }
        job.source=nullptr;
    }
public:
    StripeResize(bool overlap,int h,Image& out,const std::stop_token& token)
        :height(h),output(out),stop(token),work(overlap?CreateThreadpoolWork(run,this,nullptr):nullptr) {}
    StripeResize(const StripeResize&)=delete;
    StripeResize& operator=(const StripeResize&)=delete;
    ~StripeResize() {
        if(work) {
            WaitForThreadpoolWorkCallbacks(work,TRUE);
            CloseThreadpoolWork(work);
        }
    }
    bool submit(const Image& input,int first,int y,int last) {
        if(work&&y) {
            // If the pool was busy, do the unstarted job here instead of waiting.
            WaitForThreadpoolWorkCallbacks(work,TRUE);
            if(source) run(nullptr,this,nullptr);
            if(error) std::rethrow_exception(error);
        }
        if(stop.stop_requested()) return false;
        if(!work||last==output.height)
            return resize_rows(input,height,first,output,y,last,stop);
        source=&input;
        origin=first;
        begin=y;
        end=last;
        SubmitThreadpoolWork(work);
        return true;
    }
};

std::shared_ptr<Image> reduce_scanlines(int width,int height,SIZE target,const ScanlineReader& read,
                                        std::stop_token stop,bool quality) {
    if(stop.stop_requested()) return {};
    if(!size_valid(width,height)||!size_valid(target.cx,target.cy)||target.cx>width||target.cy>height)
        throw std::invalid_argument("Invalid scanline reduction");
    auto out=allocate(target.cx,target.cy);
    if(!quality) {
        const auto columns=nearest_columns(width,target.cx);
        auto stripe=allocate(width,std::min(height,2*1024*1024/width));
        int y=0;
        // Decode every row, including the tail after the last sampled pixel.
        for(int top=0;top<height;top+=stripe->height) {
            if(stop.stop_requested()) return {};
            const int count=std::min(stripe->height,height-top);
            read(top,count,stripe->row(0));
            while(y<target.cy) {
                if(stop.stop_requested()) return {};
                const int row=nearest_index(y,height,target.cy)-top;
                if(row>=count) break;
                nearest_row(stripe->row(row),out->row(y++),columns);
            }
        }
        return stop.stop_requested()?nullptr:out;
    }
    const double scale=double(height)/target.cy;
    // One output row can cover the whole image. Keep only its unrounded sums.
    const int capacity=2*1024*1024/width;
    if(scale>capacity) {
        auto stripe=allocate(width,capacity);
        const bool integral=width%target.cx==0&&height%target.cy==0;
        std::vector<WeightedPixel> sums(target.cx);
        int y=0;
        for(int top=0;top<height;top+=capacity) {
            if(stop.stop_requested()) return {};
            const int count=std::min(capacity,height-top);
            read(top,count,stripe->row(0));
            while(y<target.cy) {
                const SampleSpan span(y,scale,height);
                const int first=std::max(top,span.first),last=std::min(top+count,span.last);
                if(first>=last) break;
                const bool complete=last==span.last;
                if(!parallel_rows<1>(0,target.cx,size_t(last-first)*width,stop,[&](int x) {
                    const SampleSpan col(x,double(width)/target.cx,width);
                    const auto sum=accumulate_area(sums[x],*stripe,top,first,last,span,col,integral,stop);
                    if(complete) {
                        out->row(y)[x]=sum.value();
                        sums[x]={};
                    } else sums[x]=sum;
                })) return {};
                if(!complete) break;
                ++y;
            }
        }
        return out;
    }
    // Divide the same ~8 MiB budget between decoder and resampler. WIC stays
    // on the caller thread. Small stripes need enough rows to amortize dispatch.
    const bool overlap=height>capacity&&capacity/scale>=16&&GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)>=4;
    const int rows=int(capacity/scale)/(overlap?2:1);
    const int stripeHeight=std::min(height,int(std::ceil(rows*scale))+2);
    auto stripe=allocate(width,stripeHeight);
    auto prior=overlap?allocate(width,stripeHeight):stripe;
    StripeResize job(overlap,height,*out,stop);
    int previous=0,origin=0;
    for(int y=0;y<target.cy;y+=rows) {
        if(stop.stop_requested()) return {};
        const int end=std::min<int>(y+rows,target.cy);
        const int first=SampleSpan(y,scale,height).first;
        const int last=SampleSpan(end-1,scale,height).last;
        if(first>previous||first<previous-1||last-first>stripe->height)
            throw std::runtime_error("Invalid scanline bounds");
        if(first<previous) std::copy_n(prior->row(first-origin),width,stripe->row(0));
        if(last>previous) read(previous,last-previous,stripe->row(previous-first));
        if(!job.submit(*stripe,first,y,end)) return {};
        stripe.swap(prior);
        origin=first;
        previous=last;
    }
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
        for (int y = 0; y < out->height; ++y) {
            if(stop.stop_requested()) return {};
            std::memcpy(out->row(y), input.row(y + region.top) + region.left, out->stride());
        }
        return out;
    }
    if(op.kind==Kind::canvasSize) {
        auto out=allocate(op.width,op.height);
        copy_translated_pixels(input,*out,input.bounds(),canvas_offset(op,width,height),stop);
        return stop.stop_requested()?nullptr:out;
    }
    if (op.kind == Kind::resize) {
        if(stop.stop_requested()) return {};
        auto out = allocate(op.width, op.height);
        if(op.quality) return resize_rows(input,height,0,*out,0,op.height,stop)?out:nullptr;
        // Nearest neighbor: precompute the horizontal sampling map once.
        const auto columns=nearest_columns(width,op.width);
        for (int y = 0; y < op.height; ++y) {
            if(stop.stop_requested()) return {};
            nearest_row(input.row(nearest_index(y,height,op.height)),out->row(y),columns);
        }
        return out;
    }
    if(op.kind==Kind::rotate||op.kind==Kind::rotateCounterclockwise)
        return transpose_pixels(input,op.kind==Kind::rotate,op.kind==Kind::rotateCounterclockwise,stop);
    if(op.kind==Kind::flipX||op.kind==Kind::flipY||op.kind==Kind::rotate180)
        return mirror_pixels(input,input.bounds(),
            op.kind==Kind::rotate180?Mirror::both:op.kind==Kind::flipX?Mirror::horizontal:Mirror::vertical,stop);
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

std::shared_ptr<Image> mirror_pixels(const Image& source,RECT region,Mirror mirror,std::stop_token stop) {
    const auto shifted=mirror_bounds(region,source.width,source.height,mirror);
    auto result=allocate(source.width,source.height);
    const int length=region.right-region.left;
    for(int y=shifted.top;y<shifted.bottom;++y) {
        if(stop.stop_requested()) return {};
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

std::shared_ptr<Image> feather_mask(RECT bounds,RECT content,int radius,std::stop_token stop,
                                    const Image* source,const Selection* selection) {
    RECT region=content;
    InflateRect(&region,radius,radius);
    IntersectRect(&region,&region,&bounds);
    auto result=allocate(bounds.right,bounds.bottom);
    constexpr int block=128;
    const auto normalization=int64_t(radius+1)*(radius+1)*(radius+1)*(radius+1);
    // A rectangle is the outer product of two binary intervals. Round only after both passes.
    if(selection&&selection->mask.empty()) {
        const auto weights=[&](int size,int first,int last) {
            std::vector<int> values(size,0);
            feather_line(size,radius,[&](int i) {
                const auto p=std::clamp(i,0,size-1);
                return int(p>=first&&p<last);
            },[&](int i,int64_t value){values[i]=int(value);});
            return values;
        };
        const auto xs=weights(result->width,content.left,content.right);
        const auto ys=weights(result->height,content.top,content.bottom);
        for(int y=region.top;y<region.bottom;++y) {
            if(stop.stop_requested()) return {};
            auto row=result->row(y);
            const auto scale=int64_t(255)*ys[y];
            for(int x=region.left;x<region.right;++x) {
                const Pixel alpha=Pixel((scale*xs[x]+normalization/2)/normalization);
                row[x]=alpha?(alpha<<24)|0x00ffffffu:0;
            }
        }
        return result;
    }
    std::vector<int> horizontal(size_t(std::min(block,result->width))*(std::min(block,result->height)+2*radius));
    for(int top=region.top;top<region.bottom;top+=block) {
        const int height=std::min(block,int(region.bottom)-top);
        const int start=std::max(0,top-radius),end=std::min(result->height,top+height+radius);
        for(int left=region.left;left<region.right;left+=block) {
            if(stop.stop_requested()) return {};
            const int width=std::min(block,int(region.right)-left);
            for(int y=start;y<end;++y) {
                const auto input=source?source->row(y):nullptr;
                const auto sums=horizontal.data()+size_t(y-start)*width;
                if(selection&&(y<content.top||y>=content.bottom)) {
                    std::fill_n(sums,width,0);
                    continue;
                }
                const auto binary=selection?selection->mask_row(content.left,y):nullptr;
                feather_line(width,radius,[&](int i) {
                    const int x=std::clamp(left+i,0,result->width-1);
                    return input?int(input[x]>>24):x>=content.left&&x<content.right&&binary[x-content.left]?255:0;
                },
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

void RecoveryRead::preserve(const Image& image,RECT area) {
    if(cancelled) return;
    std::lock_guard lock(mutex);
    try {
        // Limit temporary pixel storage even for an unusually slow disk.
        if(protectedLayer!=&image||original.bytes()>=16u*1024*1024) cancelled=true;
        else original.remember(image,area);
    } catch(const std::bad_alloc&) {
        cancelled=true;
    }
}

void Patch::remember(const Image& image, RECT region) {
    if(region.left>=lastCaptured_.left&&region.top>=lastCaptured_.top&&
       region.right<=lastCaptured_.right&&region.bottom<=lastCaptured_.bottom) return;
    const int side=1<<shift_,mask=side-1;
    const RECT covered{region.left&~mask,region.top&~mask,(region.right+mask)&~mask,(region.bottom+mask)&~mask};
    for(int y=covered.top;y<covered.bottom;y+=side) {
        for(int x=covered.left;x<covered.right;x+=side) {
            const int index=tile_index(x,y);
            if (tiles_.contains(index)) continue;
            const int width = std::min(side, image.width - x);
            const int height = std::min(side, image.height - y);
            const auto count=size_t(width)*height;
            Tile tile{{x,y,x+width,y+height},std::make_unique_for_overwrite<Pixel[]>(count)};
            if(auto writer=writer_.lock()) writer->preserve(image,tile.area);
            for (int i = 0; i < height; ++i)
                std::memcpy(tile.data.get()+size_t(i)*width,image.row(y+i)+x,size_t(width)*sizeof(Pixel));
            tiles_.emplace(index, std::move(tile));
            bytes_+=count*sizeof(Pixel);
        }
    }
    lastCaptured_=covered;
}

const Pixel* Patch::original_row(const Image& image,int x,int y) const {
    const int index=tile_index(x,y);
    const auto found=tiles_.find(index);
    if(found==tiles_.end()) return image.row(y)+x;
    const auto& tile=found->second;
    return tile.data.get()+size_t(y-tile.area.top)*(tile.area.right-tile.area.left)+x-tile.area.left;
}

bool StrokeCoverage::repeated(POINT a,POINT b,int startWidth,int endWidth) {
    // Sample positions are directional. Reversing a segment can round edge
    // samples differently, and a pressure change can widen the same path.
    const Segment key{a.x,a.y,b.x,b.y,startWidth,endWidth};
    if(std::find(recent_.begin(),recent_.end(),key)!=recent_.end()) return true;
    recent_[next_++%recent_.size()]=key;
    return false;
}

StrokeCoverage::Tile& StrokeCoverage::tile(int x,int y) {
    return tiles_[(y/side)*(maxSide/side)+x/side];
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

static Pixel stroke_pixel(Pixel original,Pixel color,unsigned weight,bool paintOver,bool keepAlpha) {
    if(keepAlpha) {
        if(!(original>>24)) return original;
        // Source-atop in straight alpha. Paint opacity changes RGB only.
        const unsigned t=((color>>24)*weight+127)/255;
        const Pixel rgb=mix_pixels(original|0xff000000u,color|0xff000000u,t);
        return (original&0xff000000u)|(rgb&0xffffffu);
    }
    if(!paintOver) return mix_pixels(original,color,weight);
    const unsigned alpha=((color>>24)*weight+128)/256;
    if(!alpha) return original;
    if(alpha==255||!(original>>24)) return (alpha<<24)|(color&0xffffffu);
    const unsigned back=(original>>24)*(255-alpha),front=alpha*255,total=front+back;
    Pixel result=((total+127)/255)<<24;
    if(!((color^original)&0xffffffu)) return result|(color&0xffffffu);
    if((original>>24)==255) {
        // The common factor 255 cancels. Round two channels independently
        // in 16-bit lanes, using the exact division by 255 for sums <= 65025.
        constexpr unsigned lanes=0x00ff00ffu;
        const auto rb=(original&lanes)*(255-alpha)+(color&lanes)*alpha+0x00800080u;
        const auto g=(((original>>8)&255)*(255-alpha)+((color>>8)&255)*alpha+127)/255;
        return result|((rb+((rb>>8)&lanes))>>8&lanes)|(g<<8);
    }
    for(unsigned shift=0;shift<24;shift+=8)
        result|=((((color>>shift)&255)*front+((original>>shift)&255)*back+total/2)/total)<<shift;
    return result;
}

// Compare matching points just outside the dab. Keep the correction fixed for the
// entire stroke so overlapping segments cannot feed the repair back into itself.
static std::array<int,3> heal_offset(const Image& reference,const Operation& op) {
    const int r=(op.brush+1)/2+1;
    std::array<int,3> delta{};
    int total=0;
    const auto bounds=reference.bounds();
    for(int i=0;i<24;++i) {
        const double angle=i*(6.283185307179586/24);
        const LONG x=std::lround(r*std::cos(angle)),y=std::lround(r*std::sin(angle));
        POINT a{op.cloneSource.x+x,op.cloneSource.y+y},b{op.points.front().x+x,op.points.front().y+y};
        if(!PtInRect(&bounds,a)||!PtInRect(&bounds,b)) continue;
        const Pixel from=reference.row(a.y)[a.x],to=reference.row(b.y)[b.x];
        const int weight=std::min(from,to)>>24;
        for(int k=0;k<3;++k)
            delta[k]+=weight*(int((to>>(8*k))&255)-int((from>>(8*k))&255));
        total+=weight;
    }
    if(total) for(auto& d:delta) d=(d+(d<0?-total:total)/2)/total;
    return delta;
}

// Four constant-radius round samples, in the same arithmetic order as the
// scalar coverage calculation. Only the valid lanes are consumed at row ends.
static unsigned soft_samples(float column,float row,float dx,float dy,float inverseLength,
                             float outerSquared,float inverseFade,__m128i ignored) {
    const auto x=_mm_add_ps(_mm_set1_ps(column),_mm_setr_ps(0,1,2,3));
    const auto dot=_mm_add_ps(_mm_mul_ps(x,_mm_set1_ps(dx)),_mm_set1_ps(row*dy));
    const auto unit=[](__m128 v){return _mm_min_ps(_mm_set1_ps(1),_mm_max_ps(_mm_setzero_ps(),v));};
    const auto t=unit(_mm_mul_ps(dot,_mm_set1_ps(inverseLength)));
    const auto u=_mm_sub_ps(x,_mm_mul_ps(t,_mm_set1_ps(dx)));
    const auto v=_mm_sub_ps(_mm_set1_ps(row),_mm_mul_ps(t,_mm_set1_ps(dy)));
    const auto d=_mm_sub_ps(_mm_sub_ps(_mm_set1_ps(outerSquared),_mm_mul_ps(u,u)),_mm_mul_ps(v,v));
    const auto f=unit(_mm_mul_ps(d,_mm_set1_ps(inverseFade)));
    const auto a=_mm_mul_ps(_mm_mul_ps(f,f),_mm_sub_ps(_mm_set1_ps(3),_mm_add_ps(f,f)));
    const auto values=_mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(a,_mm_set1_ps(255)),_mm_set1_ps(.5f)));
    // The scalar path leaves coverage untouched when the weight rounds to
    // zero. Discard those samples before combining with any prior stroke.
    const auto visible=_mm_and_si128(values,_mm_cmpgt_epi32(values,ignored));
    const auto words=_mm_packs_epi32(visible,visible);
    return unsigned(_mm_cvtsi128_si32(_mm_packus_epi16(words,words)));
}

// Build only repeated displacements. Clipping and selection stay local to
// the destination. Large patterns have independent rows for the worker pool.
const uint8_t* StrokeCoverage::soft_pattern(int dx,int dy,int width,int height,float bias,float inverseLength,
                                            float outerSquared,float inverseFade,unsigned ignored) {
    for(auto& p:patterns_) {
        if(p.dx!=dx||p.dy!=dy||p.width!=width||p.height!=height) continue;
        if(!p.samples) {
            const size_t count=size_t(width)*height;
            std::unique_ptr<uint8_t[]> bytes(new(std::nothrow) uint8_t[count]);
            if(!bytes) return nullptr;
            const int pad=(height-std::abs(dy)-1)/2;
            const auto skip=_mm_set1_epi32(int(ignored));
            parallel_rows<4,4>(0,height,count,{},[&](int y) {
                auto* row=bytes.get()+size_t(y)*width;
                const float offset=float(y-pad+std::min(0,dy))-bias;
                for(int x=0;x<width;x+=4) {
                    const auto values=soft_samples(float(x-pad+std::min(0,dx))-bias,offset,
                        float(dx),float(dy),inverseLength,outerSquared,inverseFade,skip);
                    std::memcpy(row+x,&values,4);
                }
            });
            p.samples=std::move(bytes);
        }
        return p.samples.get();
    }
    patterns_[nextPattern_++%patterns_.size()]={dx,dy,width,height,{}};
    return nullptr;
}

// Classify four pixel centres with the same arithmetic and
// thresholds as the scalar nib test. Mixed groups still use all 16 samples.
enum class BrushBlock { outside,inside,edge };
static BrushBlock brush_block(float x,float y,float tx,float ty,float inverseLength,
                              float radius,float delta,float slope,bool nested,
                              bool angled,float aspect,float margin,float last=3.f) {
    const auto splat=[](float v){return _mm_set1_ps(v);};
    auto u=_mm_add_ps(splat(x),_mm_setr_ps(0,1,2,last)),v=splat(y);
    if(angled) {
        v=_mm_mul_ps(_mm_add_ps(_mm_mul_ps(splat(.6f),u),splat(.8f*y)),splat(aspect));
        u=_mm_sub_ps(_mm_mul_ps(splat(.8f),u),splat(.6f*y));
    }
    const auto vx=splat(tx),vy=splat(ty);
    auto t=splat(delta>0?1.f:0.f);
    if(!nested||delta==0) {
        auto dot=_mm_add_ps(_mm_mul_ps(u,vx),_mm_mul_ps(v,vy));
        if(delta!=0) {
            const auto cross=_mm_sub_ps(_mm_mul_ps(u,vy),_mm_mul_ps(v,vx));
            dot=_mm_add_ps(dot,_mm_mul_ps(splat(slope),_mm_andnot_ps(splat(-0.f),cross)));
        }
        t=_mm_min_ps(splat(1),_mm_max_ps(splat(0),_mm_mul_ps(dot,splat(inverseLength))));
    }
    const auto r=_mm_add_ps(splat(radius),_mm_mul_ps(t,splat(delta)));
    u=_mm_sub_ps(u,_mm_mul_ps(t,vx));
    v=_mm_sub_ps(v,_mm_mul_ps(t,vy));
    const auto distance=_mm_add_ps(_mm_mul_ps(u,u),_mm_mul_ps(v,v));
    const auto outer=_mm_add_ps(r,splat(margin)),inner=_mm_sub_ps(r,splat(margin));
    if(_mm_movemask_ps(_mm_cmpgt_ps(distance,_mm_mul_ps(outer,outer)))==15) return BrushBlock::outside;
    if(_mm_movemask_ps(_mm_and_ps(_mm_cmpge_ps(inner,splat(0)),
                                  _mm_cmple_ps(distance,_mm_mul_ps(inner,inner))))==15)
        return BrushBlock::inside;
    return BrushBlock::edge;
}

// Spans are clipped to both the selection and the coverage tile.
// Read the tail from the end so an unaligned span never crosses its row.
enum class MaskSpan { empty,full,mixed };
static MaskSpan mask_span(const uint8_t* mask,int length) {
    if(length<16) return MaskSpan::mixed;
    const auto* last=mask+length-16;
    auto any=_mm_setzero_si128(),all=_mm_set1_epi8(-1);
    for(;;) {
        const auto outside=_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(mask)),
                                          _mm_setzero_si128());
        any=_mm_or_si128(any,outside);
        all=_mm_and_si128(all,outside);
        if(mask==last) break;
        mask=std::min(mask+16,last);
    }
    if(!_mm_movemask_epi8(any)) return MaskSpan::full;
    return _mm_movemask_epi8(all)==0xffff?MaskSpan::empty:MaskSpan::mixed;
}

// Called only on spans of at least 16 bytes. Overlap the final load
// with its predecessor so it stays inside the current coverage tile.
static bool fully_covered(const uint8_t* amounts,int length) {
    const auto full=_mm_set1_epi8(-1);
    const auto* last=amounts+length-16;
    auto combined=_mm_loadu_si128(reinterpret_cast<const __m128i*>(last));
    for(;amounts<last;amounts+=16)
        combined=_mm_and_si128(combined,_mm_loadu_si128(reinterpret_cast<const __m128i*>(amounts)));
    return _mm_movemask_epi8(_mm_cmpeq_epi8(combined,full))==0xffff;
}

// A cached span can only contribute where coverage strictly increases.
static bool covered_pattern(const uint8_t* previous,const uint8_t* samples,int length) {
    const int last=length-16;
    for(int i=0;;i=std::min(last,i+16)) {
        const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(previous+i));
        const auto b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(samples+i));
        if(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_max_epu8(a,b),a))!=0xffff) return false;
        if(i==last) return true;
    }
}

static RECT feathered_stroke(Image& image,POINT a,POINT b,const Operation& op,RECT clip,Patch* undo,
                             const Selection* selection,const StrokeSource& source,unsigned strength) {
    const int diameter=op.brush;
    const bool paintOver=!source.mask&&op.kind==Kind::stroke;
    const bool variable=!op.diameters.empty();
    const auto index=source.sampleIndex;
    const int startWidth=variable?op.diameters.at(index?index-1:0):diameter;
    const int endWidth=variable?op.diameters.at(index):diameter;
    // With constant pigment and no texture, adding the same coverage to
    // the stroke again cannot increase it. Keep the sample in the recipe.
    if(!source.image&&!op.grain&&!op.pickup&&!op.heal&&!op.keepAlpha&&
       source.coverage->repeated(a,b,startWidth,endWidth)) return {};
    const float startRadius=startWidth*.5f,endRadius=endWidth*.5f;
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
    const bool hard=outerSquared==inner*inner;
    const float inverseFade=hard?0.f:1.f/(outerSquared-inner*inner);
    const bool softRound=paintOver&&!aa&&!hard&&!angled&&delta==0&&!op.keepAlpha&&!op.grain&&
        !op.pickup&&!source.image&&diameter>=16;
    const bool blocks=aa&&diameter>=16&&paintOver&&!op.keepAlpha&&!op.grain&&
        !op.pickup&&!source.image;
    // A long stroke on a flat layer repeats the same 256 blends.
    // Build the table lazily for the first uniform run of this segment.
    Pixel palette[256],baseColor=0;
    bool paletteReady=false;
    // (strength * amount + 127) / 255 is zero through floor(127 / strength).
    const unsigned threshold=softRound&&strength<128?127/strength:0;
    const auto ignored=_mm_set1_epi32(int(threshold));
    const bool cacheBlend=softRound&&
        (std::abs(dx)+std::abs(dy)+diameter)*diameter>=16384.f;
    const bool wideSpan=blocks&&std::abs(dx)<=65536&&std::abs(dy)<=65536&&
        (delta==0||4*delta*delta<=lengthSquared);
    // The subpixel grid rotates with the tip, not with each sampled pixel.
    __m128 gridX[4],gridY[4];
    if(aa) {
        const auto ox=_mm_setr_ps(-.375f,-.125f,.125f,.375f);
        for(int j=0;j<4;++j) {
            const float oy=(j-1.5f)*.25f;
            gridX[j]=angled?_mm_sub_ps(_mm_mul_ps(ox,_mm_set1_ps(.8f)),_mm_set1_ps(.6f*oy)):ox;
            gridY[j]=angled?_mm_mul_ps(_mm_add_ps(_mm_mul_ps(ox,_mm_set1_ps(.6f)),
                _mm_set1_ps(.8f*oy)),_mm_set1_ps(aspect)):_mm_set1_ps(oy);
        }
    }
    if(op.heal&&!source.coverage->healOffset)
        source.coverage->healOffset=heal_offset(*source.image,op);
    const int top=std::max(int(clip.top),int(std::ceil(std::min(startY,startY+dy)-extent)));
    const int bottom=std::min(int(clip.bottom),int(std::floor(std::max(startY,startY+dy)+extent))+1);
    const bool masked=selection&&!selection->mask.empty();
    const uint8_t* pattern=nullptr;
    int pitch=0,originX=0,originY=0;
    if(softRound&&!variable&&diameter<=224&&top<bottom&&
       std::min(std::abs(dx),std::abs(dy))<=diameter&&
       std::max(std::abs(dx),std::abs(dy))<=maxSide) {
        const int pad=diameter/2+1;
        const int height=std::abs(int(dy))+2*pad+1;
        // Three extra bytes permit a four-byte fetch at the final pixel.
        pitch=(std::abs(int(dx))+2*pad+1+3+3)&~3;
        originX=std::min(a.x,b.x)-pad;
        originY=std::min(a.y,b.y)-pad;
        // Limit each of the eight stamps to 768 KiB. Avoid building large
        // stamps if clipping would discard most of the sampled rectangle.
        const int visible=std::max(0,std::min<int>(originX+pitch,clip.right)-std::max<int>(originX,clip.left));
        const int bytes=pitch*height;
        if(visible&&bytes<=768*1024&&(bytes<=65536||visible*(bottom-top)>=bytes/2))
            pattern=source.coverage->soft_pattern(int(dx),int(dy),pitch,height,bias,inverseLength,
                                                   outerSquared,inverseFade,threshold);
    }
    // Adjacent scanlines revisit the same columns. Map nodes keep their
    // addresses across rehashes. Never retain pointers beyond this segment.
    constexpr int side=StrokeCoverage::side;
    struct Column {
        StrokeCoverage::Tile* tile;
        const Pixel* original;
    };
    Column columns[maxSide/side];
    uint16_t tileRows[maxSide/side]{};
    const bool sameGrid=undo&&undo->row_remaining(0)==side;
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
        const auto* sampleRow=pattern?pattern+(y-originY)*pitch:nullptr;
        for(int x=left;x<right;) {
            const int sourceX=x+source.offset.x;
            int length=std::min(right-x,undo?undo->row_remaining(x):side-x%side);
            if(source.snapshot) length=std::min(length,source.snapshot->row_remaining(sourceX));
            const int end=x+length;
            const auto span=selected?mask_span(selected+(x-left),length):MaskSpan::full;
            if(span==MaskSpan::empty) {
                x=end;
                continue;
            }
            const bool inside=span==MaskSpan::full;
            auto& cachedColumn=columns[x/side];
            if(tileRows[x/side]!=y/side+1) {
                tileRows[x/side]=uint16_t(y/side+1);
                cachedColumn={&source.coverage->tile(x,y),nullptr};
            }
            auto& tile=*cachedColumn.tile;
            const int offset=(y%side)*side+x%side;
            const auto previous=tile.amount+offset;
            // A fully covered part of this stroke cannot gain any more paint.
            if(length>=16&&previous[0]==255&&previous[length-1]==255&&
               fully_covered(previous,length)) {
                x=end;
                continue;
            }
            const Pixel* sampled=nullptr;
            const Pixel* original=nullptr;
            bool changed=false;
            const auto begin_span=[&] {
                if(sameGrid) {
                    const int left=x-x%side;
                    if(!cachedColumn.original) {
                        undo->remember(image,{x,y,end,y+1});
                        cachedColumn.original=undo->original_row(image,left,y-y%side);
                    }
                    original=cachedColumn.original+(y%side)*std::min(side,image.width-left)+x%side;
                } else if(undo) {
                    undo->remember(image,{x,y,end,y+1});
                    original=undo->original_row(image,x,y);
                } else if(source.originalDestination) original=source.originalDestination->row(y)+x;
                if(source.image)
                    sampled=source.snapshot?source.snapshot->original_row(*source.image,sourceX,sourceY):
                        source.image->row(sourceY)+sourceX;
                const RECT change{x,y,end,y+1};
                if(source.damage) source.damage->include(change);
                UnionRect(&dirty,&dirty,&change);
                changed=true;
            };
            if(softRound&&inside) {
                const auto* samplesAt=sampleRow?sampleRow+(x-originX):nullptr;
                if(samplesAt&&length>=16&&covered_pattern(previous,samplesAt,length)) {
                    x=end;
                    continue;
                }
                bool flat=false;
                const auto prepare=[&] {
                    begin_span();
                    if(!cacheBlend||length<16) return;
                    const Pixel base=original?*original:source.initialDestination;
                    flat=(!paletteReady||base==baseColor)&&(!original||uniform_pixels(original,length,base));
                    if(flat&&!paletteReady) {
                        baseColor=base;
                        palette[0]=base;
                        for(unsigned n=1;n<256;++n)
                            palette[n]=stroke_pixel(base,first,(strength*n+127)/255,true,false);
                        paletteReady=true;
                    }
                };
                for(int i=0;i<length;i+=4) {
                    unsigned samples;
                    if(samplesAt) std::memcpy(&samples,samplesAt+i,4);
                    else samples=soft_samples(x+i-startX,rowY,tx,ty,inverseLength,outerSquared,inverseFade,ignored);
                    if(!samples) continue;
                    if(cacheBlend&&length-i>=4) {
                        // Keep the maximum coverage of this stroke at each pixel.
                        unsigned prior;
                        std::memcpy(&prior,previous+i,4);
                        const auto merged=_mm_max_epu8(_mm_cvtsi32_si128(int(prior)),_mm_cvtsi32_si128(int(samples)));
                        samples=unsigned(_mm_cvtsi128_si32(merged));
                        if(samples==prior) continue;
                        if(!changed) prepare();
                        std::memcpy(previous+i,&samples,4);
                        if(flat) {
                            for(int j=0;j<4;++j) dest[x+i+j]=palette[uint8_t(samples>>(8*j))];
                        } else {
                            const auto base=original?_mm_loadu_si128(reinterpret_cast<const __m128i*>(original+i)):
                                _mm_set1_epi32(int(source.initialDestination));
                            _mm_storeu_si128(reinterpret_cast<__m128i*>(dest+x+i),
                                             soft_over_four(base,first,strength,samples));
                        }
                        continue;
                    }
                    for(int k=i;samples&&k<length;++k,samples>>=8) {
                        const auto amount=uint8_t(samples);
                        if(amount<=previous[k]) continue;
                        const unsigned weight=(strength*amount+127)/255;
                        if(!weight) continue;
                        if(!changed) prepare();
                        previous[k]=amount;
                        dest[x+k]=flat?palette[amount]:
                            stroke_pixel(original?original[k]:source.initialDestination,first,weight,true,false);
                    }
                }
                x=end;
                continue;
            }
            const auto paint_span=[&](int px,int count) {
                if(!changed) begin_span();
                std::memset(previous+(px-x),255,count);
                const auto* prior=original?original+(px-x):nullptr;
                if((strength==256&&(first>>24)==255)||!prior||uniform_pixels(prior,count,*prior)) {
                    const Pixel value=stroke_pixel(prior?*prior:source.initialDestination,first,strength,true,false);
                    std::fill_n(dest+px,count,value);
                } else for(int j=0;j<count;++j)
                    dest[px+j]=stroke_pixel(prior[j],first,strength,true,false);
            };
            // A linearly tapered swept nib is convex. If both ends are safely
            // inside, every pixel between them is covered too. Limit the
            // coordinate range and leave extra room for float rounding.
            if(wideSpan&&inside&&length>=16&&
               brush_block(x-startX,rowY,tx,ty,inverseLength,startRadius,delta,slope,nested,
                           angled,aspect,margin+1.f,float(length-1))==BrushBlock::inside) {
                paint_span(x,length);
                x=end;
                continue;
            }
            for(int px=x;px<end;++px) {
                if(blocks&&inside&&end-px>=4&&((px-x)&3)==0) {
                    auto* amounts=previous+(px-x);
                    uint32_t covered;
                    std::memcpy(&covered,amounts,sizeof(covered));
                    if(covered==0xffffffffu) {
                        px+=3;
                        continue;
                    }
                    const auto block=brush_block(px-startX,rowY,tx,ty,inverseLength,
                                                 startRadius,delta,slope,nested,angled,aspect,margin);
                    if(block!=BrushBlock::edge) {
                        if(block==BrushBlock::inside) paint_span(px,4);
                        px+=3;
                        continue;
                    }
                }
                if(previous[px-x]==255||(selected&&!selected[px-left])) continue;
                if(op.keepAlpha&&!(dest[px]>>24)) continue;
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
                        // Four horizontal samples per SSE2 vector. Preserve the scalar
                        // evaluation order so a sample exactly on the edge stays inside.
                        const auto vx=_mm_set1_ps(tx),vy=_mm_set1_ps(ty);
                        for(int j=0;j<4;++j) {
                            const auto sx=_mm_add_ps(_mm_set1_ps(column),gridX[j]),sy=_mm_add_ps(_mm_set1_ps(tipY),gridY[j]);
                            auto q=_mm_set1_ps(delta>0?1.f:0.f);
                            if(!nested) {
                                const auto dot=_mm_add_ps(_mm_mul_ps(sx,vx),_mm_mul_ps(sy,vy));
                                q=_mm_div_ps(_mm_add_ps(dot,_mm_set1_ps(startRadius*delta)),_mm_set1_ps(lengthSquared-delta*delta));
                                q=_mm_min_ps(_mm_set1_ps(1.f),_mm_max_ps(_mm_setzero_ps(),q));
                            }
                            const auto w=_mm_add_ps(_mm_set1_ps(startRadius),_mm_mul_ps(q,_mm_set1_ps(delta)));
                            const auto xx=_mm_sub_ps(sx,_mm_mul_ps(q,vx)),yy=_mm_sub_ps(sy,_mm_mul_ps(q,vy));
                            const auto d2=_mm_add_ps(_mm_mul_ps(xx,xx),_mm_mul_ps(yy,yy));
                            bits|=unsigned(_mm_movemask_ps(_mm_cmple_ps(d2,_mm_mul_ps(w,w))))<<(j*4);
                        }
                        if(!bits) continue;
                        if(!tile.edges) tile.edges=std::make_unique<uint16_t[]>(side*side);
                        auto& edge=tile.edges[offset+(px-x)];
                        if(!op.grain&&(edge&bits)==bits) continue;
                        edge|=uint16_t(bits);
                        amount=uint8_t((std::popcount(unsigned(edge))*255+8)/16);
                    }
                } else {
                float fade;
                if(hard&&delta==0) fade=u*u+v*v<=outerSquared?1.f:0.f;
                else if(delta==0) fade=std::clamp((outerSquared-u*u-v*v)*inverseFade,0.f,1.f);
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
                if(!changed) begin_span();
                previous[px-x]=amount;
                const Pixel prior=original?original[px-x]:source.initialDestination;
                if(op.heal) {
                    const Pixel sample=sampled[px-x];
                    if(!(sample>>24)) continue;
                    const bool empty=!(prior>>24);
                    if(empty) {
                        if(!op.cloneMerged) continue;
                        // A new retouch layer must not increase the composite alpha at soft edges.
                        const Pixel under=source.snapshot?*source.snapshot->original_row(*source.image,px,y):
                            source.image->row(y)[px];
                        if((under>>24)!=255) continue;
                    }
                    Pixel corrected=sample&0xff000000u;
                    for(int k=0;k<3;++k) {
                        const int c=int((sample>>(8*k))&255)+(*source.coverage->healOffset)[k];
                        corrected|=Pixel(std::clamp(c,0,255))<<(8*k);
                    }
                    dest[px]=stroke_pixel(prior,corrected,weight,empty,!empty);
                    continue;
                }
                dest[px]=stroke_pixel(prior,
                    sampled?sampled[px-x]:first==last?first:mix_pixels(first,last,unsigned(t*256)),weight,paintOver,op.keepAlpha);
            }
            x=end;
        }
    }
    return dirty;
}

RECT stroke(Image& image, POINT a, POINT b, const Operation& op, RECT clip, Patch* undo,
            const Selection* selection,StrokeSource source) {
    if(!op.strength) return {};
    // Callers may supply a canvas-sized clip for a compact selection.
    const auto bounds=image.bounds();
    if(!IntersectRect(&clip,&clip,&bounds)||
       (selection&&!IntersectRect(&clip,&clip,&selection->bounds))) return {};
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
                int length=source.snapshot?std::min(right-x,source.snapshot->row_remaining(sourceX)):right-x;
                const auto original=source.snapshot?source.snapshot->original_row(*source.image,sourceX,sourceY):
                    source.image->row(sourceY)+sourceX;
                if(blend==256) {
                    if(!selected) std::copy_n(original,length,row+x);
                    else for(int i=0;i<length;++i) if(selected[x-left+i]) row[x+i]=original[i];
                } else {
                    // When the active layer starts empty, the window can undo
                    // by removing the new raster and doesn't need pixel tiles.
                    const auto destination=undo?undo->original_row(image,x,y):nullptr;
                    if(destination) length=std::min(length,undo->row_remaining(x));
                    for(int i=0;i<length;++i) if(!selected||selected[x-left+i])
                        row[x+i]=mix_pixels(destination?destination[i]:0u,original[i],blend);
                }
                x+=length;
            }
        } else if(blended_brush(op)) {
            const auto selected=masked?selection->mask_row(left,y):nullptr;
            const bool paintOver=!source.mask&&op.kind==Kind::stroke;
            for(int x=left;x<right;) {
                const int length=undo?std::min(right-x,undo->row_remaining(x)):right-x;
                const auto original=undo?undo->original_row(image,x,y):
                    source.originalDestination?source.originalDestination->row(y)+x:nullptr;
                for(int i=0;i<length;++i) if(!selected||selected[x-left+i])
                    row[x+i]=stroke_pixel(original?original[i]:source.initialDestination,color,blend,paintOver,op.keepAlpha);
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
        if(source.damage) source.damage->include(area);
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
            if(source.damage) source.damage->include({left,y,right,y+1});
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
            if(source.damage) source.damage->include(dab);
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
