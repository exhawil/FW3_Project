#include "document.hpp"
#include "draw.hpp"
#include "raster_simd.hpp"
#include "raster_rows.hpp"
#include "selection.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <numbers>
#include <numeric>
#include <optional>
#include <stdexcept>

namespace edit {
namespace {
constexpr std::wstring_view baseName = L"배경";
constexpr std::wstring_view modes[] = {L"normal",L"multiply",L"screen",L"overlay",
    L"darken",L"lighten",L"difference",L"exclusion",L"hard-light",L"additive",L"color-dodge",L"color-burn",
    L"soft-light",L"subtract",L"divide"};
static_assert(std::size(modes)==unsigned(Blend::count));
constexpr std::wstring_view alignments[]{L"left",L"horizontal-center",L"right",L"top",L"vertical-center",L"bottom",L"center"};
static_assert(std::size(alignments)==unsigned(LayerAlign::count));

int number(std::wstring_view text, int maximum) {
    if (text.empty()) throw std::invalid_argument("Expected digits");
    int value = 0;
    for (const auto c : text) {
        if (c < L'0' || c > L'9' || (value = value*10+c-L'0') > maximum)
            throw std::invalid_argument("Layer value out of range");
    }
    return value;
}

Blend mode_of(std::wstring_view text) {
    const auto mode = std::find(std::begin(modes),std::end(modes),text);
    if (mode == std::end(modes)) throw std::invalid_argument("Unknown layer blend mode");
    return Blend(mode-std::begin(modes));
}

std::wstring valid_name(std::wstring_view name) {
    if (name.empty() || name.size() > layerNameLimit ||
        std::any_of(name.begin(),name.end(),[](wchar_t c) { return c < 32; }))
        throw std::invalid_argument("Invalid layer name");
    return std::wstring(name);
}

unsigned color_dodge(unsigned s,unsigned d) {
    const auto denominator=std::max(1u,255-s);
    return std::min(255u,(d*255+denominator/2)/denominator);
}

// Compute only on the first use of soft light. Both compositors use exactly
// the same rounded values, without a square root per pixel or an embedded LUT.
struct SoftLight {
    uint8_t channel[256][256];
    SoftLight() {
        for(unsigned d=0;d<256;++d) {
            const double b=d/255.;
            const double curve=b<=.25?((16*b-12)*b+4)*b:std::sqrt(b);
            for(unsigned s=0;s<256;++s) {
                const double delta=s<128?b*(1-b):curve-b;
                channel[s][d]=uint8_t(d+(2.*s-255)*delta+.5);
            }
        }
    }
};
const SoftLight& soft_light() {
    static const SoftLight table;
    return table;
}

unsigned channel_blend(unsigned s,unsigned d,Blend mode) {
    switch (mode) {
    case Blend::normal: return s;
    case Blend::multiply: return (s*d+127)/255;
    case Blend::screen: return 255-((255-s)*(255-d)+127)/255;
    case Blend::hardLight: std::swap(s,d); [[fallthrough]];
    case Blend::overlay: return d < 128 ? (2*s*d+127)/255 : 255-(2*(255-s)*(255-d)+127)/255;
    case Blend::darken: return std::min(s,d);
    case Blend::lighten: return std::max(s,d);
    case Blend::difference: return s>=d?s-d:d-s;
    case Blend::exclusion: return s+d-(2*s*d+127)/255;
    case Blend::additive: return std::min(255u,s+d);
    case Blend::colorDodge: return color_dodge(s,d);
    case Blend::colorBurn: return 255-color_dodge(255-s,255-d);
    case Blend::softLight: return soft_light().channel[s][d];
    case Blend::subtract: return d>s?d-s:0;
    case Blend::divide: return color_dodge(255-s,d);
    case Blend::count: break;
    }
    return s;
}

Pixel over(Pixel destination,Pixel source,unsigned opacity,Blend mode) {
    const unsigned sa = ((source>>24)*opacity+50)/100;
    if (!sa) return destination;
    if (mode == Blend::normal && sa == 255) return source;
    const unsigned da = destination>>24;
    if (!da) return (source&0xffffffu)|(sa<<24);
    const unsigned remaining = 255-sa;
    if(da==255) {
        // With an opaque backdrop, straight RGB can use a constant denominator.
        Pixel output=0xff000000u;
        for(unsigned bit=0;bit<24;bit+=8) {
            const unsigned s=(source>>bit)&255, d=(destination>>bit)&255;
            const unsigned mixed=channel_blend(s,d,mode)*sa+d*remaining;
            output|=((mixed+127)/255)<<bit;
        }
        return output;
    }
    const unsigned srcOnly=sa*(255-da), overlap=sa*da, dstOnly=da*remaining;
    const unsigned a=srcOnly+overlap+dstOnly;
    Pixel output = ((a+127)/255)<<24;
    for (unsigned bit = 0; bit < 24; bit += 8) {
        const unsigned s = (source>>bit)&255, d = (destination>>bit)&255;
        const unsigned mixed=s*srcOnly+channel_blend(s,d,mode)*overlap+d*dstOnly;
        output |= ((mixed+a/2)/a)<<bit;
    }
    return output;
}

bool contributes(const Layer& layer) {
    return layer.image && layer.visible && layer.opacity && !IsRectEmpty(&layer.content);
}

Pixel apply_alpha(Pixel pixel,unsigned maskAlpha) {
    const auto alpha=((pixel>>24)*maskAlpha+127)/255;
    return (alpha<<24)|(pixel&0xffffffu);
}

Pixel masked_pixel(const Layer& layer,Pixel pixel,int x,int y) {
    const auto mask=layer.effective_mask();
    if(!mask||!(pixel>>24)) return pixel;
    if(unsigned(x)>=unsigned(mask->width)||unsigned(y)>=unsigned(mask->height)) return 0;
    return apply_alpha(pixel,layer.mask_alpha(mask->row(y)[x]));
}

// The destination starts zeroed, so solid selection spans need no writes.
void copy_unselected_pixels(const Image& source,Image& output,RECT content,RECT removed,
                            const Selection& selection) {
    for(int y=content.top;y<content.bottom;++y) {
        const auto src=source.row(y);
        const auto dst=output.row(y);
        if(y<removed.top||y>=removed.bottom) {
            std::copy(src+content.left,src+content.right,dst+content.left);
            continue;
        }
        std::copy(src+content.left,src+removed.left,dst+content.left);
        std::copy(src+removed.right,src+content.right,dst+removed.right);
        if(!selection.mask.empty()) {
            std::transform(src+removed.left,src+removed.right,selection.mask_row(removed.left,y),
                dst+removed.left,[](Pixel pixel,uint8_t selected) {return selected?0u:pixel;});
        }
    }
}

__m128i color_dodge16(__m128i source,__m128i backdrop) {
    const auto zero=_mm_setzero_si128(),max=_mm_set1_epi16(255);
    const auto denominator=_mm_max_epi16(_mm_set1_epi16(1),_mm_sub_epi16(max,source));
    const auto numerator=_mm_add_epi16(_mm_mullo_epi16(backdrop,max),_mm_srli_epi16(denominator,1));
    const auto low=divide_u24(_mm_unpacklo_epi16(numerator,zero),_mm_unpacklo_epi16(denominator,zero));
    const auto high=divide_u24(_mm_unpackhi_epi16(numerator,zero),_mm_unpackhi_epi16(denominator,zero));
    return _mm_min_epi16(max,_mm_packs_epi32(low,high));
}

__m128i blend_channels16(__m128i source,__m128i backdrop,Blend mode) {
    const auto max=_mm_set1_epi16(255);
    const auto inverse=[&](auto value){return _mm_sub_epi16(max,value);};
    switch(mode) {
    case Blend::multiply:
        return round_bgra16_div255(_mm_mullo_epi16(source,backdrop));
    case Blend::screen:
        return inverse(round_bgra16_div255(_mm_mullo_epi16(inverse(source),inverse(backdrop))));
    case Blend::darken: return _mm_min_epi16(source,backdrop);
    case Blend::lighten: return _mm_max_epi16(source,backdrop);
    case Blend::difference: return _mm_sub_epi16(_mm_max_epi16(source,backdrop),_mm_min_epi16(source,backdrop));
    case Blend::exclusion:
        return round_bgra16_div255(_mm_add_epi16(_mm_mullo_epi16(source,inverse(backdrop)),
                                               _mm_mullo_epi16(backdrop,inverse(source))));
    case Blend::additive: return _mm_min_epi16(max,_mm_add_epi16(source,backdrop));
    case Blend::colorDodge: return color_dodge16(source,backdrop);
    case Blend::colorBurn: return inverse(color_dodge16(inverse(source),inverse(backdrop)));
    case Blend::subtract: return _mm_subs_epu16(backdrop,source);
    case Blend::divide: return color_dodge16(inverse(source),backdrop);
    case Blend::softLight: {
        alignas(16) uint16_t index[8];
        _mm_store_si128(reinterpret_cast<__m128i*>(index),_mm_or_si128(_mm_slli_epi16(source,8),backdrop));
        const auto& table=soft_light();
        for(auto& i:index) i=table.channel[i>>8][i&255];
        return _mm_load_si128(reinterpret_cast<const __m128i*>(index));
    }
    case Blend::hardLight:
        std::swap(source,backdrop);
        [[fallthrough]];
    case Blend::overlay: {
        const auto dark=_mm_cmpgt_epi16(_mm_set1_epi16(128),backdrop);
        // In each half only the selected product is used. That product fits 16 bits.
        const auto low=round_bgra16_div255(_mm_slli_epi16(_mm_mullo_epi16(source,backdrop),1));
        const auto high=inverse(round_bgra16_div255(
            _mm_slli_epi16(_mm_mullo_epi16(inverse(source),inverse(backdrop)),1)));
        return _mm_or_si128(_mm_and_si128(dark,low),_mm_andnot_si128(dark,high));
    }
    default: return source;
    }
}

template<bool Normal>
__m128i composite_opaque16(__m128i source,__m128i backdrop,Blend mode) {
    if constexpr(!Normal) {
        const auto alphaLanes=_mm_setr_epi16(0,0,0,-1,0,0,0,-1);
        const auto blended=blend_channels16(source,backdrop,mode);
        source=_mm_or_si128(_mm_andnot_si128(alphaLanes,blended),_mm_and_si128(alphaLanes,source));
    }
    return blend_bgra16_over_opaque(source,backdrop);
}

template<bool Normal>
__m128i composite_partial16(__m128i source,__m128i backdrop,Blend mode) {
    const auto zero=_mm_setzero_si128(),max=_mm_set1_epi16(255);
    const auto sa=bgra16_alpha(source),da=bgra16_alpha(backdrop);
    const auto sourceOnly=_mm_mullo_epi16(sa,_mm_sub_epi16(max,da));
    const auto overlap=_mm_mullo_epi16(sa,da);
    const auto backOnly=_mm_mullo_epi16(da,_mm_sub_epi16(max,sa));
    const auto total=_mm_add_epi16(_mm_add_epi16(sourceOnly,overlap),backOnly);
    const auto divideBy=_mm_or_si128(total,_mm_and_si128(_mm_cmpeq_epi16(total,zero),_mm_set1_epi16(1)));
    const auto rounding=_mm_srli_epi16(total,1);
    struct Wide {__m128i low,high;};
    const auto product=[](__m128i channels,__m128i weights) -> Wide {
        const auto low=_mm_mullo_epi16(channels,weights),high=_mm_mulhi_epu16(channels,weights);
        return {_mm_unpacklo_epi16(low,high),_mm_unpackhi_epi16(low,high)};
    };
    const auto front=product(source,Normal?_mm_add_epi16(sourceOnly,overlap):sourceOnly);
    const auto back=product(backdrop,backOnly);
    auto low=_mm_add_epi32(_mm_add_epi32(front.low,back.low),_mm_unpacklo_epi16(rounding,zero));
    auto high=_mm_add_epi32(_mm_add_epi32(front.high,back.high),_mm_unpackhi_epi16(rounding,zero));
    if constexpr(!Normal) {
        const auto shared=product(blend_channels16(source,backdrop,mode),overlap);
        low=_mm_add_epi32(low,shared.low);
        high=_mm_add_epi32(high,shared.high);
    }
    const auto rgb=_mm_packs_epi32(divide_u24(low,_mm_unpacklo_epi16(divideBy,zero)),
                                  divide_u24(high,_mm_unpackhi_epi16(divideBy,zero)));
    const auto alphaLanes=_mm_setr_epi16(0,0,0,-1,0,0,0,-1);
    const auto result=_mm_or_si128(_mm_andnot_si128(alphaLanes,rgb),
                                   _mm_and_si128(alphaLanes,round_bgra16_div255(total)));
    const auto skipped=_mm_cmpeq_epi16(sa,zero);
    return _mm_or_si128(_mm_andnot_si128(skipped,result),_mm_and_si128(skipped,backdrop));
}

using RowKind=LayerPreviewRows::Kind;

RowKind classify_row(const Pixel* src,const Pixel* under,int width,unsigned alpha) {
    if((src[width-1]>>24)!=alpha||(under[width-1]>>24)!=255) return RowKind::variable;
    const auto s=_mm_set1_epi32(static_cast<int>(src[0])),d=_mm_set1_epi32(static_cast<int>(under[0]));
    const auto zero=_mm_setzero_si128();
    auto front=zero,back=zero;
    int x=0;
    for(;x+4<=width;x+=4) {
        const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+x));
        const auto b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(under+x));
        front=_mm_or_si128(front,_mm_xor_si128(a,s));
        back=_mm_or_si128(back,_mm_xor_si128(b,d));
    }
    const auto changed=_mm_or_si128(front,back);
    if(_mm_movemask_epi8(_mm_cmpeq_epi32(_mm_srli_epi32(changed,24),zero))!=0xffff) return RowKind::variable;
    bool flatSrc=_mm_movemask_epi8(_mm_cmpeq_epi32(front,zero))==0xffff;
    bool flatBase=_mm_movemask_epi8(_mm_cmpeq_epi32(back,zero))==0xffff;
    for(;x<width;++x) {
        if((src[x]>>24)!=alpha||(under[x]>>24)!=255) return RowKind::variable;
        flatSrc=flatSrc&&src[x]==src[0];
        flatBase=flatBase&&under[x]==under[0];
    }
    if(flatSrc) return flatBase?RowKind::flat:RowKind::flatSource;
    return flatBase?RowKind::flatBackdrop:RowKind::constantAlpha;
}

inline void store_blend(Pixel* dst,__m128i value,bool stream) {
    auto* out=reinterpret_cast<__m128i*>(dst);
    if(stream) _mm_stream_si128(out,value);
    else _mm_storeu_si128(out,value);
}

bool blend_classified_row(const Pixel* src,const Pixel* under,Pixel* dst,int width,unsigned opacity,
                          RowKind* cached,bool stream) {
    if(width<64||(under[0]>>24)!=255) return false;
    const unsigned alpha=src[0]>>24;
    if(!cached&&(!alpha||(alpha==255&&opacity==100))) return false;
    auto kind=cached?*cached:RowKind::unknown;
    if(kind==RowKind::unknown) {
        kind=classify_row(src,under,width,alpha);
        if(cached) {
            // Only the source opacity changes during the preview session.
            if(kind==RowKind::variable&&under[width-1]==under[0]&&
               std::all_of(under+1,under+width,[color=under[0]](Pixel p){return p==color;}))
                kind=RowKind::varyingOverSolid;
            *cached=kind;
        }
    }
    if(kind==RowKind::variable) return false;
    if(kind==RowKind::flat) {
        std::fill_n(dst,width,over(under[0],src[0],opacity,Blend::normal));
        return true;
    }
    const auto zero=_mm_setzero_si128();
    int x;
    const auto weight=_mm_set1_epi16(short((alpha*opacity+50)/100));
    const auto remaining=_mm_sub_epi16(_mm_set1_epi16(255),weight);
    const auto write=[&](int offset,__m128i low,__m128i high) {
        store_blend(dst+offset,_mm_or_si128(_mm_packus_epi16(low,high),_mm_set1_epi32(-16777216)),stream);
    };
    // A uniform foreground or backdrop contributes the same weighted channels
    // to every pixel. Read the other row once, even when it aliases dst.
    if(kind==RowKind::varyingOverSolid) {
        const auto color=_mm_set1_epi32(static_cast<int>(under[0]));
        const auto back=_mm_unpacklo_epi8(color,zero);
        const auto percent=_mm_set1_epi16(short(opacity));
        for(x=0;x+4<=width;x+=4) {
            const auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+x));
            const auto a=scale_alpha_percent32(_mm_srli_epi32(pixels,24),percent);
            const auto scaled=_mm_or_si128(_mm_and_si128(pixels,_mm_set1_epi32(0xffffff)),_mm_slli_epi32(a,24));
            write(x,blend_bgra16_over_opaque(_mm_unpacklo_epi8(scaled,zero),back),
                    blend_bgra16_over_opaque(_mm_unpackhi_epi8(scaled,zero),back));
        }
    } else if(kind==RowKind::flatSource||kind==RowKind::flatBackdrop) {
        const bool fixedSource=kind==RowKind::flatSource;
        const auto* variable=fixedSource?under:src;
        const auto factor=fixedSource?remaining:weight;
        const auto solid=_mm_set1_epi32(static_cast<int>(fixedSource?src[0]:under[0]));
        const auto term=_mm_mullo_epi16(_mm_unpacklo_epi8(solid,zero),fixedSource?weight:remaining);
        const auto mixSolid=[&](__m128i pixels) {
            return round_bgra16_div255(_mm_add_epi16(_mm_mullo_epi16(pixels,factor),term));
        };
        for(x=0;x+4<=width;x+=4) {
            const auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(variable+x));
            const auto low=mixSolid(_mm_unpacklo_epi8(v,zero));
            const auto high=mixSolid(_mm_unpackhi_epi8(v,zero));
            write(x,low,high);
        }
    } else {
        const auto mix=[&](__m128i a,__m128i b){
            return round_bgra16_div255(_mm_add_epi16(_mm_mullo_epi16(a,weight),_mm_mullo_epi16(b,remaining)));
        };
        for(x=0;x+4<=width;x+=4) {
            const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+x));
            const auto b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(under+x));
            const auto low=mix(_mm_unpacklo_epi8(a,zero),_mm_unpacklo_epi8(b,zero));
            const auto high=mix(_mm_unpackhi_epi8(a,zero),_mm_unpackhi_epi8(b,zero));
            write(x,low,high);
        }
    }
    for(;x<width;++x) dst[x]=over(under[x],src[x],opacity,Blend::normal);
    return true;
}

template<bool Masked,bool DefaultAlpha,bool Normal=true>
void paint_blend(const Layer& layer,Image& output,RECT region,POINT origin,const Image* mask,const Image* base,RowKind* rows=nullptr) {
    const int width=region.right-region.left;
    // VirtualAlloc aligns the first row. Stream only complete cache lines of
    // large, separate preview buffers to avoid reading old pixels on write.
    const bool stream=Normal&&!Masked&&rows&&base&&width==output.width&&width%16==0&&
                      output.count()>=16u*1024*1024;
    const auto mode=Normal?Blend::normal:layer.blend;
    const auto zero=_mm_setzero_si128(),opaque=_mm_set1_epi32(255);
    const auto fullAlpha=_mm_slli_epi32(opaque,24);
    const auto density=_mm_set1_epi16(short(layer.maskDensity)),opacity=_mm_set1_epi16(short(layer.opacity));
    for(int y=region.top;y<region.bottom;++y) {
        auto dst=output.row(y-origin.y)+(region.left-origin.x);
        const auto src=layer.image->row(y)+region.left;
        const auto under=base?base->row(y)+region.left:dst;
        if constexpr(Normal&&!Masked)
            if(blend_classified_row(src,under,dst,width,layer.opacity,rows?rows+(y-origin.y):nullptr,stream)) continue;
        const auto store=[&](int x,__m128i value) {store_blend(dst+x,value,stream);};
        const Pixel* coverage=nullptr;
        if constexpr(Masked) coverage=mask->row(y)+region.left;
        int x=0;
        for(;x+4<=width;x+=4) {
            auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+x));
            auto alpha=_mm_srli_epi32(pixels,24);
            if constexpr(Masked) {
                auto maskAlpha=_mm_srli_epi32(
                    _mm_loadu_si128(reinterpret_cast<const __m128i*>(coverage+x)),24);
                if constexpr(!DefaultAlpha)
                    if(layer.maskDensity!=100)
                        maskAlpha=_mm_sub_epi32(opaque,scale_alpha_percent32(_mm_sub_epi32(opaque,maskAlpha),density));
                if(!base&&_mm_movemask_epi8(_mm_cmpeq_epi32(maskAlpha,zero))==0xffff) continue;
                if(_mm_movemask_epi8(_mm_cmpeq_epi32(maskAlpha,opaque))!=0xffff) {
                    alpha=multiply_alpha32(alpha,maskAlpha);
                    pixels=_mm_or_si128(_mm_andnot_si128(fullAlpha,pixels),_mm_slli_epi32(alpha,24));
                }
            }
            if constexpr(!DefaultAlpha) {
                if(layer.opacity!=100) {
                    alpha=scale_alpha_percent32(alpha,opacity);
                    pixels=_mm_or_si128(_mm_andnot_si128(fullAlpha,pixels),_mm_slli_epi32(alpha,24));
                }
            }
            const auto noCoverage=_mm_cmpeq_epi32(alpha,zero);
            const int empty=_mm_movemask_epi8(noCoverage);
            if(empty==0xffff) {
                if(base) store(x,
                    _mm_loadu_si128(reinterpret_cast<const __m128i*>(under+x)));
                continue;
            }
            if constexpr(Normal) {
                const auto full=_mm_cmpeq_epi32(alpha,opaque);
                const int covered=_mm_movemask_epi8(full);
                if(covered==0xffff) {
                    store(x,pixels);
                    continue;
                }
                if((covered|empty)==0xffff) {
                    const auto backdrop=_mm_loadu_si128(reinterpret_cast<const __m128i*>(under+x));
                    store(x,
                        _mm_or_si128(_mm_and_si128(full,pixels),_mm_andnot_si128(full,backdrop)));
                    continue;
                }
            }
            const auto backdrop=_mm_loadu_si128(reinterpret_cast<const __m128i*>(under+x));
            const auto backdropAlpha=_mm_srli_epi32(backdrop,24);
            if(_mm_movemask_epi8(_mm_cmpeq_epi32(backdropAlpha,zero))==0xffff) {
                store(x,
                    _mm_or_si128(_mm_andnot_si128(noCoverage,pixels),_mm_and_si128(noCoverage,backdrop)));
            } else if(_mm_movemask_epi8(_mm_cmpeq_epi32(backdropAlpha,opaque))==0xffff) {
                const auto low=composite_opaque16<Normal>(_mm_unpacklo_epi8(pixels,zero),
                                                          _mm_unpacklo_epi8(backdrop,zero),mode);
                const auto high=composite_opaque16<Normal>(_mm_unpackhi_epi8(pixels,zero),
                                                           _mm_unpackhi_epi8(backdrop,zero),mode);
                const auto blended=_mm_or_si128(_mm_packus_epi16(low,high),fullAlpha);
                store(x,blended);
            } else {
                const auto low=composite_partial16<Normal>(_mm_unpacklo_epi8(pixels,zero),
                                                           _mm_unpacklo_epi8(backdrop,zero),mode);
                const auto high=composite_partial16<Normal>(_mm_unpackhi_epi8(pixels,zero),
                                                            _mm_unpackhi_epi8(backdrop,zero),mode);
                store(x,_mm_packus_epi16(low,high));
            }
        }
        for(;x<width;++x) {
            auto pixel=src[x];
            if constexpr(Masked) pixel=apply_alpha(pixel,DefaultAlpha?coverage[x]>>24:layer.mask_alpha(coverage[x]));
            dst[x]=over(under[x],pixel,DefaultAlpha?100u:unsigned(layer.opacity),mode);
        }
    }
    // Publish this band before any following layer can read it.
    if(stream) _mm_sfence();
}

void paint_layer(const Layer& layer,Image& output,RECT region,POINT origin={},const Image* base=nullptr,RowKind* rows=nullptr) {
    if (!contributes(layer) || !IntersectRect(&region,&region,&layer.content)) return;
    const auto mask=layer.effective_mask();
    if(layer.blend==Blend::normal) {
        if(mask) {
            if(layer.opacity==100&&layer.maskDensity==100) paint_blend<true,true>(layer,output,region,origin,mask,base);
            else paint_blend<true,false>(layer,output,region,origin,mask,base);
        } else if(layer.opacity==100) paint_blend<false,true>(layer,output,region,origin,nullptr,base,rows);
        else paint_blend<false,false>(layer,output,region,origin,nullptr,base,rows);
    } else if(mask) paint_blend<true,false,false>(layer,output,region,origin,mask,base);
    else paint_blend<false,false,false>(layer,output,region,origin,nullptr,base);
}

template<class VisibleRow>
RECT alpha_bounds(RECT area,VisibleRow visible_row,std::stop_token stop={}) {
    if(IsRectEmpty(&area)||stop.stop_requested()) return {};
    // Visible opposite corners already prove the complete bounding rectangle.
    if(visible_row(area.top)(area.left)&&visible_row(area.bottom-1)(area.right-1)) return area;
    RECT bounds{area.right,area.bottom,area.left,area.top};
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto visible=visible_row(y);
        int left=area.left,right=area.right;
        while(left<right&&!visible(left)) ++left;
        if (left == right) continue;
        while(right>left&&!visible(right-1)) --right;
        bounds.left = std::min(bounds.left,LONG(left));
        bounds.right = std::max(bounds.right,LONG(right));
        bounds.top = std::min(bounds.top,LONG(y));
        bounds.bottom = y+1;
    }
    return IsRectEmpty(&bounds)?RECT{}:bounds;
}

RECT alpha_bounds(const Image& image,RECT area,std::stop_token stop={}) {
    // Trim empty scanlines before searching for exact horizontal extents.
    // Mask RGB may be white even when coverage is zero.
    const auto empty=[&](int y) {
        const auto row=image.row(y);
        int x=area.left;
        const auto zero=_mm_setzero_si128();
        for(;x+16<=area.right;x+=16) {
            const auto p=reinterpret_cast<const __m128i*>(row+x);
            const auto a=_mm_or_si128(_mm_loadu_si128(p),_mm_loadu_si128(p+1));
            const auto b=_mm_or_si128(_mm_loadu_si128(p+2),_mm_loadu_si128(p+3));
            const auto alpha=_mm_srli_epi32(_mm_or_si128(a,b),24);
            if(_mm_movemask_epi8(_mm_cmpeq_epi32(alpha,zero))!=0xffff) return false;
        }
        for(;x<area.right;++x) if(row[x]>>24) return false;
        return true;
    };
    if(IsRectEmpty(&area)) return {};
    while(area.top<area.bottom&&empty(area.top)) {
        if(stop.stop_requested()) return {};
        ++area.top;
    }
    while(area.top<area.bottom&&empty(area.bottom-1)) {
        if(stop.stop_requested()) return {};
        --area.bottom;
    }
    return alpha_bounds(area,[&](int y) {
        const auto row=image.row(y);
        return [row](int x){return row[x]>>24;};
    },stop);
}

bool bake_raster_mask(Layer& layer,std::stop_token stop) {
    const auto mask=layer.effective_mask();
    if(!layer.image||!mask) return true;
    const auto area=layer.content;
    const auto canvas=layer.image->bounds();
    // A worker or sibling layer can share the original. Cancellable edits also
    // keep a separate destination until all rows have been processed.
    const bool inPlace=!stop.stop_possible()&&layer.image.use_count()==1&&EqualRect(&area,&canvas);
    auto output=inPlace?layer.image:allocate(layer.image->width,layer.image->height);
    const auto zero=_mm_setzero_si128(),opaque=_mm_set1_epi32(255),rgb=_mm_set1_epi32(0xffffff);
    const auto density=_mm_set1_epi16(short(layer.maskDensity));
    const bool fullDensity=layer.maskDensity==100;
    RECT content{area.right,area.bottom,area.left,area.top};
    const int width=area.right-area.left;
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return false;
        const Pixel* source=layer.image->row(y)+area.left;
        const auto coverage=mask->row(y)+area.left;
        auto destination=output->row(y)+area.left;
        int left=width,right=0,lastBlock=0;
        unsigned lastVisible=0;
        int x=0;
        for(;x+4<=width;x+=4) {
            auto alphaMask=_mm_srli_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(coverage+x)),24);
            if(!fullDensity)
                alphaMask=_mm_sub_epi32(opaque,scale_alpha_percent32(_mm_sub_epi32(opaque,alphaMask),density));
            if(_mm_movemask_epi8(_mm_cmpeq_epi32(alphaMask,zero))==0xffff) {
                if(inPlace) _mm_storeu_si128(reinterpret_cast<__m128i*>(destination+x),zero);
                continue;
            }
            const auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(source+x));
            auto alpha=_mm_srli_epi32(pixels,24);
            if(_mm_movemask_epi8(_mm_cmpeq_epi32(alphaMask,opaque))!=0xffff)
                alpha=multiply_alpha32(alpha,alphaMask);
            const auto empty=_mm_cmpeq_epi32(alpha,zero);
            const auto visible=unsigned(_mm_movemask_ps(_mm_castsi128_ps(empty)))^15u;
            if(visible) {
                const auto masked=_mm_or_si128(_mm_and_si128(pixels,rgb),_mm_slli_epi32(alpha,24));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(destination+x),_mm_andnot_si128(empty,masked));
                if(left==width) left=x+std::countr_zero(visible);
                lastBlock=x;
                lastVisible=visible;
            } else if(inPlace) _mm_storeu_si128(reinterpret_cast<__m128i*>(destination+x),zero);
        }
        if(lastVisible) right=lastBlock+int(std::bit_width(lastVisible));
        for(;x<width;++x) {
            const auto pixel=apply_alpha(source[x],layer.mask_alpha(coverage[x]));
            if(pixel>>24) {
                destination[x]=pixel;
                left=std::min(left,x);
                right=x+1;
            } else if(inPlace) destination[x]=0;
        }
        if(left<right) {
            content.left=std::min(content.left,area.left+left);
            content.top=std::min(content.top,LONG(y));
            content.right=std::max(content.right,area.left+right);
            content.bottom=y+1;
        }
    }
    if(stop.stop_requested()) return false;
    layer.content=IsRectEmpty(&content)?RECT{}:content;
    layer.image=IsRectEmpty(&layer.content)?nullptr:std::move(output);
    return true;
}

RECT trim_bounds(const Document& doc,const Image* merged) {
    const auto limit=doc.bounds();
    if(merged) {
        RECT area{};
        for(const auto& layer:doc.layers)
            if(contributes(layer)) UnionRect(&area,&area,&layer.content);
        if(!IntersectRect(&area,&area,&limit)) return {};
        return alpha_bounds(*merged,area);
    }
    // Source-over never removes backdrop alpha. Only pixels that survive
    // both rounded alpha multiplications can extend the visible bounds.
    RECT result{};
    for(const auto& layer:doc.layers) {
        RECT area{};
        if(!contributes(layer)||!IntersectRect(&area,&layer.content,&limit)) continue;
        if(!IsRectEmpty(&result)&&area.left>=result.left&&area.top>=result.top&&
            area.right<=result.right&&area.bottom<=result.bottom) continue;
        const unsigned required=(50+layer.opacity-1)/layer.opacity;
        RECT visible{};
        if(const auto mask=layer.effective_mask()) {
            const auto maskBounds=mask->bounds();
            if(!IntersectRect(&area,&area,&maskBounds)) continue;
            const auto product=required*255-127;
            visible=alpha_bounds(area,[&](int y) {
                const Pixel* row=layer.image->row(y);
                const auto alpha=mask->row(y);
                return [row,alpha,product,&layer](int x){return (row[x]>>24)*layer.mask_alpha(alpha[x])>=product;};
            });
        } else visible=alpha_bounds(area,[&](int y) {
            const auto row=layer.image->row(y);
            return [row,required](int x){return (row[x]>>24)>=required;};
        });
        UnionRect(&result,&result,&visible);
        if(EqualRect(&result,&limit)) break;
    }
    return result;
}
}

RECT visibility_bounds(const Document& doc) {
    const auto& layer=doc.current();
    const auto active=doc.layers.begin()+doc.active;
    // Switching the first contributor can switch a later layer from blending
    // to copying, including its RGB values under zero alpha.
    if(std::none_of(doc.layers.begin(),active,contributes)&&
       std::any_of(active+1,doc.layers.end(),contributes)) return doc.bounds();
    const auto mask=layer.effective_mask();
    if(!mask||layer.maskDensity!=100) return layer.content;
    return alpha_bounds(*mask,layer.content);
}

void Document::require_capacity(size_t extra) const {
    for (const auto& layer : layers) {
        if(layer.image) extra+=layer.image->count();
        if(layer.mask) extra+=layer.mask->count();
        if(layer.maskSource) extra+=layer.maskSource->count();
        if(layer.vector&&layer.vector->bitmap) extra+=layer.vector->bitmap->count();
    }
    if (extra > pixelBudget) throw std::invalid_argument("Project exceeds the layer pixel budget");
}

Document make_document(int width,int height,Pixel background) {
    if (!size_valid(width,height)) throw std::invalid_argument("Image exceeds the size limit");
    Document doc{width,height,{{std::wstring(baseName),{}, {}}},0};
    if (background) {
        doc.current().image = create(width,height,background);
        doc.current().content = doc.bounds();
    }
    return doc;
}

Document make_document(std::shared_ptr<Image> image) {
    auto doc=make_document(image->width,image->height,0);
    doc.current().content=image->bounds();
    doc.current().image=std::move(image);
    return doc;
}

bool needs_project(const Document& doc) {
    return !doc.savedSelections.empty() || doc.layers.size()!=1 || doc.current().mask || doc.current().vector ||
           doc.current().name!=baseName || !doc.current().visible ||
           doc.current().opacity!=100 || doc.current().blend!=Blend::normal || doc.current().locked;
}

void save_selection(Document& doc,std::wstring_view name,SelectionPtr selection) {
    if(name.empty()||name.size()>layerNameLimit||name.find_first_of(L"\r\n")!=name.npos)
        throw std::invalid_argument("Selection name needs 1 to 64 characters on one line");
    if(!selection) throw std::invalid_argument("There is no active selection");
    auto& saved=doc.savedSelections;
    auto existing=std::find_if(saved.begin(),saved.end(),[&](const NamedSelection& item){return item.name==name;});
    size_t bytes=selection->mask.size();
    for(auto item=saved.begin();item!=saved.end();++item)
        if(item!=existing) bytes+=item->selection->mask.size();
    if(bytes>namedSelectionBudget||(existing==saved.end()&&saved.size()==namedSelectionLimit))
        throw std::invalid_argument("Saved selection limit exceeded");
    if(existing==saved.end()) saved.push_back({std::wstring(name),std::move(selection)});
    else existing->selection=std::move(selection);
}

SelectionPtr load_selection(const Document& doc,std::wstring_view name) {
    const auto saved=std::find_if(doc.savedSelections.begin(),doc.savedSelections.end(),
        [&](const NamedSelection& item){return item.name==name;});
    if(saved==doc.savedSelections.end()) throw std::invalid_argument("Saved selection was not found");
    const auto& bounds=saved->selection->bounds;
    if(bounds.right<=doc.width&&bounds.bottom<=doc.height) return saved->selection;
    return shift_selection(doc.bounds(),saved->selection.get(),{});
}

void remove_selection(Document& doc,std::wstring_view name) {
    if(!std::erase_if(doc.savedSelections,[&](const NamedSelection& item){return item.name==name;}))
        throw std::invalid_argument("Saved selection was not found");
}

void Layer::require_unlocked() const {
    if(locked) throw std::invalid_argument("Unlock the active layer before editing its contents");
}

std::wstring_view blend_name(Blend mode) { return modes[unsigned(mode)]; }

static RECT merge_bounds(const Layer& upper,const Layer& lower) {
    RECT region{};
    if(contributes(lower)) region=lower.content;
    if(contributes(upper)) UnionRect(&region,&region,&upper.content);
    return region;
}

// An empty rectangle means the pair can be baked without examining pixels.
static std::optional<RECT> merge_validation_area(const Document& doc) {
    if(!doc.active) return std::nullopt;
    const auto& upper=doc.current();
    const auto& lower=doc.layers[doc.active-1];
    if(!upper.visible||!lower.visible||upper.locked||lower.locked||upper.vector||lower.vector) return std::nullopt;
    const bool lowerNormal=lower.blend==Blend::normal||!contributes(lower);
    const bool upperNormal=upper.blend==Blend::normal||!contributes(upper);
    if(lowerNormal&&upperNormal) return RECT{};
    const auto region=lowerNormal?upper.content:merge_bounds(upper,lower);
    RECT validation{};
    for(auto backdrop=doc.layers.begin();backdrop!=doc.layers.begin()+doc.active-1;++backdrop) {
        RECT overlap{};
        if(contributes(*backdrop)&&IntersectRect(&overlap,&region,&backdrop->content))
            UnionRect(&validation,&validation,&overlap);
    }
    if(!IsRectEmpty(&validation)&&(!lowerNormal||!contributes(lower)||lower.opacity!=100))
        return std::nullopt;
    return validation;
}

bool can_attempt_merge(const Document& doc) {
    return merge_validation_area(doc).has_value();
}

static bool blocks_backdrop(const Layer& upper,const Layer& lower,RECT area) {
    // Where the upper layer mixes with a backdrop, a fully opaque Normal lower
    // pixel makes the blend independent of the layers beneath the pair.
    const auto mask=lower.effective_mask();
    for(int y=area.top;y<area.bottom;++y) {
        const bool lowerRow=y>=lower.content.top&&y<lower.content.bottom;
        const auto bottom=lowerRow?lower.image->row(y):nullptr;
        const auto coverage=bottom&&mask?mask->row(y):nullptr;
        const auto top=upper.image->row(y);
        for(int x=area.left;x<area.right;++x) {
            if(bottom&&x>=lower.content.left&&x<lower.content.right&&(bottom[x]>>24)==255&&
               (!coverage||lower.mask_alpha(coverage[x])==255)) continue;
            if((masked_pixel(upper,top[x],x,y)>>24)*upper.opacity>=50) return false;
        }
    }
    return true;
}

bool can_flatten(const Document& doc) {
    return std::none_of(doc.layers.begin(),doc.layers.end(),[](const Layer& layer){return layer.locked;});
}

bool needs_layer_visibility_change(const Document& doc,bool activeOnly) {
    for(size_t i=0;i<doc.layers.size();++i)
        if(doc.layers[i].visible!=(!activeOnly||i==doc.active)) return true;
    return false;
}

RECT vector_selection_bounds(const Document& doc,size_t index) {
    const auto& layer=doc.layers[index];
    if(!layer.vector||IsRectEmpty(&layer.vectorBounds)) return {};
    return SelectionMapping(doc.bounds(),layer.vectorBounds,layer.vector->matrix).bounds;
}

RECT layer_selection_bounds(const Document& doc) {
    const auto& layer=doc.current();
    const auto bounds=doc.bounds();
    RECT area{};
    if(layer.vector) return vector_selection_bounds(doc,doc.active);
    if(layer.image&&IntersectRect(&area,&bounds,&layer.content)) area=alpha_bounds(*layer.image,area);
    return area;
}

std::vector<size_t> change_vector_group(Document& doc,std::wstring_view command) {
    const auto colon=command.find(L':');
    if(colon==command.npos) throw std::invalid_argument("Use vector-group:INDICES:ACTION");
    auto names=command.substr(0,colon);
    const auto action=command.substr(colon+1);
    std::vector<size_t> selected;
    uint64_t used=0;
    while(!names.empty()) {
        const auto comma=names.find(L',');
        const auto index=number(names.substr(0,comma),int(doc.layers.size()));
        if(!index||!doc.layers[index-1].vector||(used&(uint64_t{1}<<(index-1))))
            throw std::invalid_argument("Select distinct vector layers");
        doc.layers[index-1].require_unlocked();
        selected.push_back(index-1);
        used|=uint64_t{1}<<(index-1);
        if(comma==names.npos) break;
        names.remove_prefix(comma+1);
        if(names.empty()) throw std::invalid_argument("Expected layer number");
    }
    if(selected.size()<2) throw std::invalid_argument("Select at least two vector layers");
    std::sort(selected.begin(),selected.end());
    auto next=doc;
    const auto move=[&](size_t index,POINT delta) {
        if(delta.x||delta.y) {
            next.active=index;
            transform_vector(next,{1,0,0,1,float(delta.x),float(delta.y)});
        }
    };
    if(action.starts_with(L"move:")) {
        const auto delta=parse_offset(action.substr(5));
        for(const auto index:selected) move(index,delta);
    } else if(action==L"duplicate") {
        if(doc.layers.size()+selected.size()>layerLimit) throw std::invalid_argument("Too many layers");
        for(size_t i=0;i<selected.size();++i) {
            next.active=selected[i]+i;
            change_layer(next,{LayerAction::duplicate,{}});
            selected[i]=next.active;
            move(next.active,{16,16});
        }
    } else {
        struct Target {size_t index;RECT bounds;};
        std::vector<Target> targets;
        RECT total{};
        for(const auto index:selected) {
            const auto bounds=vector_selection_bounds(doc,index);
            if(IsRectEmpty(&bounds)) throw std::invalid_argument("Selected objects need visible canvas bounds");
            targets.push_back({index,bounds});
            UnionRect(&total,&total,&bounds);
        }
        if(action==L"space-horizontal"||action==L"space-vertical") {
            const bool horizontal=action==L"space-horizontal";
            const auto first=[&](const RECT& area){return horizontal?area.left:area.top;};
            const auto last=[&](const RECT& area){return horizontal?area.right:area.bottom;};
            std::stable_sort(targets.begin(),targets.end(),[&](const Target& a,const Target& b) {
                return first(a.bounds)<first(b.bounds);
            });
            LONG widths=0;
            for(const auto& target:targets) widths+=last(target.bounds)-first(target.bounds);
            const double gap=double(last(targets.back().bounds)-first(targets.front().bounds)-widths)/(targets.size()-1);
            double position=first(targets.front().bounds);
            for(const auto& target:targets) {
                const auto delta=LONG(std::lround(position))-first(target.bounds);
                move(target.index,horizontal?POINT{delta,0}:POINT{0,delta});
                position+=last(target.bounds)-first(target.bounds)+gap;
            }
        } else {
            const auto alignment=std::find(std::begin(alignments),std::end(alignments),action);
            if(alignment==std::end(alignments)) throw std::invalid_argument("Unknown vector group operation");
            const auto axis=LayerAlign(alignment-std::begin(alignments));
            for(const auto& [index,area]:targets) {
                POINT delta{};
                if(axis==LayerAlign::left) delta.x=total.left-area.left;
                if(axis==LayerAlign::right) delta.x=total.right-area.right;
                if(axis==LayerAlign::horizontalCenter||axis==LayerAlign::center)
                    delta.x=(total.left+total.right-area.left-area.right)/2;
                if(axis==LayerAlign::top) delta.y=total.top-area.top;
                if(axis==LayerAlign::bottom) delta.y=total.bottom-area.bottom;
                if(axis==LayerAlign::verticalCenter||axis==LayerAlign::center)
                    delta.y=(total.top+total.bottom-area.top-area.bottom)/2;
                move(index,delta);
            }
        }
    }
    next.active=selected.back();
    doc=std::move(next);
    return selected;
}

bool raster_object(const Document& doc,size_t index) {
    const auto& layer=doc.layers[index];
    return !layer.vector&&contributes(layer)&&!(index==0&&layer.name==baseName);
}

size_t pick_object_layer(const Document& doc,POINT point,int radius,bool includeRaster,POINT* hit) {
    for(const int margin:{0,radius}) {
        const RECT query{point.x-margin,point.y-margin,point.x+margin+1,point.y+margin+1};
        for(size_t i=doc.layers.size();i-->0;) {
            const auto& layer=doc.layers[i];
            RECT area{};
            if(!(layer.vector?contributes(layer):includeRaster&&raster_object(doc,i))||
               !IntersectRect(&area,&query,&layer.content)) continue;
            for(int y=area.top;y<area.bottom;++y) {
                const auto row=layer.image->row(y);
                for(int x=area.left;x<area.right;++x)
                    if((masked_pixel(layer,row[x],x,y)>>24)*layer.opacity>=50) {
                        if(hit) *hit={x,y};
                        return i;
                    }
            }
        }
        if(!radius) break;
    }
    return doc.layers.size();
}

std::shared_ptr<Image> direct_composite(const Document& doc) {
    if(doc.layers.size()!=1) return {};
    const auto& layer=doc.layers.front();
    return contributes(layer)&&layer.opacity==100&&!layer.effective_mask()?layer.image:nullptr;
}

std::shared_ptr<Image> display_source(const Document& doc) {
    if(doc.layers.size()==1) return direct_composite(doc);
    const auto bounds=doc.bounds();
    const Layer* only=nullptr;
    for(const auto& layer:doc.layers) {
        if(!layer.visible) continue;
        // compose_layers copies only the content rectangle, including hidden
        // RGB under zero alpha. Do not expose pixels outside that rectangle.
        if(only||!layer.image||layer.opacity!=100||layer.effective_mask()||
           !EqualRect(&layer.content,&bounds)) return {};
        only=&layer;
    }
    return only?only->image:nullptr;
}

static void compose_layers(const Document& doc,Image& output,RECT region,bool existing,POINT origin={},RowKind* rows=nullptr) {
    const auto bounds = doc.bounds();
    if (!IntersectRect(&region,&region,&bounds)) return;
    const auto first = std::find_if(doc.layers.begin(),doc.layers.end(),contributes);
    const bool copy = first != doc.layers.end() && first->opacity==100 && !first->effective_mask();
    RECT copied{};
    if(copy) IntersectRect(&copied,&region,&first->content);
    if(existing&&!EqualRect(&region,&copied)) {
        for(int y=region.top;y<region.bottom;++y)
            std::fill_n(output.row(y-origin.y)+(region.left-origin.x),region.right-region.left,0);
    }
    auto next=copy?std::find_if(first+1,doc.layers.end(),contributes):first;
    RECT overlap{};
    // Both layers span this band. Read the backdrop once instead of staging a full copy.
    if(copy&&EqualRect(&region,&copied)&&next!=doc.layers.end()&&
       IntersectRect(&overlap,&region,&next->content)&&EqualRect(&region,&overlap)) {
        paint_layer(*next,output,region,origin,first->image.get(),rows);
        ++next;
    } else if(!IsRectEmpty(&copied))
        for(int y=copied.top;y<copied.bottom;++y)
            std::copy_n(first->image->row(y)+copied.left,copied.right-copied.left,
                output.row(y-origin.y)+(copied.left-origin.x));
    for (auto layer = next; layer != doc.layers.end(); ++layer)
        paint_layer(*layer,output,region,origin);
}

void composite_layer_at(const Layer& layer,Image& output,POINT offset) {
    if(offset.x<0||offset.y<0||offset.x>=output.width||offset.y>=output.height) return;
    paint_layer(layer,output,{0,0,output.width-offset.x,output.height-offset.y},{-offset.x,-offset.y});
}

void compose_region(const Document& doc,Image& output,RECT region,POINT origin) {
    compose_layers(doc,output,region,true,origin);
}

std::shared_ptr<Image> composite(const Document& doc,std::stop_token stop) {
    if(stop.stop_requested()) return {};
    if (auto direct = direct_composite(doc)) return direct;
    return composite_area(doc,doc.bounds(),stop);
}

std::shared_ptr<Image> composite_area(const Document& doc,RECT area,std::stop_token stop,
                                      std::shared_ptr<Image>* spare,LayerPreviewRows* preview,int reduction) {
    if(stop.stop_requested()) return {};
    const auto bounds=doc.bounds();
    if(!IntersectRect(&area,&area,&bounds)) throw std::invalid_argument("Composite area is empty");
    const int width=area.right-area.left,height=area.bottom-area.top;
    if(reduction<1||reduction>64||!std::has_single_bit(unsigned(reduction))||(reduction!=1&&!preview))
        throw std::invalid_argument("Invalid preview reduction");
    const int w=(width+reduction-1)/reduction,h=(height+reduction-1)/reduction;
    const bool reused=spare&&spare->use_count()==1&&(*spare)->width==w&&(*spare)->height==h;
    auto output=reused?std::move(*spare):allocate(w,h);
    RowKind* rowKinds=nullptr;
    if(preview&&width>=64) {
        const auto end=doc.layers.end();
        const auto base=std::find_if(doc.layers.begin(),end,contributes);
        if(base!=end&&base->opacity==100&&!base->effective_mask()) {
            const auto top=std::find_if(base+1,end,contributes);
            if(top!=end&&top->blend==Blend::normal&&!top->effective_mask()) {
                if(!EqualRect(&preview->area,&area)||preview->source.lock()!=top->image||
                   preview->backdrop.lock()!=base->image) {
                    preview->rows.assign(height,RowKind::unknown);
                    preview->source=top->image;
                    preview->backdrop=base->image;
                    preview->area=area;
                }
                rowKinds=preview->rows.data();
            }
        }
    }
    if(reduction>1) {
        // Match the canvas upload exactly. Composite straight BGRA first, then
        // premultiply and average whole blocks while their rows are still hot.
        const int lines=std::max(1,std::min(maxSide,65536/width)/reduction)*reduction;
        const int slots=std::min(int(preview->bands.size()),(height+lines-1)/lines);
        for(int i=0;i<slots;++i) {
            auto& band=preview->bands[i];
            if(!band||band->width!=width||band->height!=lines) band=allocate(width,lines);
        }
        std::atomic<int> next{};
        if(!parallel_rows<1>(0,slots,size_t(width)*height,stop,[&](int slot) {
            auto& band=*preview->bands[slot];
            while(!stop.stop_requested()) {
                const int y=next.fetch_add(lines,std::memory_order_relaxed);
                if(y>=height) break;
                const int count=std::min(lines,height-y);
                const LONG top=area.top+y;
                compose_layers(doc,band,{area.left,top,area.right,top+count},true,
                               {area.left,top},rowKinds?rowKinds+y:nullptr);
                reduce_canvas<true>(band.row(0),width,output->row(y/reduction),width,count,reduction);
            }
        })) {
            if(spare&&!*spare) *spare=std::move(output);
            return {};
        }
        return output;
    }
    // Each band owns all its output rows and composites layers in document order.
    const int rows=std::max(1,65536/output->width);
    const int bands=(output->height+rows-1)/rows;
    if(!parallel_rows<1>(0,bands,output->count()/4,stop,[&](int band) {
        const LONG top=area.top+band*rows;
        compose_layers(doc,*output,{area.left,top,area.right,std::min(area.bottom,top+rows)},
                       reused,{area.left,area.top},rowKinds);
    })) {
        if(spare&&!*spare) *spare=std::move(output);
        return {};
    }
    return output;
}

// Retain a cut-out as an editable bitmap object before a raster operation
// would discard source pixels. The project format already stores the complete
// bitmap and its transform independently of the on-canvas composite.
static bool retain_overflow(Document& doc,const Selection* selection,const Affine& m) {
    const auto& layer=doc.current();
    RECT region=layer.content;
    if(!layer.image||IsRectEmpty(&region)||
       (selection&&!IntersectRect(&region,&region,&selection->bounds))) return false;
    const auto outside=[&](RECT r) {
        for(auto x:{r.left,r.right}) for(auto y:{r.top,r.bottom}) {
            const double u=double(m[0])*x+double(m[2])*y+m[4];
            const double v=double(m[1])*x+double(m[3])*y+m[5];
            if(u<0||v<0||u>doc.width||v>doc.height) return true;
        }
        return false;
    };
    if(!outside(region)) return false;
    const auto area=selection?selection->bounds:doc.bounds();
    auto pixels=extract_pixels(layer.image,selection);
    auto visible=alpha_bounds(*pixels,pixels->bounds());
    if(IsRectEmpty(&visible)) return false;
    OffsetRect(&visible,area.left,area.top);
    if(!outside(visible)) return false;

    auto next=doc;
    if(selection) {
        erase_selection(next,selection);
        auto& rest=next.current();
        if(rest.image&&!IsRectEmpty(&rest.content)) rest.content=alpha_bounds(*rest.image,rest.content);
        if(!IsRectEmpty(&rest.content)) {
            change_layer(next,{LayerAction::add,L"선택 이미지"});
            auto& lifted=next.current();
            lifted.opacity=layer.opacity;
            lifted.blend=layer.blend;
            lifted.visible=layer.visible;
            lifted.mask=layer.mask;
            lifted.maskEnabled=layer.maskEnabled;
            lifted.maskDensity=layer.maskDensity;
        }
    }
    Ink ink;
    ink.kind=InkKind::bitmap;
    ink.bitmap=std::move(pixels);
    ink.matrix={1,0,0,1,float(area.left),float(area.top)};
    next.current().vector=std::make_shared<const Ink>(std::move(ink));
    if(next.current().mask) transform_object_mask(next.current(),doc.bounds(),m);
    transform_vector(next,m,false);
    doc=std::move(next);
    return true;
}

static void mirror_layer(Document& doc,Mirror mirror) {
    auto& layer=doc.current();
    layer.require_unlocked();
    if(layer.vector) {
        const bool x=mirror!=Mirror::vertical,y=mirror!=Mirror::horizontal;
        transform_vector(doc,{x?-1.f:1.f,0,0,y?-1.f:1.f,x?float(doc.width):0.f,y?float(doc.height):0.f});
        return;
    }
    auto mask=layer.mask?mirror_pixels(*layer.mask,layer.mask->bounds(),mirror):nullptr;
    if(layer.image) {
        layer.image=mirror_pixels(*layer.image,layer.content,mirror);
        layer.content=mirror_bounds(layer.content,doc.width,doc.height,mirror);
    }
    layer.mask=std::move(mask);
}

bool change_layer(Document& doc,const LayerChange& change,const Selection* selection) {
    auto& layer = doc.current();
    const auto more = [&]() {
        if (doc.layers.size() >= layerLimit) throw std::invalid_argument("Layer limit reached");
    };
    auto insert = [&](Layer next) {
        doc.layers.insert(doc.layers.begin()+doc.active+1,std::move(next));
        ++doc.active;
    };
    const auto name = [&]() {
        return valid_name(change.text.empty() ? L"레이어 "+std::to_wstring(doc.layers.size()+1) : change.text);
    };
    switch (change.action) {
    case LayerAction::flatten:case LayerAction::stamp: {
        const bool stamp=change.action==LayerAction::stamp;
        if(stamp) more();
        else if(!can_flatten(doc)) throw std::invalid_argument("Unlock layers before flattening");
        RECT region{};
        for(const auto& source:doc.layers)
            if(contributes(source)) UnionRect(&region,&region,&source.content);
        if(stamp&&!IsRectEmpty(&region)) doc.require_capacity(size_t(doc.width)*doc.height);
        auto title=stamp?(change.text.empty()?std::wstring(L"합성본"):valid_name(change.text)):std::wstring(baseName);
        Layer result{std::move(title),IsRectEmpty(&region)?nullptr:composite(doc),region};
        if(stamp) {
            if(result.image&&doc.layers.size()==1&&result.image==layer.image) {
                auto copy=allocate(doc.width,doc.height);
                for(int y=region.top;y<region.bottom;++y)
                    std::copy_n(result.image->row(y)+region.left,region.right-region.left,copy->row(y)+region.left);
                result.image=std::move(copy);
            }
            doc.layers.push_back(std::move(result));
            doc.active=doc.layers.size()-1;
            for(size_t i=0;i<doc.active;++i) doc.layers[i].visible=false;
        } else {
            doc.layers.resize(1);
            doc.layers[0]=std::move(result);
            doc.active=0;
        }
        break;
    }
    case LayerAction::add:
        more();
        insert({name(),{},{}});
        break;
    case LayerAction::import: {
        more();
        doc.require_capacity(size_t(doc.width)*doc.height);
        const std::filesystem::path file(change.text);
        auto imported=change.value>0?load_frame(file,UINT(change.value-1)):load(file);
        const int width = std::min(doc.width,imported->width), height = std::min(doc.height,imported->height);
        const int x = (doc.width-width)/2, y = (doc.height-height)/2;
        const RECT region{x,y,x+width,y+height};
        if (imported->width != doc.width || imported->height != doc.height) {
            auto mounted = create(doc.width,doc.height);
            for (int row = 0; row < height; ++row) {
                const auto source = imported->row(row+(imported->height-height)/2)+(imported->width-width)/2;
                std::copy_n(source,width,mounted->row(y+row)+x);
            }
            imported = std::move(mounted);
        }
        auto title = file.stem().wstring();
        const auto suffix=change.value>0?L" · 프레임 "+std::to_wstring(change.value):std::wstring{};
        if(title.size()>layerNameLimit-suffix.size()) title.resize(layerNameLimit-suffix.size());
        title+=suffix;
        insert({valid_name(title),std::move(imported),region});
        break;
    }
    case LayerAction::select:
        if (change.value < 1 || size_t(change.value) > doc.layers.size())
            throw std::invalid_argument("Layer index out of range");
        doc.active = size_t(change.value-1);
        return false;
    case LayerAction::remove:
        layer.require_unlocked();
        if (doc.layers.size() == 1) throw std::invalid_argument("Keep at least one layer");
        doc.layers.erase(doc.layers.begin()+doc.active);
        doc.active = std::min(doc.active,doc.layers.size()-1);
        break;
    case LayerAction::duplicate: {
        more();
        Layer copy = layer;
        copy.locked=false;
        doc.require_capacity((layer.maskSource?layer.maskSource->count():0)+(layer.mask?layer.mask->count():0)+(layer.image?layer.image->count():0)+
            (layer.vector&&layer.vector->bitmap?layer.vector->bitmap->count():0));
        if(copy.vector) copy.name=vector_layer_name(doc,*copy.vector);
        else {
            copy.name.resize(std::min(copy.name.size(),layerNameLimit-3));
            copy.name+=L" 복제";
        }
        if(layer.image&&!layer.vector) {
            copy.image=allocate(doc.width,doc.height);
            const auto area=layer.content;
            for(int y=area.top;y<area.bottom;++y)
                std::copy_n(layer.image->row(y)+area.left,area.right-area.left,copy.image->row(y)+area.left);
        }
        insert(std::move(copy));
        break;
    }
    case LayerAction::copySelection:case LayerAction::cutSelection: {
        const bool cut=change.action==LayerAction::cutSelection;
        if(!selection) throw std::invalid_argument("Select an area first");
        if(layer.vector) throw std::invalid_argument("Select a raster layer");
        if(cut) layer.require_unlocked();
        more();
        RECT area{};
        if(!layer.image||!IntersectRect(&area,&selection->bounds,&layer.content))
            throw std::invalid_argument("The selection contains no pixels on the active layer");
        auto title=change.text.empty()?std::wstring(cut?L"잘라낸 선택":L"선택 복사본"):valid_name(change.text);
        const bool whole=cut&&selection->mask.empty()&&EqualRect(&area,&layer.content);
        doc.require_capacity((whole?0:size_t(doc.width)*doc.height)+(cut&&layer.mask?layer.mask->count():0));
        auto result=whole?layer.image:allocate(doc.width,doc.height);
        if(!whole&&selection->mask.empty()&&(cut||!layer.effective_mask())) {
            for(int y=area.top;y<area.bottom;++y)
                std::copy_n(layer.image->row(y)+area.left,area.right-area.left,result->row(y)+area.left);
        } else if(!whole) {
            const auto mask=cut?nullptr:layer.effective_mask();
            for(int y=area.top;y<area.bottom;++y) {
                const auto source=layer.image->row(y);
                auto dest=result->row(y);
                const auto selected=selection->mask.empty()?nullptr:selection->mask_row(area.left,y);
                const auto coverage=mask?mask->row(y):nullptr;
                for(int x=area.left;x<area.right;++x) {
                    if(selected&&!selected[x-area.left]) continue;
                    const auto pixel=source[x];
                    const auto value=coverage?apply_alpha(pixel,layer.mask_alpha(coverage[x])):pixel;
                    if(cut||value>>24) dest[x]=value;
                }
            }
        }
        const auto content=alpha_bounds(*result,area);
        if(IsRectEmpty(&content)) throw std::invalid_argument("The selection contains no pixels on the active layer");
        Layer next=cut?layer:Layer{};
        next.name=std::move(title);
        next.image=std::move(result);
        next.content=whole?area:content;
        if(cut) {
            doc.layers.reserve(doc.layers.size()+1);
            erase_selection(doc,whole?nullptr:selection);
        }
        insert(std::move(next));
        break;
    }
    case LayerAction::up:
    case LayerAction::down:
    case LayerAction::moveTo: {
        const int from=int(doc.active);
        const int to=change.action==LayerAction::moveTo?change.value-1:from+(change.action==LayerAction::up?1:-1);
        if(to<0||size_t(to)>=doc.layers.size()) throw std::invalid_argument(change.action==LayerAction::moveTo?
            "Layer destination is outside the stack":"Layer is already at the edge");
        if(from==to) return false;
        const int first=std::min(from,to),last=std::max(from,to);
        bool redraw=false;
        if(contributes(layer)) {
            const auto base=std::find_if(doc.layers.begin(),doc.layers.end(),contributes)-doc.layers.begin();
            for(int i=first;i<=last&&!redraw;++i) if(i!=from&&contributes(doc.layers[i])) {
                RECT overlap{};
                // The first contributing layer can seed the composite via a raw pixel copy.
                redraw=from==base||to<=base||IntersectRect(&overlap,&layer.content,&doc.layers[i].content)!=FALSE;
            }
        }
        const auto begin=doc.layers.begin();
        std::rotate(begin+first,begin+(from<to?from+1:from),begin+last+1);
        doc.active=size_t(to);
        return redraw;
    }
    case LayerAction::visible: {
        const bool before=contributes(layer);
        layer.visible=change.value!=0;
        return before!=contributes(layer);
    }
    case LayerAction::showOnly:case LayerAction::showAll: {
        const bool activeOnly=change.action==LayerAction::showOnly;
        bool redraw=false;
        for(size_t i=0;i<doc.layers.size();++i) {
            auto& candidate=doc.layers[i];
            const bool before=contributes(candidate);
            candidate.visible=!activeOnly||i==doc.active;
            redraw|=before!=contributes(candidate);
        }
        return redraw;
    }
    case LayerAction::opacity: {
        const bool before=contributes(layer);
        const bool different=layer.opacity!=change.value;
        layer.opacity=change.value;
        return different&&(before||contributes(layer));
    }
    case LayerAction::mode: {
        const bool different=layer.blend!=change.blend;
        layer.blend=change.blend;
        return different&&contributes(layer);
    }
    case LayerAction::rename: layer.name=valid_name(change.text); return false;
    case LayerAction::lock: layer.locked=change.value!=0; return false;
    case LayerAction::flipX: mirror_layer(doc,Mirror::horizontal); break;
    case LayerAction::flipY: mirror_layer(doc,Mirror::vertical); break;
    case LayerAction::rotate180: mirror_layer(doc,Mirror::both); break;
    case LayerAction::align: {
        layer.require_unlocked();
        RECT object{};
        if(layer.vector&&!IsRectEmpty(&layer.vectorBounds)) {
            constexpr RECT logicalLimits{-1000000000,-1000000000,1000000000,1000000000};
            object=SelectionMapping(logicalLimits,layer.vectorBounds,layer.vector->matrix).bounds;
        } else object=layer_selection_bounds(doc);
        if(IsRectEmpty(&object)) throw std::invalid_argument("The active layer has no content to align");
        const auto target=selection?selection->bounds:doc.bounds();
        POINT delta{};
        switch(LayerAlign(change.value)) {
        case LayerAlign::left:delta.x=target.left-object.left;break;
        case LayerAlign::right:delta.x=target.right-object.right;break;
        case LayerAlign::top:delta.y=target.top-object.top;break;
        case LayerAlign::bottom:delta.y=target.bottom-object.bottom;break;
        case LayerAlign::horizontalCenter:case LayerAlign::verticalCenter:case LayerAlign::center:
            if(change.value!=int(LayerAlign::verticalCenter))
                delta.x=std::midpoint(target.left,target.right)-std::midpoint(object.left,object.right);
            if(change.value!=int(LayerAlign::horizontalCenter))
                delta.y=std::midpoint(target.top,target.bottom)-std::midpoint(object.top,object.bottom);
            break;
        default:throw std::invalid_argument("Unknown layer alignment");
        }
        if(!delta.x&&!delta.y) return false;
        if(layer.vector) transform_vector(doc,{1,0,0,1,float(delta.x),float(delta.y)});
        else if(!retain_overflow(doc,nullptr,{1,0,0,1,float(delta.x),float(delta.y)})) {
            auto mask=layer.mask?translate_pixels(*layer.mask,layer.mask->bounds(),delta).first:nullptr;
            auto [pixels,area]=translate_pixels(*layer.image,layer.content,delta);
            layer.image=std::move(pixels);
            layer.content=area;
            layer.mask=std::move(mask);
        }
        break;
    }
    case LayerAction::rasterize:
        layer.require_unlocked();
        if(!layer.vector) throw std::invalid_argument("Active layer is already raster");
        // A duplicate vector may share its cached pixels with the original.
        if(layer.image) {
            auto image=allocate(doc.width,doc.height);
            for(int y=layer.content.top;y<layer.content.bottom;++y)
                std::copy_n(layer.image->row(y)+layer.content.left,layer.content.right-layer.content.left,
                            image->row(y)+layer.content.left);
            layer.image=std::move(image);
        }
        layer.maskSource.reset();
        layer.vector.reset();
        break;
    case LayerAction::properties: {
        const bool before=contributes(layer);
        const bool different=layer.visible!=change.visible||layer.opacity!=change.opacity||layer.blend!=change.blend;
        layer.name = valid_name(change.text);
        layer.opacity = change.opacity;
        layer.visible = change.visible;
        layer.blend = change.blend;
        return different&&(before||contributes(layer));
    }
    case LayerAction::merge: {
        layer.require_unlocked();
        if(doc.active&&doc.layers[doc.active-1].locked)
            throw std::invalid_argument("Unlock the lower layer before merging");
        const auto validation=merge_validation_area(doc);
        if(!validation) throw std::invalid_argument(
            "Merge down needs two visible, unlocked raster layers whose blend is independent of layers below.");
        Layer& lower = doc.layers[doc.active-1];
        if(!IsRectEmpty(&*validation)&&!blocks_backdrop(layer,lower,*validation))
            throw std::invalid_argument("Merge down would change the blend where the lower layer lets the backdrop through.");
        const auto region=merge_bounds(layer,lower);
        std::shared_ptr<Image> merged;
        if (!IsRectEmpty(&region)) {
            merged = create(doc.width,doc.height);
            paint_layer(lower,*merged,region);
            paint_layer(layer,*merged,region);
        }
        lower.image = std::move(merged);
        lower.mask.reset();
        lower.reset_mask_properties();
        lower.content = region;
        lower.opacity = 100;
        lower.blend=Blend::normal;
        doc.layers.erase(doc.layers.begin()+doc.active);
        --doc.active;
        break;
    }
    }
    return true;
}

LayerChange parse_layer(std::wstring_view text) {
    const auto separator = text.find(L':');
    const auto verb = text.substr(0,separator);
    const auto args = separator==text.npos ? std::wstring_view{} : text.substr(separator+1);
    LayerChange out;
    if (verb==L"layer-add") { out.action=LayerAction::add; out.text=args; }
    else if (verb==L"layer-import" && !args.empty()) { out.action=LayerAction::import; out.text=args; }
    else if(verb==L"layer-import-frame") {
        const auto end=args.find(L':');
        if(end==args.npos||end+1==args.size()) throw std::invalid_argument("Use layer-import-frame:FRAME:PATH");
        out.action=LayerAction::import;
        out.value=number(args.substr(0,end),INT_MAX);
        if(out.value<1) throw std::invalid_argument("Frame numbers start at 1");
        out.text=args.substr(end+1);
    }
    else if (verb==L"layer-select") { out.action=LayerAction::select; out.value=number(args,int(layerLimit)); }
    else if (verb==L"layer-delete" && args.empty()) out.action=LayerAction::remove;
    else if (verb==L"layer-duplicate" && args.empty()) out.action=LayerAction::duplicate;
    else if (verb==L"layer-copy-selection"||verb==L"layer-cut-selection") {
        out.action=verb==L"layer-cut-selection"?LayerAction::cutSelection:LayerAction::copySelection;
        out.text=args;
    }
    else if (verb==L"layer-up" && args.empty()) out.action=LayerAction::up;
    else if (verb==L"layer-down" && args.empty()) out.action=LayerAction::down;
    else if (verb==L"layer-move-to") {out.action=LayerAction::moveTo;out.value=number(args,int(layerLimit));}
    else if (verb==L"layer-visible") { out.action=LayerAction::visible; out.value=number(args,1); }
    else if (verb==L"layer-show-only"&&args.empty()) out.action=LayerAction::showOnly;
    else if (verb==L"layer-show-all"&&args.empty()) out.action=LayerAction::showAll;
    else if (verb==L"layer-lock") { out.action=LayerAction::lock; out.value=number(args,1); }
    else if (verb==L"layer-opacity") { out.action=LayerAction::opacity; out.value=number(args,100); }
    else if (verb==L"layer-mode") { out.action=LayerAction::mode; out.blend=mode_of(args); }
    else if (verb==L"layer-rename") { out.action=LayerAction::rename; out.text=valid_name(args); }
    else if (verb==L"layer-merge-down" && args.empty()) out.action=LayerAction::merge;
    else if (verb==L"layer-flatten" && args.empty()) out.action=LayerAction::flatten;
    else if (verb==L"layer-stamp") {out.action=LayerAction::stamp;out.text=args;}
    else if (verb==L"layer-rasterize" && args.empty()) out.action=LayerAction::rasterize;
    else if (verb==L"layer-flip-x" && args.empty()) out.action=LayerAction::flipX;
    else if (verb==L"layer-flip-y" && args.empty()) out.action=LayerAction::flipY;
    else if (verb==L"layer-rotate-180" && args.empty()) out.action=LayerAction::rotate180;
    else if (verb==L"layer-align") {
        const auto mode=std::find(std::begin(alignments),std::end(alignments),args);
        if(mode==std::end(alignments)) throw std::invalid_argument("Unknown layer alignment");
        out.action=LayerAction::align;
        out.value=int(mode-std::begin(alignments));
    }
    else if (verb==L"layer-properties") {
        const auto a=args.find(L','), b=a==args.npos ? a : args.find(L',',a+1);
        const auto c=b==args.npos ? b : args.find(L':',b+1);
        if (c==args.npos) throw std::invalid_argument("Expected layer-properties:OPACITY,VISIBLE,MODE:NAME");
        out.action=LayerAction::properties;
        out.opacity=number(args.substr(0,a),100);
        out.visible=number(args.substr(a+1,b-a-1),1)!=0;
        out.blend=mode_of(args.substr(b+1,c-b-1));
        out.text=valid_name(args.substr(c+1));
    } else throw std::invalid_argument("Unknown layer command");
    return out;
}

std::wstring describe_layer(const LayerChange& c) {
    switch (c.action) {
    case LayerAction::add: return c.text.empty() ? L"layer-add" : L"layer-add:"+c.text;
    case LayerAction::import: return c.value>0?L"layer-import-frame:"+std::to_wstring(c.value)+L":"+c.text:
        L"layer-import:"+c.text;
    case LayerAction::select: return L"layer-select:"+std::to_wstring(c.value);
    case LayerAction::remove: return L"layer-delete";
    case LayerAction::duplicate: return L"layer-duplicate";
    case LayerAction::copySelection: return c.text.empty()?L"layer-copy-selection":L"layer-copy-selection:"+c.text;
    case LayerAction::cutSelection: return c.text.empty()?L"layer-cut-selection":L"layer-cut-selection:"+c.text;
    case LayerAction::up: return L"layer-up";
    case LayerAction::down: return L"layer-down";
    case LayerAction::moveTo: return L"layer-move-to:"+std::to_wstring(c.value);
    case LayerAction::visible: return L"layer-visible:"+std::to_wstring(c.value);
    case LayerAction::showOnly: return L"layer-show-only";
    case LayerAction::showAll: return L"layer-show-all";
    case LayerAction::lock: return L"layer-lock:"+std::to_wstring(c.value);
    case LayerAction::opacity: return L"layer-opacity:"+std::to_wstring(c.value);
    case LayerAction::mode: return L"layer-mode:"+std::wstring(blend_name(c.blend));
    case LayerAction::rename: return L"layer-rename:"+c.text;
    case LayerAction::merge: return L"layer-merge-down";
    case LayerAction::flatten: return L"layer-flatten";
    case LayerAction::stamp: return c.text.empty()?L"layer-stamp":L"layer-stamp:"+c.text;
    case LayerAction::rasterize: return L"layer-rasterize";
    case LayerAction::flipX: return L"layer-flip-x";
    case LayerAction::flipY: return L"layer-flip-y";
    case LayerAction::rotate180: return L"layer-rotate-180";
    case LayerAction::align: return L"layer-align:"+std::wstring(alignments[c.value]);
    case LayerAction::properties:
        return L"layer-properties:"+std::to_wstring(c.opacity)+L","+std::to_wstring(c.visible)+L","+
                std::wstring(blend_name(c.blend))+L":"+c.text;
    }
    return {};
}

bool transform_document(Document& doc,Operation op,const Image* merged,const Selection* selection,std::stop_token stop) {
    if(unchanged_geometry(op,doc.width,doc.height)||stop.stop_requested()) return false;
    if(is_layer_adjustment(op.kind)) {
        auto& layer = doc.current();
        layer.require_unlocked();
        if(layer.vector) throw std::invalid_argument("Rasterize the active layer before applying pixel effects");
        const bool invertAlpha=op.kind==Kind::invertAlpha;
        if((!layer.image&&!invertAlpha)||neutral_adjustment(op)) return false;
        if(op.kind==Kind::autoLevel) {
            auto levels=automatic_levels(*layer.image,layer.content,selection,stop);
            if(!levels) return false;
            op=std::move(*levels);
        }
        if(op.kind==Kind::blur||op.kind==Kind::sharpen||op.kind==Kind::pixelate) {
            if(IsRectEmpty(&layer.content)) return false;
            auto region=layer.content;
            if(op.kind==Kind::blur) InflateRect(&region,op.radius,op.radius);
            if(op.kind==Kind::pixelate) {
                const int size=op.blockSize;
                region={(region.left/size)*size,(region.top/size)*size,
                    ((region.right+size-1)/size)*size,((region.bottom+size-1)/size)*size};
            }
            const auto bounds=selection?selection->bounds:doc.bounds();
            if(!IntersectRect(&region,&region,&bounds)) return false;
            auto image=filter_pixels(*layer.image,layer.content,region,op,selection,stop);
            if(!image) return false;
            layer.image=std::move(image);
            UnionRect(&layer.content,&layer.content,&region);
        } else {
            if(!layer.image&&!selection&&!stop.stop_possible()) {
                layer.image=create(doc.width,doc.height,0xff000000u);
                layer.content=doc.bounds();
                return true;
            }
            const auto empty=layer.image?nullptr:allocate(doc.width,doc.height);
            auto image=transform(layer.image?layer.image:empty,op,selection,stop);
            if(!image) return false;
            layer.image=std::move(image);
            // Keep even newly transparent RGB data available for a second inversion.
            if(invertAlpha) {
                const auto region=selection?selection->bounds:doc.bounds();
                UnionRect(&layer.content,&layer.content,&region);
            }
        }
        return true;
    }
    if (op.kind == Kind::trim) {
        op.kind = Kind::crop;
        selection=nullptr;
        op.area=trim_bounds(doc,merged);
        if(IsRectEmpty(&op.area)) op.area={0,0,1,1};
    }
    if(op.kind==Kind::rotateAngle) {
        if(std::abs(op.angleTenths)==1800) op.kind=Kind::rotate180;
        else if(std::abs(op.angleTenths)==900&&(op.expandRotation||doc.width==doc.height))
            op.kind=op.angleTenths>0?Kind::rotate:Kind::rotateCounterclockwise;
    }
    int width=doc.width,height=doc.height;
    const bool clipCrop=op.kind==Kind::crop&&selection&&
        (!selection->mask.empty()||!EqualRect(&op.area,&selection->bounds));
    Affine rotation=identityAffine;
    if(op.kind==Kind::rotate||op.kind==Kind::rotateCounterclockwise) std::swap(width,height);
    else if(op.kind==Kind::rotateAngle) {
        const double angle=op.angleTenths*std::numbers::pi/1800;
        const bool quarter=std::abs(op.angleTenths)==900;
        const double c=quarter?0:std::cos(angle),s=quarter?(op.angleTenths>0?1:-1):std::sin(angle);
        if(op.expandRotation) {
            width=int(std::ceil(doc.width*std::abs(c)+doc.height*std::abs(s)));
            height=int(std::ceil(doc.width*std::abs(s)+doc.height*std::abs(c)));
        }
        rotation={float(c),float(s),float(-s),float(c),
            float((width-c*doc.width+s*doc.height)/2),float((height-s*doc.width-c*doc.height)/2)};
    }
    else if(op.kind==Kind::resize||op.kind==Kind::canvasSize) {width=op.width;height=op.height;}
    else if (op.kind==Kind::crop) {
        if (op.area.left<0 || op.area.top<0 || op.area.right>doc.width || op.area.bottom>doc.height ||
            IsRectEmpty(&op.area)) throw std::invalid_argument("Crop rectangle is outside the image");
        width=op.area.right-op.area.left; height=op.area.bottom-op.area.top;
        if(!clipCrop&&width==doc.width&&height==doc.height) return false;
    }
    if (!size_valid(width,height) || size_t(width)*height*std::count_if(doc.layers.begin(),doc.layers.end(),
        [](const Layer& layer){return bool(layer.image);}) +
        size_t(width)*height*std::count_if(doc.layers.begin(),doc.layers.end(),[](const Layer& layer){return bool(layer.mask);}) > pixelBudget)
        throw std::invalid_argument("Image exceeds the size or layer pixel limit");
    if(op.kind==Kind::crop && selection && !selection->mask.empty() &&
        std::any_of(doc.layers.begin(),doc.layers.end(),[](const auto& l){return bool(l.vector);}))
        throw std::invalid_argument("Rasterize vectors before cropping to a nonrectangular selection");
    const auto offset=op.kind==Kind::canvasSize?canvas_offset(op,doc.width,doc.height):POINT{-op.area.left,-op.area.top};
    const Affine matrix=op.kind==Kind::rotateAngle?rotation:
        op.kind==Kind::rotate?Affine{0,1,-1,0,float(doc.height),0}:
        op.kind==Kind::rotateCounterclockwise?std::array<float,6>{0,-1,1,0,0,float(doc.width)}:
        op.kind==Kind::rotate180?std::array<float,6>{-1,0,0,-1,float(doc.width),float(doc.height)}:
        op.kind==Kind::flipX?std::array<float,6>{-1,0,0,1,float(doc.width),0}:
        op.kind==Kind::flipY?std::array<float,6>{1,0,0,-1,0,float(doc.height)}:
        op.kind==Kind::resize?std::array<float,6>{float(width)/doc.width,0,0,float(height)/doc.height,0,0}:
        std::array<float,6>{1,0,0,1,float(offset.x),float(offset.y)};
    auto next=doc;
    const RECT canvas{0,0,width,height};
    const bool arbitrary=op.kind==Kind::rotateAngle;
    if(!doc.savedSelections.empty()) {
        next.savedSelections.clear();
        for(const auto& item:doc.savedSelections) {
            if(stop.stop_requested()) return false;
            const auto& saved=*item.selection;
            const SelectionMapping mapping(canvas,saved.bounds,matrix);
            if(IsRectEmpty(&mapping.bounds)) continue;
            // Integer orthogonal transforms preserve solid rectangles without allocating a mask.
            auto mapped=saved.mask.empty()&&!arbitrary&&op.kind!=Kind::resize?
                restore_selection(mapping.bounds,{}):map_selection(saved,mapping,stop);
            if(mapped) save_selection(next,item.name,std::move(mapped));
        }
    }
    for (auto& layer : next.layers) {
        if(stop.stop_requested()) return false;
        if(layer.maskSource&&layer.vector) {
            transform_object_mask(layer,canvas,matrix);
        } else if(layer.mask) {
            if(arbitrary) {
                auto bounds=layer.mask->bounds();
                layer.mask=rotate_pixels(*layer.mask,bounds,canvas,matrix,op.quality,stop);
                if(!layer.mask) return false;
            } else {
                layer.mask=transform(layer.mask,op,nullptr,stop);
                if(!layer.mask) return false;
            }
        }
        if(layer.vector) {layer.image.reset();layer.content={};continue;}
        if (!layer.image) continue;
        if(arbitrary) {
            layer.image=rotate_pixels(*layer.image,layer.content,canvas,matrix,op.quality,stop);
            if(!layer.image) return false;
            continue;
        }
        layer.image=transform(layer.image,op,nullptr,stop);
        if(!layer.image) return false;
        if(clipCrop) {
            for(int y=0;y<height;++y) {
                if(stop.stop_requested()) return false;
                for(int x=0;x<width;++x)
                    if(!selection->contains(x+op.area.left,y+op.area.top)) layer.image->row(y)[x]=0;
            }
        }
        if(op.kind==Kind::crop) {
            if(IntersectRect(&layer.content,&layer.content,&op.area))
                OffsetRect(&layer.content,offset.x,offset.y);
        } else if(op.kind==Kind::canvasSize) {
            const auto limits=layer.image->bounds();
            OffsetRect(&layer.content,offset.x,offset.y);
            IntersectRect(&layer.content,&layer.content,&limits);
        } else layer.content=layer.image->bounds();
    }
    next.width=width; next.height=height;
    for(next.active=0;next.active<next.layers.size();++next.active) {
        if(stop.stop_requested()) return false;
        if(next.current().vector) transform_vector(next,matrix,false);
    }
    if(stop.stop_requested()) return false;
    next.active=doc.active;
    doc=std::move(next);
    return true;
}

Image& materialize(Document& doc) {
    auto& layer=doc.current();
    layer.require_unlocked();
    if(layer.vector) throw std::invalid_argument("Rasterize the active layer before painting pixels");
    if(!layer.image) {
        doc.require_capacity(size_t(doc.width)*doc.height);
        layer.image=create(doc.width,doc.height);
    }
    return *layer.image;
}

RECT draw_segment(Document& doc,const Operation& op,POINT a,POINT b,const Selection* selection,Patch* patch,
                  StrokeSource source) {
    if(!op.strength) return {};
    if ((op.kind==Kind::erase||op.keepAlpha) && !doc.current().image) return {};
    if(op.keepAlpha&&!(op.color>>24)) return {};
    if(op.kind==Kind::clone) {
        const auto bounds=doc.bounds();
        if(!PtInRect(&bounds,op.cloneSource)) throw std::invalid_argument("Clone source is outside the canvas");
        if(!source.image) {
            source.image=doc.current().image.get();
            if(!source.image) return {};
        }
        if(source.image==doc.current().image.get()) {
            if(!patch) throw std::invalid_argument("Clone stroke needs a source snapshot");
            source.snapshot=patch;
        }
        source.offset={op.cloneSource.x-op.points.front().x,op.cloneSource.y-op.points.front().y};
    }
    auto& target=materialize(doc);
    auto clip=selection?selection->bounds:doc.bounds();
    if(op.keepAlpha&&!IntersectRect(&clip,&clip,&doc.current().content)) return {};
    const auto region=stroke(target,a,b,op,clip,patch,selection,source);
    UnionRect(&doc.current().content,&doc.current().content,&region);
    return region;
}

void erase_selection(Document& doc,const Selection* selection) {
    auto& layer=doc.current();
    layer.require_unlocked();
    if(layer.vector) throw std::invalid_argument("Rasterize the active layer before erasing pixels");
    if(!layer.image) return;
    if(!selection) {layer.image.reset();layer.content={};return;}
    RECT area{};
    if(!IntersectRect(&area,&layer.content,&selection->bounds)) return;
    if(layer.image.use_count()==1) {
        clear_pixels(*layer.image,*selection,area);
        return;
    }
    auto output=allocate(doc.width,doc.height);
    copy_unselected_pixels(*layer.image,*output,layer.content,area,*selection);
    layer.image=std::move(output);
}

void move_pixels(Document& doc,const Selection* selection,POINT delta) {
    auto& layer=doc.current();
    layer.require_unlocked();
    if(layer.vector) {
        if(delta.x||delta.y) transform_vector(doc,{1,0,0,1,float(delta.x),float(delta.y)});
        return;
    }
    if(!layer.image || (!delta.x && !delta.y)) return;
    if(retain_overflow(doc,selection,{1,0,0,1,float(delta.x),float(delta.y)})) return;
    const auto limits=doc.bounds();
    auto region=layer.content;
    if(selection && !IntersectRect(&region,&region,&selection->bounds)) return;
    auto output=allocate(doc.width,doc.height);
    const auto source=layer.image;
    const bool rectangular=selection&&selection->mask.empty();
    if(selection) copy_unselected_pixels(*source,*output,layer.content,region,*selection);
    auto dest=region;
    OffsetRect(&dest,delta.x,delta.y);
    if(IntersectRect(&dest,&dest,&limits)) {
        for(int y=dest.top;y<dest.bottom;++y) {
            auto row=output->row(y);
            const auto original=source->row(y-delta.y);
            if(!selection || rectangular) {
                // Pixels inside the cut rectangle and on a fresh layer have a zero destination.
                const bool cleared=!selection||(y>=region.top&&y<region.bottom);
                const LONG first=selection&&cleared?std::clamp(region.left,dest.left,dest.right):dest.left;
                const LONG last=!selection?dest.right:cleared?std::clamp(region.right,first,dest.right):first;
                for(int x=dest.left;x<first;++x)
                    row[x]=over(row[x],original[x-delta.x],100,Blend::normal);
                std::transform(original+(first-delta.x),original+(last-delta.x),row+first,
                    [](Pixel value){return value>>24?value:Pixel{};});
                for(int x=last;x<dest.right;++x)
                    row[x]=over(row[x],original[x-delta.x],100,Blend::normal);
            } else {
                for(int x=dest.left;x<dest.right;++x)
                    if(selection->contains(x-delta.x,y-delta.y))
                        row[x]=over(row[x],original[x-delta.x],100,Blend::normal);
            }
        }
    }
    if(selection) UnionRect(&dest,&dest,&layer.content);
    layer.content=dest;
    layer.image=std::move(output);
}

RECT move_selection_pixels(Document& doc,const Selection& selection,POINT delta,Patch& undo) {
    auto& layer=doc.current();
    RECT source{};
    if(!layer.image||!IntersectRect(&source,&layer.content,&selection.bounds)) return {};
    auto pixels=allocate(source.right-source.left,source.bottom-source.top);
    for(int y=source.top;y<source.bottom;++y)
        std::copy_n(layer.image->row(y)+source.left,pixels->width,pixels->row(y-source.top));
    RECT destination=source,affected{};
    const auto canvas=doc.bounds();
    OffsetRect(&destination,delta.x,delta.y);
    IntersectRect(&destination,&destination,&canvas);
    UnionRect(&affected,&source,&destination);
    undo.remember(*layer.image,affected);
    clear_pixels(*layer.image,selection,source);
    const bool masked=!selection.mask.empty();
    for(int y=destination.top;y<destination.bottom;++y) {
        const auto staged=pixels->row(y-delta.y-source.top);
        auto row=layer.image->row(y);
        for(int x=destination.left;x<destination.right;++x)
            if(!masked||selection.contains(x-delta.x,y-delta.y))
                row[x]=over(row[x],staged[x-delta.x-source.left],100,Blend::normal);
    }
    UnionRect(&layer.content,&layer.content,&destination);
    return affected;
}

SelectionPtr transform_pixels(Document& doc,const Selection& selection,const Affine& matrix,bool borderOnly,bool quality) {
    auto& layer=doc.current();
    if(!borderOnly) {
        layer.require_unlocked();
        if(layer.vector) throw std::invalid_argument("Choose a raster layer to transform selection pixels");
    }
    if(const auto delta=integer_translation(matrix)) {
        if(!borderOnly) {
            move_pixels(doc,&selection,*delta);
            if(doc.current().vector) return {};
        }
        return shift_selection(doc.bounds(),&selection,*delta);
    }
    const SelectionMapping mapping(doc.bounds(),selection.bounds,matrix);
    if(!borderOnly&&retain_overflow(doc,&selection,matrix)) return {};
    auto next=map_selection(selection,mapping);
    if(borderOnly) return next;
    if(!layer.image) return next;
    const auto source=layer.image;
    auto output=allocate(doc.width,doc.height);
    const auto area=layer.content;
    RECT cleared{};
    IntersectRect(&cleared,&area,&selection.bounds);
    copy_unselected_pixels(*source,*output,area,cleared,selection);
    if(next) {
        for(int y=next->bounds.top;y<next->bounds.bottom;++y) {
            auto row=output->row(y);
            for(int x=next->bounds.left;x<next->bounds.right;++x) if(next->contains(x,y)) {
                const auto p=mapping.source_at(x,y);
                Pixel value=source->row(p.y)[p.x];
                if(quality) {
                    double sx,sy;
                    mapping.source_position(x,y,sx,sy);
                    value=interpolate(*source,sx-.5,sy-.5,&selection);
                }
                row[x]=over(row[x],value,100,Blend::normal);
            }
        }
        UnionRect(&layer.content,&layer.content,&next->bounds);
    }
    layer.image=std::move(output);
    return next;
}

void sample_transform(const Document& doc,const Selection* selection,const Affine& matrix,
                      float left,float top,float stepX,float stepY,int width,int height,Pixel* output,
                      const Pixel* vectorPreview,uint64_t vectorGroup) {
    const auto& active=doc.current();
    const SelectionMapping mapping(doc.bounds(),selection?selection->bounds:active.content,matrix);
    const auto bitmap=!vectorGroup&&active.vector?active.vector->bitmap.get():nullptr;
    std::optional<SelectionMapping> objectMapping,originalMask;
    if(!vectorGroup&&active.vector&&active.maskSource&&active.effective_mask())
        originalMask.emplace(doc.bounds(),active.maskSource->bounds(),active.maskMatrix);
    bool exactBitmap=false;
    if(bitmap) {
        const auto& a=active.vector->matrix;
        const auto& b=matrix;
        const Affine combined{a[0]*b[0]+a[1]*b[2],a[0]*b[1]+a[1]*b[3],
            a[2]*b[0]+a[3]*b[2],a[2]*b[1]+a[3]*b[3],a[4]*b[0]+a[5]*b[2]+b[4],a[4]*b[1]+a[5]*b[3]+b[5]};
        objectMapping.emplace(doc.bounds(),bitmap->bounds(),combined);
        exactBitmap=preserves_pixel_size(combined);
    }
    const auto sample_pixel=[](const Layer& layer,POINT point) {
        return PtInRect(&layer.content,point)?layer.image->row(point.y)[point.x]:Pixel{};
    };
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        const POINT point{LONG(left+(x+.5f)*stepX),LONG(top+(y+.5f)*stepY)};
        Pixel result{};
        for(size_t index=0;index<doc.layers.size();++index) {
            const auto& layer=doc.layers[index];
            const bool preview=index==doc.active&&(vectorPreview||bitmap)&&layer.visible&&layer.opacity;
            if(!preview&&!contributes(layer)) continue;
            auto value=preview?(vectorPreview?vectorPreview[size_t(y)*width+x]:Pixel{}):sample_pixel(layer,point);
            auto maskPoint=point;
            if(vectorGroup?(vectorGroup&(uint64_t{1}<<index))!=0:index==doc.active) {
                const auto src=mapping.source_at(point.x,point.y);
                auto moved=preview?value:sample_pixel(layer,src);
                if(bitmap) {
                    double sx{},sy{};
                    objectMapping->source_position(point.x,point.y,sx,sy);
                    if(sx>=0&&sy>=0&&sx<bitmap->width&&sy<bitmap->height)
                        moved=exactBitmap?bitmap->row(int(sy))[int(sx)]:interpolate(*bitmap,sx-.5,sy-.5);
                }
                if(layer.vector) maskPoint=src;
                if(!selection) value=moved;
                else {
                    if(selection->contains(point.x,point.y)) value=0;
                    if(selection->contains(src.x,src.y)) value=over(value,moved,100,Blend::normal);
                }
            }
            if(originalMask&&index==doc.active) {
                const auto p=originalMask->source_at(maskPoint.x,maskPoint.y);
                const auto bounds=active.maskSource->bounds();
                value=PtInRect(&bounds,p)?apply_alpha(value,layer.mask_alpha(active.maskSource->row(p.y)[p.x])):0;
            } else value=masked_pixel(layer,value,maskPoint.x,maskPoint.y);
            result=over(result,value,unsigned(layer.opacity),layer.blend);
        }
        *output++=result;
    }
}

void sample_fill(const Document& doc,const Selection* selection,const Ink& ink,
                     float left,float top,float stepX,float stepY,int width,int height,Pixel* output) {
    const GradientRamp ramp(ink);
    std::array<const Layer*,layerLimit> visible;
    size_t count=0;
    const auto& active=doc.current();
    for(const auto& layer:doc.layers) {
        if(contributes(layer)||(&layer==&active&&layer.visible&&layer.opacity)) visible[count++]=&layer;
    }
    const auto bounds=doc.bounds();
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        const POINT point{LONG(left+(x+.5f)*stepX),LONG(top+(y+.5f)*stepY)};
        Pixel result{};
        if(PtInRect(&bounds,point)) for(size_t i=0;i<count;++i) {
            const auto& layer=*visible[i];
            auto pixel=layer.image&&PtInRect(&layer.content,point)?layer.image->row(point.y)[point.x]:Pixel{};
            if(&layer==&active&&(!selection||selection->contains(point.x,point.y))) {
                const Pixel paint=ink.kind==InkKind::bucket?ink.color:
                    ink.kind==InkKind::pattern?pattern_pixel(ink,point.x-ink.start.x,point.y-ink.start.y):
                    ramp.at(point.x,point.y);
                pixel=over(pixel,paint,100,Blend::normal);
            }
            result=over(result,masked_pixel(layer,pixel,point.x,point.y),unsigned(layer.opacity),layer.blend);
        }
        *output++=result;
    }
}

void edit_mask(Document& doc,std::wstring_view action,const Selection* selection,std::stop_token stop) {
    auto& layer=doc.current();
    layer.require_unlocked();
    if(action==L"mask-remove") {layer.mask.reset();layer.reset_mask_properties();return;}
    constexpr std::wstring_view importMask=L"mask-import:",importAlpha=L"alpha:",importLuma=L"luma:";
    if(action.starts_with(importMask)) {
        auto source=action.substr(importMask.size());
        const bool alpha=source.starts_with(importAlpha);
        if(!alpha&&!source.starts_with(importLuma)) throw std::invalid_argument("Use mask-import:luma:FILE or mask-import:alpha:FILE");
        source.remove_prefix(alpha?importAlpha.size():importLuma.size());
        if(source.empty()) throw std::invalid_argument("Choose an image to import as a mask");
        if(stop.stop_requested()) return;
        if(!layer.mask) doc.require_capacity(size_t(doc.width)*doc.height);
        Apartment com(COINIT_MULTITHREADED);
        auto mask=load(std::filesystem::path(source));
        const auto convert=[](Pixel value) {return value?(value<<24)|0xffffffu:0u;};
        for(int y=0;y<mask->height;++y) {
            if(stop.stop_requested()) return;
            const auto row=mask->row(y);
            if(alpha) std::transform(row,row+mask->width,row,[&](Pixel p){return convert(p>>24);});
            else std::transform(row,row+mask->width,row,[&](Pixel p){
                return convert((pixel_brightness(p)*(p>>24)+127)/255);
            });
        }
        if(mask->width!=doc.width||mask->height!=doc.height) {
            Operation resize;
            resize.kind=Kind::resize;
            resize.width=doc.width;
            resize.height=doc.height;
            resize.quality=true;
            mask=transform(mask,resize,nullptr,stop);
            if(!mask) return;
        }
        if(stop.stop_requested()) return;
        layer.mask=std::move(mask);
        layer.reset_mask_properties();
        return;
    }
    constexpr std::wstring_view properties=L"mask-properties:";
    if(action.starts_with(properties)) {
        if(!layer.mask) throw std::invalid_argument("The active layer has no mask");
        const auto values=action.substr(properties.size());
        const auto comma=values.find(L',');
        if(comma==values.npos) throw std::invalid_argument("Use mask-properties:DENSITY,ENABLED");
        const int density=number(values.substr(0,comma),100);
        const bool enabled=number(values.substr(comma+1),1)!=0;
        layer.maskDensity=density;
        layer.maskEnabled=enabled;
        return;
    }
    constexpr std::wstring_view feather=L"mask-feather:";
    if(action.starts_with(feather)) {
        if(!layer.mask) throw std::invalid_argument("The active layer has no mask");
        const int radius=number(action.substr(feather.size()),filterRadiusLimit);
        if(radius&&!stop.stop_requested()) {
            const auto content=alpha_bounds(*layer.mask,doc.bounds(),stop);
            if(!IsRectEmpty(&content))
                if(auto mask=feather_mask(doc.bounds(),content,radius,stop,layer.mask.get(),nullptr)) {
                    layer.maskSource.reset();
                    layer.mask=std::move(mask);
                }
        }
        return;
    }
    if(action==L"mask-apply") {
        if(!layer.mask) throw std::invalid_argument("The active layer has no mask");
        if(layer.vector) throw std::invalid_argument("Rasterize the active layer before applying its mask");
        if(stop.stop_requested()||!bake_raster_mask(layer,stop)) return;
        layer.mask.reset();
        layer.reset_mask_properties();
        return;
    }
    if(!layer.mask) doc.require_capacity(size_t(doc.width)*doc.height);
    constexpr std::wstring_view fromSelection=L"mask-from-selection:",inverse=L",invert";
    if(action==L"mask-set"||action.starts_with(fromSelection)) {
        int radius=0;
        const bool invert=action.ends_with(inverse);
        if(action!=L"mask-set") {
            if(!selection) throw std::invalid_argument("Select an area first");
            auto args=action.substr(fromSelection.size());
            if(invert) args.remove_suffix(inverse.size());
            radius=number(args,filterRadiusLimit);
        }
        auto mask=radius?feather_mask(doc.bounds(),selection->bounds,radius,stop,nullptr,selection):
                         create(doc.width,doc.height,selection?0:0xffffffffu);
        if(!mask||stop.stop_requested()) return;
        if(selection&&!radius) {
            const auto& r=selection->bounds;
            for(int y=r.top;y<r.bottom;++y) {
                if(stop.stop_requested()) return;
                const auto output=mask->row(y)+r.left;
                if(selection->mask.empty()) std::fill_n(output,r.right-r.left,0xffffffffu);
                else {
                    const auto source=selection->mask_row(r.left,y);
                    std::transform(source,source+(r.right-r.left),output,
                        [](uint8_t value)->Pixel {return value?0xffffffffu:0;});
                }
            }
        }
        if(invert) for(int y=0;y<doc.height;++y) {
            if(stop.stop_requested()) return;
            auto row=mask->row(y);
            std::transform(row,row+doc.width,row,[](Pixel p){return (~p)|0x00ffffffu;});
        }
        layer.mask=std::move(mask);
        layer.reset_mask_properties();
        return;
    }
    if(action==L"mask-invert") {
        auto mask=create(doc.width,doc.height,layer.mask?0:0x00ffffffu);
        if(layer.mask) std::transform(layer.mask->row(0),layer.mask->row(doc.height),mask->row(0),
            [](Pixel value){return ((~value)&0xff000000u)|0x00ffffffu;});
        layer.maskSource.reset();
        layer.mask=std::move(mask);
        return;
    }
    const auto op=parse_operation(action.substr(5));
    if(!is_stroke(op.kind)||op.kind==Kind::clone||op.keepAlpha) throw std::invalid_argument("Expected mask brush, pencil or erase");
    if(!op.strength) return;
    auto mask=create(doc.width,doc.height,layer.mask?0:0xffffffffu);
    if(layer.mask) std::copy_n(layer.mask->row(0),mask->count(),mask->row(0));
    auto previous=op.points.front();
    const auto clip=selection?selection->bounds:doc.bounds();
    StrokeCoverage coverage;
    StrokeSource source{.coverage=feathered_brush(op)?&coverage:nullptr,
        .originalDestination=layer.mask.get(),.initialDestination=0xffffffffu,.mask=true};
    for(const auto p:op.points) {
        if(stop.stop_requested()) return;
        stroke(*mask,previous,p,op,clip,nullptr,selection,source);
        ++source.sampleIndex;
        previous=p;
    }
    layer.maskSource.reset();
    layer.mask=std::move(mask);
}

RECT PixelExtraction::bounds() const {
    return selection?selection->bounds:source.bounds();
}

void PixelExtraction::write(Pixel* destination) const {
    const auto area=bounds();
    write_rows(destination,0,area.bottom-area.top);
}

void PixelExtraction::write_rows(Pixel* destination,int first,int count) const {
    auto area=bounds();
    area.top+=first;
    area.bottom=area.top+count;
    const int width=area.right-area.left;
    const auto mask=layer?layer->effective_mask():nullptr;
    const bool irregular=selection&&!selection->mask.empty();
    if(!mask&&!irregular&&width==source.width) {
        std::copy_n(source.row(area.top),size_t(width)*(area.bottom-area.top),destination);
        return;
    }
    RECT content=area;
    if(mask) IntersectRect(&content,&area,&layer->content);
    for(int y=area.top;y<area.bottom;++y,destination+=width) {
        if(y<content.top||y>=content.bottom) {
            std::fill_n(destination,width,0u);
            continue;
        }
        const int prefix=content.left-area.left,length=content.right-content.left;
        const auto pixels=source.row(y)+content.left;
        auto output=destination+prefix;
        const auto allowed=irregular?selection->mask_row(content.left,y):nullptr;
        if(!mask) {
            if(!allowed) std::copy_n(pixels,length,output);
            else for(int x=0;x<length;++x) output[x]=allowed[x]?pixels[x]:0u;
            continue;
        }
        std::fill_n(destination,prefix,0u);
        std::fill(output+length,destination+width,0u);
        const auto coverage=mask->row(y)+content.left;
        int x=0;
        if(!allowed&&layer->maskDensity==100) {
            const auto zero=_mm_setzero_si128(),alphaBits=_mm_set1_epi32(int(0xff000000u));
            for(;x+4<=length;x+=4) {
                const auto pixels4=_mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels+x));
                const auto mask4=_mm_loadu_si128(reinterpret_cast<const __m128i*>(coverage+x));
                const auto alpha=_mm_packs_epi32(_mm_srli_epi32(pixels4,24),zero);
                const auto opacity=_mm_packs_epi32(_mm_srli_epi32(mask4,24),zero);
                const auto combined=_mm_unpacklo_epi16(round_bgra16_div255(_mm_mullo_epi16(alpha,opacity)),zero);
                const auto result=_mm_or_si128(_mm_andnot_si128(alphaBits,pixels4),_mm_slli_epi32(combined,24));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(output+x),
                    _mm_andnot_si128(_mm_cmpeq_epi32(combined,zero),result));
            }
        }
        for(;x<length;++x) {
            const Pixel p=(!allowed||allowed[x])?apply_alpha(pixels[x],layer->mask_alpha(coverage[x])):0u;
            output[x]=(p>>24)?p:0u;
        }
    }
}

static std::shared_ptr<Image> extract(const PixelExtraction& pixels) {
    const auto area=pixels.bounds();
    auto output=allocate(area.right-area.left,area.bottom-area.top);
    pixels.write(output->row(0));
    return output;
}

std::shared_ptr<Image> extract_pixels(const std::shared_ptr<Image>& source,const Selection* selection) {
    if(!selection) return source;
    const auto area=selection->bounds,bounds=source->bounds();
    if(selection->mask.empty()&&EqualRect(&area,&bounds)) return source;
    return extract({*source,selection});
}

static void clip_extracted_pixels(Image& image,const Selection* selection) {
    if(!selection||selection->mask.empty()) return;
    const auto area=selection->bounds;
    for(int y=area.top;y<area.bottom;++y) {
        const auto allowed=selection->mask_row(area.left,y);
        auto row=image.row(y-area.top);
        for(int x=0;x<image.width;++x)
            if(!allowed[x]) row[x]=0;
    }
}

std::shared_ptr<Image> extract_layer_pixels(const Layer& layer,RECT canvas,const Selection* selection) {
    if(layer.image) {
        if(!layer.effective_mask()) return extract_pixels(layer.image,selection);
        return extract({*layer.image,selection,&layer});
    }
    const auto area=selection?selection->bounds:canvas;
    return allocate(area.right-area.left,area.bottom-area.top);
}

std::shared_ptr<Image> extract_composite_pixels(const Document& doc,const Selection* selection) {
    if(!selection) return composite(doc);
    if(auto source=direct_composite(doc)) return extract_pixels(source,selection);
    const auto area=selection->bounds;
    auto output=composite_area(doc,area);
    clip_extracted_pixels(*output,selection);
    return output;
}

RECT paste_pixels(Document& doc,const std::shared_ptr<Image>& source,bool newLayer,POINT offset) {
    RECT area{offset.x,offset.y,offset.x+source->width,offset.y+source->height};
    const auto bounds=doc.bounds();
    if(!IntersectRect(&area,&area,&bounds)) throw std::invalid_argument("Paste is outside the canvas");
    const auto& previous=doc.current();
    if(newLayer) {
        if(doc.layers.size()>=layerLimit) throw std::invalid_argument("Layer limit reached");
    } else {
        previous.require_unlocked();
        if(previous.vector) throw std::invalid_argument("Paste into a raster layer or a new layer");
    }
    if(newLayer||!previous.image) doc.require_capacity(size_t(doc.width)*doc.height);

    auto output=source;
    if(offset.x||offset.y||source->width!=doc.width||source->height!=doc.height) {
        // A worker uses a shared document snapshot. Only a uniquely owned
        // raster can be updated without preserving its previous pixels.
        const bool reuse=!newLayer&&previous.image.use_count()==1;
        output=reuse?previous.image:allocate(doc.width,doc.height);
        const auto r=previous.content;
        if(!reuse&&!newLayer&&previous.image&&
           !(area.left<=r.left&&area.top<=r.top&&area.right>=r.right&&area.bottom>=r.bottom)) {
            for(int y=r.top;y<r.bottom;++y)
                std::copy_n(previous.image->row(y)+r.left,r.right-r.left,output->row(y)+r.left);
        }
        for(int y=area.top;y<area.bottom;++y)
            std::copy_n(source->row(y-offset.y)+(area.left-offset.x),area.right-area.left,output->row(y)+area.left);
    }
    if(newLayer) change_layer(doc,{LayerAction::add,L"붙여넣기"});
    auto& layer=doc.current();
    layer.image=std::move(output);
    UnionRect(&layer.content,&layer.content,&area);
    layer.visible=true;
    return area;
}

POINT parse_offset(std::wstring_view text) {
    const auto comma=text.find(L',');
    if(comma==text.npos) throw std::invalid_argument("Use move:X,Y");
    const auto component=[](std::wstring_view input) {
        const bool minus=input.starts_with(L"-");
        if(minus) input.remove_prefix(1);
        return number(input,maxSide*3)*(minus?-1:1);
    };
    return {component(text.substr(0,comma)),component(text.substr(comma+1))};
}

Pixel sample(const Image* image,POINT point,int radius) {
    if (!image) return 0;
    const int left=std::max(0,int(point.x)-radius), right=std::min(image->width,int(point.x)+radius+1);
    const int top=std::max(0,int(point.y)-radius), bottom=std::min(image->height,int(point.y)+radius+1);
    if (left>=right || top>=bottom) return 0;
    if (!radius) return image->row(top)[left];
    unsigned alpha=0, rgb[3]{};
    const unsigned pixels=(right-left)*(bottom-top);
    for (int y=top;y<bottom;++y) for (int x=left;x<right;++x) {
        const auto value=image->row(y)[x], a=value>>24;
        alpha+=a;
        for (unsigned i=0;i<3;++i) rgb[i]+=((value>>(8*i))&255)*a;
    }
    if (!alpha) return 0;
    return ((alpha+pixels/2)/pixels)<<24 | ((rgb[2]+alpha/2)/alpha)<<16 |
           ((rgb[1]+alpha/2)/alpha)<<8 | ((rgb[0]+alpha/2)/alpha);
}
}
