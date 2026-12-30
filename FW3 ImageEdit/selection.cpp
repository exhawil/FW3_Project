#include "selection.hpp"
#include "document.hpp"
#include "raster_simd.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace edit {
namespace {
constexpr std::wstring_view shapes[] = {L"rect",L"ellipse",L"lasso",L"wand",L"all",L"invert",L"clear",L"grow",
    L"shrink",L"alpha",L"layer-bounds",L"border",L"round",L"fill-holes",L"luma"};
static_assert(std::size(shapes)==unsigned(Shape::luma)+1);
constexpr std::wstring_view modes[] = {L"replace",L"add",L"subtract",L"intersect",L"xor"};

std::vector<std::wstring_view> split(std::wstring_view input,wchar_t delimiter) {
    std::vector<std::wstring_view> values;
    while (true) {
        const auto p=input.find(delimiter);
        values.push_back(input.substr(0,p));
        if (p==input.npos) return values;
        input.remove_prefix(p+1);
    }
}

int number(std::wstring_view value,int low,int high) {
    size_t used{};
    const int result=std::stoi(std::wstring(value),&used);
    if (used!=value.size() || result<low || result>high)
        throw std::invalid_argument("Selection value out of range");
    return result;
}

Selection masked(RECT r) {
    Selection sel{r,r,{},{}};
    if (!IsRectEmpty(&r)) sel.mask.resize(size_t(r.right-r.left)*(r.bottom-r.top));
    return sel;
}

uint8_t* row(Selection& sel,int y) {
    return sel.mask.data()+size_t(y-sel.storage.top)*(sel.storage.right-sel.storage.left);
}

void fill(Selection& sel,int y,int x1,int x2) {
    const auto a=std::max(int(sel.storage.left),x1), b=std::min(int(sel.storage.right),x2);
    if (a<b) std::fill(row(sel,y)+(a-sel.storage.left),row(sel,y)+(b-sel.storage.left),uint8_t{1});
}

Selection alpha_selection(const Layer& layer,int threshold,std::stop_token stop,RECT area,bool single=false) {
    if(!layer.image||!layer.opacity||IsRectEmpty(&area)) return {};
    // Invert the compositor's two rounded alpha multiplications once for the entire selection.
    const unsigned required=(threshold*100-50+layer.opacity-1)/layer.opacity;
    if(required>255) return {};
    const auto mask=layer.effective_mask();
    if(!mask) {
        bool solid=true;
        const auto minimum=_mm_set1_epi32(required);
        for(int y=area.top;y<area.bottom&&solid;++y) {
            if(stop.stop_requested()) return {};
            const auto input=layer.image->row(y);
            int x=area.left;
            for(;x+4<=area.right;x+=4) {
                const auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+x));
                if(_mm_movemask_epi8(_mm_cmpgt_epi32(minimum,_mm_srli_epi32(pixels,24)))) {
                    solid=false;
                    break;
                }
            }
            if(solid) solid=std::all_of(input+x,input+area.right,[=](Pixel p){return (p>>24)>=required;});
        }
        if(solid) return {area,{},{},{}};
    }
    const unsigned product=required*255-127;
    // No eight-connected path can cross a completely transparent row.
    // Detect separated islands before allocating the full automatic selection.
    if(single) {
        bool seen=false,gap=false;
        for(int y=area.top;y<area.bottom;++y) {
            if(stop.stop_requested()) return {};
            const auto input=layer.image->row(y);
            const auto alpha=mask?mask->row(y):nullptr;
            int x=area.left;
            if(!alpha) {
                const auto limit=_mm_set1_epi32(required-1);
                for(;x+4<=area.right;x+=4) {
                    const auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+x));
                    if(_mm_movemask_epi8(_mm_cmpgt_epi32(_mm_srli_epi32(pixels,24),limit))) break;
                }
            }
            while(x<area.right&&(input[x]>>24)*(alpha?layer.mask_alpha(alpha[x]):255)<product) ++x;
            if(x==area.right) gap=seen;
            else if(gap) return {};
            else seen=true;
        }
        if(!seen) return {};
    }
    auto result=masked(area);
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto input=layer.image->row(y);
        const auto output=row(result,y);
        if(mask) {
            const auto alpha=mask->row(y);
            for(int x=area.left;x<area.right;++x) output[x-area.left]=(input[x]>>24)*layer.mask_alpha(alpha[x])>=product;
        } else std::transform(input+area.left,input+area.right,output,[=](Pixel p){return (p>>24)>=required;});
    }
    return result;
}

Selection luma_selection(const Image& image,RECT area,const Layer* layer,int opacity,
                         const SelectionOp& op,std::stop_token stop) {
    if(!opacity||IsRectEmpty(&area)) return {};
    const unsigned required=(50+opacity-1)/opacity;
    const unsigned product=required*255-127;
    const auto mask=layer?layer->effective_mask():nullptr;
    auto result=masked(area);
    const auto matches=[&](Pixel pixel) {
        const int luma=pixel_brightness(pixel);
        return luma>=op.minimumLuma&&luma<=op.maximumLuma;
    };
    const auto zero=_mm_setzero_si128();
    const auto weight=_mm_setr_epi16(19,183,54,0,19,183,54,0);
    const auto rounding=_mm_set1_epi32(128);
    const auto low=_mm_set1_epi32(op.minimumLuma);
    const auto high=_mm_set1_epi32(op.maximumLuma);
    const auto alphaFloor=_mm_set1_epi32(int(required)-1);
    const auto pairs=[&](__m128i unpacked) {
        const auto partial=_mm_madd_epi16(unpacked,weight);
        const auto summed=_mm_add_epi32(partial,_mm_shuffle_epi32(partial,_MM_SHUFFLE(2,3,0,1)));
        return _mm_shuffle_epi32(summed,_MM_SHUFFLE(2,0,2,0));
    };
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto input=image.row(y);
        const auto output=row(result,y);
        if(mask) {
            const auto alpha=mask->row(y);
            for(int x=area.left;x<area.right;++x)
                output[x-area.left]=(input[x]>>24)*layer->mask_alpha(alpha[x])>=product&&matches(input[x]);
        } else {
            int x=area.left;
            for(;x+4<=area.right;x+=4) {
                const auto pixels=_mm_loadu_si128(reinterpret_cast<const __m128i*>(input+x));
                const auto sum=_mm_unpacklo_epi64(pairs(_mm_unpacklo_epi8(pixels,zero)),
                                                  pairs(_mm_unpackhi_epi8(pixels,zero)));
                const auto luma=_mm_srli_epi32(_mm_add_epi32(sum,rounding),8);
                const auto outside=_mm_or_si128(_mm_cmpgt_epi32(low,luma),_mm_cmpgt_epi32(luma,high));
                const auto alpha=_mm_cmpgt_epi32(_mm_srli_epi32(pixels,24),alphaFloor);
                const auto selected=_mm_andnot_si128(outside,alpha);
                const auto bytes=_mm_packs_epi16(_mm_packs_epi32(selected,zero),zero);
                const auto bits=_mm_cvtsi128_si32(bytes)&0x01010101;
                std::memcpy(output+(x-area.left),&bits,sizeof(bits));
            }
            for(;x<area.right;++x)
                output[x-area.left]=(input[x]>>24)>=required&&matches(input[x]);
        }
    }
    return result;
}

Selection polygon(RECT canvas,const SelectionOp& op,std::stop_token stop) {
    if (op.points.size()<3) return {};
    RECT bound{canvas.right,canvas.bottom,0,0};
    for (const auto p : op.points) {
        bound.left=std::min(bound.left,p.x);
        bound.right=std::max(bound.right,p.x+1);
        bound.top=std::min(bound.top,p.y);
        bound.bottom=std::max(bound.bottom,p.y+1);
    }
    if (!IntersectRect(&bound,&bound,&canvas)) return {};

    struct ScanEdge {LONG top,bottom;POINT start,delta;};
    std::vector<ScanEdge> edges;
    edges.reserve(op.points.size());
    auto previous=op.points.back();
    for(const auto point:op.points) {
        const LONG top=std::max(bound.top,std::min(previous.y,point.y));
        const LONG bottom=std::min(bound.bottom,std::max(previous.y,point.y));
        if(top<bottom) edges.push_back({top,bottom,previous,{point.x-previous.x,point.y-previous.y}});
        previous=point;
    }
    if(edges.empty()) return {};
    std::sort(edges.begin(),edges.end(),[](const auto& a,const auto& b){return a.top<b.top;});

    auto sel=masked(bound);
    std::vector<const ScanEdge*> active;
    active.reserve(edges.size());
    std::vector<double> intersections;
    intersections.reserve(edges.size());
    auto next=edges.begin();
    for (LONG y=edges.front().top;y<bound.bottom;++y) {
        if(stop.stop_requested()) return {};
        // Pixel centers at y + .5 cross edges on the half-open interval [top, bottom).
        std::erase_if(active,[y](const auto* edge){return edge->bottom<=y;});
        while(next!=edges.end()&&next->top==y) active.push_back(&*next++);
        if(active.empty()&&next==edges.end()) break;
        intersections.clear();
        const double scan=y+.5;
        for(const auto* edge:active)
            intersections.push_back(edge->start.x+
                (scan-edge->start.y)*edge->delta.x/double(edge->delta.y));
        std::sort(intersections.begin(),intersections.end());
        for (size_t i=1;i<intersections.size();i+=2)
            fill(sel,y,int(std::ceil(intersections[i-1]-.5)),int(std::ceil(intersections[i]-.5)));
    }
    return sel;
}

template<class Match,class Seeds>
bool flood_spans(Selection& selection,uint8_t mark,Match match,Seeds seeds,std::stop_token stop={},
                 bool diagonal=false,uint8_t unvisited=0) {
    const auto area=selection.storage;
    struct Span {int left,right,y;};
    std::vector<Span> work;
    const auto scan=[&](int left,int right,int y) {
        const auto pixels=row(selection,y);
        const auto available=[&](int x) {return pixels[x-area.left]==unvisited&&match(x,y);};
        for(int x=left;x<right;) {
            if(!available(x)) {++x;continue;}
            int first=x,last=x+1;
            while(first>area.left&&available(first-1)) --first;
            while(last<area.right&&available(last)) ++last;
            std::fill(pixels+(first-area.left),pixels+(last-area.left),mark);
            work.push_back({first,last,y});
            x=last;
        }
    };
    seeds(scan);
    while(!work.empty()) {
        if(stop.stop_requested()) return false;
        const auto span=work.back();
        work.pop_back();
        const int left=span.left-int(diagonal&&span.left>area.left);
        const int right=span.right+int(diagonal&&span.right<area.right);
        if(span.y>area.top) scan(left,right,span.y-1);
        if(span.y+1<area.bottom) scan(left,right,span.y+1);
    }
    return !stop.stop_requested();
}

Selection wand(RECT canvas,POINT seed,int tolerance,bool global,const Image* image,const Selection* clip,
               std::stop_token stop) {
    if(clip && !IntersectRect(&canvas,&canvas,&clip->bounds)) return {};
    if(!PtInRect(&canvas,seed) || (clip && !clip->contains(seed.x,seed.y))) return {};
    if((!image || tolerance==100) && (!clip || clip->mask.empty() || global))
        return clip && !clip->mask.empty()?*clip:Selection{canvas,{}, {},{}};
    const bool maskedClip=clip&&!clip->mask.empty();
    auto sel=masked(canvas);
    const auto reference=image?image->row(seed.y)[seed.x]:0;
    const int cutoff=tolerance*510/100,limit=cutoff*cutoff;
    const int alpha=int(reference>>24);
    const int target[]{int((reference&255)*alpha+127)/255,int(((reference>>8)&255)*alpha+127)/255,
                       int(((reference>>16)&255)*alpha+127)/255,alpha};
    const auto matches=[&](Pixel pixel) {
        if(pixel==reference) return true;
        const int opacity=int(pixel>>24);
        const int delta=opacity-alpha;
        int distance=delta*delta;
        for(int i=0;i<3;++i) {
            const int channel=int(((pixel>>(8*i))&255)*opacity+127)/255-target[i];
            distance+=channel*channel;
        }
        return distance<=limit;
    };
    const auto match=[&](int x,int y) {
        if(maskedClip && !*clip->mask_row(x,y)) return false;
        if(!image || tolerance==100) return true;
        return matches(image->row(y)[x]);
    };
    if (global) {
        const auto zero=_mm_setzero_si128();
        const auto maximum=_mm_set1_epi32(limit);
        const auto targetLanes=_mm_setr_epi16(short(target[0]),short(target[1]),short(target[2]),short(target[3]),
                                              short(target[0]),short(target[1]),short(target[2]),short(target[3]));
        const auto squared=[&](__m128i channels) {
            const auto delta=_mm_sub_epi16(premultiply_bgra16(channels),targetLanes);
            const auto halves=_mm_madd_epi16(delta,delta);
            const auto sums=_mm_add_epi32(halves,_mm_shuffle_epi32(halves,_MM_SHUFFLE(2,3,0,1)));
            return _mm_shuffle_epi32(sums,_MM_SHUFFLE(2,0,2,0));
        };
        for(int y=canvas.top;y<canvas.bottom;++y) {
            if(stop.stop_requested()) return {};
            const auto output=row(sel,y);
            const auto source=image->row(y)+canvas.left;
            const auto allowed=maskedClip?clip->mask_row(canvas.left,y):nullptr;
            const int width=canvas.right-canvas.left;
            int x=0;
            for(;x+4<=width;x+=4) {
                const auto input=_mm_loadu_si128(reinterpret_cast<const __m128i*>(source+x));
                const auto distance=_mm_unpacklo_epi64(squared(_mm_unpacklo_epi8(input,zero)),
                                                       squared(_mm_unpackhi_epi8(input,zero)));
                const auto misses=_mm_cmpgt_epi32(distance,maximum);
                const auto packed=_mm_packs_epi16(_mm_packs_epi32(misses,zero),zero);
                auto bits=~_mm_cvtsi128_si32(packed)&0x01010101;
                if(allowed) {
                    int selected;
                    std::memcpy(&selected,allowed+x,sizeof(selected));
                    bits&=selected;
                }
                std::memcpy(output+x,&bits,sizeof(bits));
            }
            for(;x<width;++x) output[x]=(!allowed||allowed[x])&&matches(source[x]);
        }
    } else if(!flood_spans(sel,1,match,[&](auto scan) {scan(seed.x,seed.x+1,seed.y);},stop)) return {};
    return sel;
}

Selection make_shape(RECT canvas,const SelectionOp& op,const Image* image,std::stop_token stop) {
    if (op.shape==Shape::all) return {canvas,{}, {},{}};
    if (op.shape==Shape::lasso) return polygon(canvas,op,stop);
    if (op.shape==Shape::wand) return op.points.empty()?Selection{}:
        wand(canvas,op.points.front(),op.tolerance,op.global,image,nullptr,stop);
    RECT bounds{};
    if (!IntersectRect(&bounds,&op.area,&canvas)) return {};
    if (op.shape==Shape::rectangle) return {bounds,{}, {},{}};
    auto sel=masked(bounds);
    const double rx=(op.area.right-op.area.left)/2.0,ry=(op.area.bottom-op.area.top)/2.0;
    const double cx=op.area.left+rx,cy=op.area.top+ry;
    for(int y=bounds.top;y<bounds.bottom;++y) {
        const double dy=(y+.5-cy)/ry;
        const double dx=rx*std::sqrt(std::max(0.0,1-dy*dy));
        fill(sel,y,int(std::ceil(cx-dx-.5)),int(std::floor(cx+dx-.5))+1);
    }
    return sel;
}

void finish_mask(Selection& sel,bool outline=true,std::stop_token stop={}) {
    if(sel.mask.empty()) return;
    const auto r=sel.storage;
    RECT used{r.right,r.bottom,r.left,r.top};
    bool solid=true;
    for(int y=r.top;y<r.bottom;++y) {
        if(stop.stop_requested()) return;
        const uint8_t* pixels=row(sel,y);
        const auto end=pixels+(r.right-r.left);
        const auto first=static_cast<const uint8_t*>(std::memchr(pixels,1,end-pixels));
        if(!first) continue;
        const auto last=std::find(std::make_reverse_iterator(end),std::make_reverse_iterator(first),uint8_t{1}).base();
        const auto left=LONG(first-pixels+r.left),right=LONG(last-pixels+r.left);
        // A solid rectangle requires consecutive rows with the same filled interval.
        if(solid) {
            const bool firstRow=used.top==r.bottom;
            solid=(firstRow||(used.bottom==y&&used.left==left&&used.right==right))&&
                  !std::memchr(first,0,last-first);
        }
        used.left=std::min(used.left,left);
        used.right=std::max(used.right,right);
        used.top=std::min(used.top,LONG(y));
        used.bottom=y+1;
    }
    const bool noPixels=used.top==r.bottom;
    sel.bounds=noPixels?RECT{}:used;
    if(noPixels||solid) {
        sel.mask=std::vector<uint8_t>{};
        sel.storage={};
        return;
    }
    if(!outline) return;
    constexpr size_t edgeLimit=16384;
    const int width=used.right-used.left;
    std::vector<uint8_t> empty(width,0);
    const uint8_t* previous=empty.data();
    std::vector<int> starts(width+1,-1), open, transitions;
    const auto append=[&](Edge edge) {
        if(sel.edges.size()==edgeLimit) return false;
        sel.edges.push_back(edge);
        return true;
    };
    for(int y=used.top;y<=used.bottom;++y) {
        if(stop.stop_requested()) return;
        const auto pixels=y==used.bottom?empty.data():row(sel,y)+(used.left-r.left);
        if(std::memcmp(previous,pixels,size_t(width))==0) continue;
        const auto end=pixels+width;
        for(int x=0;x<width;) {
            if(previous[x]==pixels[x])
                x=int(std::mismatch(pixels+x,end,previous+x).first-pixels);
            if(x==width) break;
            const int begin=x++;
            while(x<width && previous[x]!=pixels[x]) ++x;
            if(!append({{used.left+begin,y},{used.left+x,y}})) {sel.edges.clear();return;}
        }
        transitions.clear();
        auto at=pixels;
        while((at=std::find(at,end,uint8_t{1}))!=end) {
            transitions.push_back(int(at-pixels));
            at=std::find(at,end,uint8_t{0});
            transitions.push_back(int(at-pixels));
        }
        for(const int x : transitions) if(starts[x]<0) starts[x]=y;
        auto next=transitions.begin();
        for(const int x : open) {
            while(next!=transitions.end()&&*next<x) ++next;
            if(next==transitions.end()||*next!=x) {
                if(!append({{used.left+x,starts[x]},{used.left+x,y}})) {sel.edges.clear();return;}
                starts[x]=-1;
            }
        }
        open.swap(transitions);
        previous=pixels;
    }
}

template<class Distance>
Selection resize_selection_mask(const Selection& previous,RECT area,int radius,bool grow,std::stop_token stop) {
    // Grow measures distance to selected pixels. Shrink measures distance to holes.
    const auto base=previous.bounds,work=grow?area:base;
    const int width=work.right-work.left,height=work.bottom-work.top;
    const int sourceWidth=base.right-base.left;
    const auto limit=Distance(radius+1);
    auto vertical=std::make_unique_for_overwrite<Distance[]>(size_t(width)*height);
    const auto distanceRow=[&](int y){return vertical.get()+size_t(y)*width;};
    const auto ones=_mm_set1_epi8(1),caps=_mm_set1_epi8(static_cast<char>(limit));
    for(int y=0;y<height;++y) {
        if(stop.stop_requested()) return {};
        const auto dest=distanceRow(y);
        if(!y) std::fill_n(dest,width,limit);
        else {
            const auto above=distanceRow(y-1);
            int x=0;
            if constexpr(sizeof(Distance)==1) {
                for(;x+16<=width;x+=16) {
                    const auto prior=_mm_loadu_si128(reinterpret_cast<const __m128i*>(above+x));
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(dest+x),_mm_min_epu8(caps,_mm_adds_epu8(prior,ones)));
                }
            }
            for(;x<width;++x) dest[x]=Distance(std::min<int>(limit,above[x]+1));
        }
        const int gy=work.top+y;
        if(gy<base.top||gy>=base.bottom) continue;
        const auto src=previous.mask_row(base.left,gy);
        const auto inside=dest+(base.left-work.left);
        int x=0;
        if constexpr(sizeof(Distance)==1) {
            const auto sourceValue=_mm_set1_epi8(grow?1:0);
            for(;x+16<=sourceWidth;x+=16) {
                const auto coverage=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+x));
                const auto value=_mm_loadu_si128(reinterpret_cast<const __m128i*>(inside+x));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(inside+x),
                    _mm_andnot_si128(_mm_cmpeq_epi8(coverage,sourceValue),value));
            }
        }
        for(;x<sourceWidth;++x) if(bool(src[x])==grow) inside[x]=0;
    }
    for(int y=height-2;y>=0;--y) {
        if(stop.stop_requested()) return {};
        const auto current=distanceRow(y),below=distanceRow(y+1);
        int x=0;
        if constexpr(sizeof(Distance)==1) {
            for(;x+16<=width;x+=16) {
                const auto down=_mm_loadu_si128(reinterpret_cast<const __m128i*>(below+x));
                const auto here=_mm_loadu_si128(reinterpret_cast<const __m128i*>(current+x));
                _mm_storeu_si128(reinterpret_cast<__m128i*>(current+x),_mm_min_epu8(here,_mm_adds_epu8(down,ones)));
            }
        }
        for(;x<width;++x) current[x]=Distance(std::min<int>(current[x],below[x]+1));
    }

    auto result=masked(area);
    const int first=area.left-work.left,last=area.right-work.left;
    struct Span {int left,right;};
    std::vector<Span> spans;
    std::array<int,selectionRadiusLimit+1> reach;
    for(int d=0;d<=radius;++d) reach[d]=int(std::sqrt(radius*radius-d*d));
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto v=distanceRow(y-work.top);
        // A run of equal vertical distances covers one contiguous horizontal span.
        // Its centers follow the previous runs, so overlaps can only affect the tail.
        spans.clear();
        for(int start=0;start<width;) {
            const auto distance=v[start];
            int end=start+1;
            if constexpr(sizeof(Distance)==1) {
                const auto expected=_mm_set1_epi8(static_cast<char>(distance));
                for(;end+16<=width;end+=16) {
                    const auto block=_mm_loadu_si128(reinterpret_cast<const __m128i*>(v+end));
                    const auto changed=unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(block,expected)))^0xffffu;
                    if(changed) {end+=std::countr_zero(changed);break;}
                }
            }
            while(end<width&&v[end]==distance) ++end;
            if(distance<=radius) {
                int left=std::max(first,start-reach[distance]),right=std::min(last,end+reach[distance]);
                if(left<right) {
                    while(!spans.empty()&&spans.back().right>=left) {
                        left=std::min(left,spans.back().left);
                        right=std::max(right,spans.back().right);
                        spans.pop_back();
                    }
                    spans.push_back({left,right});
                }
            }
            start=end;
        }
        const auto output=row(result,y);
        if(!grow) std::fill_n(output,last-first,uint8_t{1});
        for(const auto [left,right]:spans) std::fill(output+(left-first),output+(right-first),uint8_t(grow));
    }
    return result;
}

Selection resize_selection(RECT canvas,const Selection& previous,int radius,bool grow,std::stop_token stop) {
    const auto base=previous.bounds;
    auto area=base;
    InflateRect(&area,grow?radius:-radius,grow?radius:-radius);
    if(!IntersectRect(&area,&area,&canvas)) return {};
    if(previous.mask.empty()) {
        if(!grow) return {area,{},{},{}};
        const auto span=[&](int y) {
            const int dy=std::max({0,int(base.top)-y,y-int(base.bottom)+1});
            return int(std::sqrt(radius*radius-dy*dy));
        };
        const int inset=std::min(span(area.top),span(area.bottom-1));
        if(base.left-inset<=area.left&&base.right+inset>=area.right) return {area,{},{},{}};
        auto result=masked(area);
        for(int y=area.top;y<area.bottom;++y) {
            if(stop.stop_requested()) return {};
            const int reach=span(y);
            fill(result,y,base.left-reach,base.right+reach);
        }
        return result;
    }

    return radius<255?resize_selection_mask<uint8_t>(previous,area,radius,grow,stop):
        resize_selection_mask<uint16_t>(previous,area,radius,grow,stop);
}
}

Selection match_region(RECT canvas,POINT seed,int tolerance,bool global,const Image* image,const Selection* clip,
                       std::stop_token stop) {
    auto region=wand(canvas,seed,tolerance,global,image,clip,stop);
    finish_mask(region,false,stop);
    if(stop.stop_requested()) return {};
    return region;
}

static size_t rectangle_pixels(RECT area) {
    return IsRectEmpty(&area)?0:size_t(area.right-area.left)*(area.bottom-area.top);
}

static std::optional<RECT> solid_difference(RECT first,RECT second,size_t intersection) {
    RECT result{};
    SubtractRect(&result,&first,&second);
    if(rectangle_pixels(result)==rectangle_pixels(first)-intersection) return result;
    return std::nullopt;
}

static std::optional<RECT> solid_combination(RECT first,RECT second,Combine mode) {
    if(mode==Combine::replace) return second;
    RECT overlap{};
    IntersectRect(&overlap,&first,&second);
    if(mode==Combine::intersect) return overlap;
    const auto shared=rectangle_pixels(overlap);
    if(mode==Combine::subtract) return solid_difference(first,second,shared);
    const auto firstPixels=rectangle_pixels(first),secondPixels=rectangle_pixels(second);
    if(mode==Combine::toggle&&shared) {
        if(shared==firstPixels) return solid_difference(second,first,shared);
        if(shared==secondPixels) return solid_difference(first,second,shared);
        return std::nullopt;
    }
    RECT bound{};
    UnionRect(&bound,&first,&second);
    if(rectangle_pixels(bound)==firstPixels+secondPixels-shared) return bound;
    return std::nullopt;
}

static SelectionPtr rectangle_selection(RECT area) {
    return IsRectEmpty(&area)?nullptr:std::make_shared<Selection>(Selection{area,{},{},{}});
}

static Selection combine_masks(const Selection& first,const Selection& second,RECT area,Combine mode,
                               std::stop_token stop) {
    auto result=masked(area);
    if(result.mask.empty()) return result;
    RECT previous{},incoming{};
    IntersectRect(&previous,&area,&first.bounds);
    IntersectRect(&incoming,&area,&second.bounds);
    // For an intersection with a solid rectangle, only the other operand needs copying.
    const auto& base=mode==Combine::intersect&&first.mask.empty()?second:first;
    for(int y=previous.top;y<previous.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto output=row(result,y)+(previous.left-area.left);
        const int width=previous.right-previous.left;
        if(base.mask.empty()) std::fill_n(output,width,uint8_t{1});
        else std::copy_n(base.mask_row(previous.left,y),width,output);
    }
    if(IsRectEmpty(&incoming)) return result;
    const auto mix=[&]<Combine operation>() {
        const int width=incoming.right-incoming.left;
        for(int y=incoming.top;y<incoming.bottom;++y) {
            if(stop.stop_requested()) return;
            const auto output=row(result,y)+(incoming.left-area.left);
            if(second.mask.empty()) {
                if constexpr(operation==Combine::add) std::fill_n(output,width,uint8_t{1});
                if constexpr(operation==Combine::subtract) std::fill_n(output,width,uint8_t{0});
                if constexpr(operation==Combine::toggle)
                    std::transform(output,output+width,output,[](uint8_t a){return uint8_t(a^1);});
            } else {
                const auto input=second.mask_row(incoming.left,y);
                std::transform(output,output+width,input,output,[](uint8_t a,uint8_t b) {
                    if constexpr(operation==Combine::add) return uint8_t(a|b);
                    else if constexpr(operation==Combine::intersect) return uint8_t(a&b);
                    else if constexpr(operation==Combine::subtract) return uint8_t(a&(b^1));
                    else return uint8_t(a^b);
                });
            }
        }
    };
    switch(mode) {
    case Combine::add:mix.template operator()<Combine::add>();break;
    case Combine::intersect:
        if(!first.mask.empty()&&!second.mask.empty()) mix.template operator()<Combine::intersect>();
        break;
    case Combine::subtract:mix.template operator()<Combine::subtract>();break;
    case Combine::toggle:mix.template operator()<Combine::toggle>();break;
    default:break;
    }
    return result;
}

static SelectionPtr combine_selection(Selection next,const SelectionPtr& previous,Combine mode,std::stop_token stop) {
    if(stop.stop_requested()) return {};
    if(mode!=Combine::replace&&previous) {
        const bool rectangles=next.mask.empty()&&previous->mask.empty();
        if(rectangles) {
            if(auto solid=solid_combination(previous->bounds,next.bounds,mode)) return rectangle_selection(*solid);
        }
        RECT overlap{};
        IntersectRect(&overlap,&previous->bounds,&next.bounds);
        if(IsRectEmpty(&overlap)) {
            if(mode==Combine::intersect) return {};
            if(mode==Combine::subtract||IsRectEmpty(&next.bounds)) return previous;
        }
        RECT area{};
        if(mode==Combine::intersect) area=overlap;
        else if(mode==Combine::subtract) area=previous->bounds;
        else UnionRect(&area,&previous->bounds,&next.bounds);
        next=combine_masks(*previous,next,area,mode,stop);
    } else if(mode==Combine::subtract || mode==Combine::intersect) return {};
    finish_mask(next,true,stop);
    if(stop.stop_requested()||IsRectEmpty(&next.bounds)) return {};
    return std::make_shared<Selection>(std::move(next));
}

static SelectionPtr border_selection(RECT canvas,const Selection& previous,int width,std::stop_token stop) {
    const auto inner=resize_selection(canvas,previous,(width+1)/2,false,stop);
    if(stop.stop_requested()) return {};
    auto outer=width>1?resize_selection(canvas,previous,width/2,true,stop):
        Selection{previous.bounds,previous.storage,previous.mask,{}};
    if(stop.stop_requested()) return {};
    RECT overlap{};
    if(IntersectRect(&overlap,&outer.bounds,&inner.bounds)) {
        if(outer.mask.empty()) {
            // Solid outer and inner rectangles can be drawn as row spans.
            outer=masked(outer.bounds);
            for(int y=outer.bounds.top;y<outer.bounds.bottom;++y) {
                if(stop.stop_requested()) return {};
                if(y>=overlap.top&&y<overlap.bottom) {
                    fill(outer,y,outer.bounds.left,overlap.left);
                    fill(outer,y,overlap.right,outer.bounds.right);
                } else fill(outer,y,outer.bounds.left,outer.bounds.right);
            }
        } else for(int y=overlap.top;y<overlap.bottom;++y) {
            if(stop.stop_requested()) return {};
            const auto output=row(outer,y)+(overlap.left-outer.storage.left);
            const auto count=overlap.right-overlap.left;
            if(inner.mask.empty()) std::fill_n(output,count,uint8_t{0});
            else {
                const auto mask=inner.mask_row(overlap.left,y);
                std::transform(output,output+count,mask,output,
                    [](uint8_t outside,uint8_t inside) {return uint8_t(outside&(1u^inside));});
            }
        }
    }
    return combine_selection(std::move(outer),nullptr,Combine::replace,stop);
}

static SelectionPtr round_selection(RECT canvas,const Selection& previous,int radius,std::stop_token stop) {
    if(!previous.mask.empty()) {
        const auto inner=resize_selection(canvas,previous,radius,false,stop);
        if(stop.stop_requested()||IsRectEmpty(&inner.bounds)) return {};
        auto rounded=resize_selection(canvas,inner,radius,true,stop);
        return combine_selection(std::move(rounded),nullptr,Combine::replace,stop);
    }
    const auto area=previous.bounds;
    radius=std::min(radius,int(std::min(area.right-area.left,area.bottom-area.top)/2));
    const auto inset=[&](int y) {
        const double dy=std::max({0.0,area.top+radius-y-.5,y+.5-(area.bottom-radius)});
        if(!dy) return 0;
        return std::max(0,int(std::ceil(radius-.5-std::sqrt(radius*radius-dy*dy))));
    };
    int margin=inset(area.top);
    if(!margin) return rectangle_selection(area);
    auto rounded=masked(area);
    const auto horizontal=[&](int x1,int x2,int y) {
        rounded.edges.push_back({{std::min(x1,x2),y},{std::max(x1,x2),y}});
    };
    int start=area.top;
    const auto sides=[&](int bottom) {
        const int left=area.left+margin,right=area.right-margin;
        rounded.edges.push_back({{left,start},{left,bottom}});
        rounded.edges.push_back({{right,start},{right,bottom}});
    };
    horizontal(area.left+margin,area.right-margin,area.top);
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto next=inset(y);
        if(next!=margin) {
            sides(y);
            horizontal(area.left+margin,area.left+next,y);
            horizontal(area.right-margin,area.right-next,y);
            start=y;
            margin=next;
        }
        fill(rounded,y,area.left+margin,area.right-margin);
    }
    sides(area.bottom);
    horizontal(area.left+margin,area.right-margin,area.bottom);
    return std::make_shared<Selection>(std::move(rounded));
}

static SelectionPtr fill_selection_holes(const SelectionPtr& previous,std::stop_token stop) {
    if(!previous) throw std::invalid_argument("Make a selection before filling its holes");
    if(previous->mask.empty()) return previous;
    const auto area=previous->bounds;
    const auto width=area.right-area.left;
    auto result=masked(area);
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        std::copy_n(previous->mask_row(area.left,y),width,row(result,y));
    }
    constexpr uint8_t exterior=2;
    if(!flood_spans(result,exterior,[](int,int) {return true;},[&](auto scan) {
        scan(area.left,area.right,area.top);
        scan(area.left,area.right,area.bottom-1);
        for(int y=area.top+1;y<area.bottom-1&&!stop.stop_requested();++y) {
            scan(area.left,area.left+1,y);
            scan(area.right-1,area.right,y);
        }
    },stop)) return {};
    const auto firstHole=std::find(result.mask.begin(),result.mask.end(),uint8_t{0});
    if(firstHole==result.mask.end()) return previous;
    if(std::find(result.mask.begin(),result.mask.end(),exterior)==result.mask.end()) return rectangle_selection(area);
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        const auto pixels=row(result,y);
        std::transform(pixels,pixels+width,pixels,[](uint8_t value) {return uint8_t(value!=exterior);});
    }
    return combine_selection(std::move(result),nullptr,Combine::replace,stop);
}

std::optional<SelectionPtr> simple_selection(RECT canvas,const SelectionPtr& previous,const SelectionOp& op) {
    RECT result{};
    if(op.shape==Shape::clear) return SelectionPtr{};
    if(op.shape==Shape::invert) {
        if(!previous) result=canvas;
        else {
            if(!previous->mask.empty()) return std::nullopt;
            const auto solid=solid_combination(canvas,previous->bounds,Combine::subtract);
            if(!solid) return std::nullopt;
            result=*solid;
        }
    } else if(op.shape==Shape::rectangle||op.shape==Shape::all) {
        const auto area=op.shape==Shape::all?canvas:op.area;
        IntersectRect(&result,&canvas,&area);
        if(op.combine!=Combine::replace&&previous) {
            if(!previous->mask.empty()) {
                RECT overlap{};
                if(!IntersectRect(&overlap,&previous->bounds,&result)) {
                    if(op.combine==Combine::intersect) return SelectionPtr{};
                    if(op.combine==Combine::subtract||IsRectEmpty(&result)) return previous;
                } else if(EqualRect(&overlap,&previous->bounds)) {
                    if(op.combine==Combine::intersect) return previous;
                    if(op.combine==Combine::subtract) return SelectionPtr{};
                    if(op.combine==Combine::add) return rectangle_selection(result);
                }
                return std::nullopt;
            }
            const auto solid=solid_combination(previous->bounds,result,op.combine);
            if(!solid) return std::nullopt;
            result=*solid;
        } else if(!previous&&(op.combine==Combine::subtract||op.combine==Combine::intersect)) return SelectionPtr{};
    } else return std::nullopt;
    return rectangle_selection(result);
}

SelectionPtr select_region(RECT canvas,const SelectionPtr& previous,const SelectionOp& op,const Image* image,
                           std::stop_token stop) {
    if(stop.stop_requested()) return {};
    if(auto result=simple_selection(canvas,previous,op)) return std::move(*result);
    if(selection_uses_distance(op.shape)) {
        if(!previous) throw std::invalid_argument("Make a selection before modifying its boundary");
        auto next=op.shape==Shape::border?border_selection(canvas,*previous,op.radius,stop):
            op.shape==Shape::roundCorners?round_selection(canvas,*previous,op.radius,stop):
            combine_selection(resize_selection(canvas,*previous,op.radius,op.shape==Shape::grow,stop),
                              nullptr,Combine::replace,stop);
        if(!next&&!stop.stop_requested()) throw std::invalid_argument("Selection would become empty");
        return next;
    }
    if(op.shape==Shape::invert)
        return combine_selection(Selection{canvas,{},{},{}},previous,Combine::toggle,stop);
    return combine_selection(make_shape(canvas,op,image,stop),previous,op.combine,stop);
}

// Use the effective alpha mask as the visit map. Without a click only a
// single connected object can be selected unambiguously.
static Selection alpha_component_in(RECT region,const Layer& layer,int threshold,std::optional<POINT> seed,std::stop_token stop) {
    auto result=alpha_selection(layer,threshold,stop,region,!seed);
    if(seed&&!result.contains(seed->x,seed->y)) return {};
    if(result.mask.empty()) return result;
    const auto area=result.storage;
    POINT start{};
    if(seed) start=*seed;
    else {
        const auto first=std::find(result.mask.begin(),result.mask.end(),uint8_t{1});
        if(first==result.mask.end()) return {};
        const auto offset=first-result.mask.begin();
        const auto width=area.right-area.left;
        start={area.left+LONG(offset%width),area.top+LONG(offset/width)};
    }
    constexpr uint8_t visited=2;
    if(!flood_spans(result,visited,[](int,int){return true;},[&](auto scan) {
        scan(start.x,start.x+1,start.y);
    },stop,true,1)) return {};
    if(!seed&&std::find(result.mask.begin(),result.mask.end(),uint8_t{1})!=result.mask.end()) return {};
    for(auto& value:result.mask) value=uint8_t(value==visited);
    return result;
}

static Selection alpha_component(const Layer& layer,int threshold,std::optional<POINT> seed,std::stop_token stop) {
    const auto full=layer.content;
    if(!seed) return alpha_component_in(full,layer,threshold,seed,stop);
    if(!PtInRect(&full,*seed)) return {};
    // A component that does not touch a clipped side cannot continue outside it.
    // Grow only through touched sides, including diagonals at the corners.
    RECT region{std::max(full.left,seed->x-64),std::max(full.top,seed->y-64),
                std::min(full.right,seed->x+65),std::min(full.bottom,seed->y+65)};
    for(;;) {
        auto result=alpha_component_in(region,layer,threshold,seed,stop);
        finish_mask(result,false,stop);
        if(stop.stop_requested()||IsRectEmpty(&result.bounds)) return {};
        const auto used=result.bounds;
        const LONG dx=3*(region.right-region.left),dy=3*(region.bottom-region.top);
        const auto before=region;
        if(used.left==region.left) region.left=std::max(full.left,region.left-dx);
        if(used.right==region.right) region.right=std::min(full.right,region.right+dx);
        if(used.top==region.top) region.top=std::max(full.top,region.top-dy);
        if(used.bottom==region.bottom) region.bottom=std::min(full.bottom,region.bottom+dy);
        if(!EqualRect(&region,&before)) continue;
        if(result.mask.empty()||EqualRect(&region,&used)) return result;
        auto compact=masked(used);
        for(int y=used.top;y<used.bottom;++y) {
            if(stop.stop_requested()) return {};
            std::copy_n(result.mask_row(used.left,y),used.right-used.left,row(compact,y));
        }
        return compact;
    }
}

SelectionPtr select_raster_object(const Document& doc,std::optional<POINT> seed) {
    if(!raster_object(doc,doc.active)) return {};
    return combine_selection(alpha_component(doc.current(),1,seed,{}),nullptr,Combine::replace,{});
}

SelectionPtr select_document(const Document& doc,const SelectionPtr& previous,const SelectionOp& op,
                             const Image* merged,std::stop_token stop) {
    if(op.shape==Shape::fillHoles) return fill_selection_holes(previous,stop);
    if(op.shape==Shape::layerBounds) {
        if(stop.stop_requested()) return {};
        auto bounds=rectangle_selection(layer_selection_bounds(doc));
        if(!bounds) throw std::invalid_argument("The active layer has no bounds on the canvas");
        return bounds;
    }
    if(op.shape==Shape::alpha||op.shape==Shape::luma) {
        const auto& layer=doc.current();
        Selection source;
        if(op.shape==Shape::alpha) source=op.points.empty()?alpha_selection(layer,op.minimumAlpha,stop,layer.content):
            alpha_component(layer,op.minimumAlpha,op.points.front(),stop);
        else if(op.merged) {
            const auto compositeImage=merged?nullptr:composite(doc);
            source=luma_selection(merged?*merged:*compositeImage,doc.bounds(),nullptr,100,op,stop);
        } else if(layer.image) source=luma_selection(*layer.image,layer.content,&layer,layer.opacity,op,stop);
        auto next=combine_selection(std::move(source),previous,op.combine,stop);
        if(!next&&!stop.stop_requested()) throw std::invalid_argument("Selection would become empty");
        return next;
    }
    const auto compositeImage=op.shape==Shape::wand&&op.merged&&!merged?composite(doc):nullptr;
    const auto source=op.merged?(merged?merged:compositeImage.get()):doc.current().image.get();
    return select_region(doc.bounds(),previous,op,source,stop);
}

std::optional<POINT> integer_translation(const Affine& m) {
    if(m[0]!=1||m[1]!=0||m[2]!=0||m[3]!=1||m[4]!=std::round(m[4])||m[5]!=std::round(m[5]))
        return std::nullopt;
    return POINT{LONG(m[4]),LONG(m[5])};
}

SelectionPtr shift_selection(RECT canvas,const Selection* previous,POINT delta) {
    if(!previous) return {};
    auto area=previous->bounds;
    OffsetRect(&area,delta.x,delta.y);
    if(!IntersectRect(&area,&area,&canvas)) return {};
    Selection shifted{area,{}, {},{}};
    if(!previous->mask.empty()) {
        shifted=masked(area);
        for(int y=area.top;y<area.bottom;++y) for(int x=area.left;x<area.right;++x)
            row(shifted,y)[x-area.left]=previous->contains(x-delta.x,y-delta.y);
        finish_mask(shifted);
    }
    if(IsRectEmpty(&shifted.bounds)) return {};
    return std::make_shared<Selection>(std::move(shifted));
}

SelectionPtr restore_selection(RECT bounds,std::vector<uint8_t> mask) {
    Selection selection{bounds,bounds,std::move(mask),{}};
    if(!selection.mask.empty()) finish_mask(selection);
    if(IsRectEmpty(&selection.bounds)) throw std::runtime_error("Invalid saved selection coverage");
    return std::make_shared<Selection>(std::move(selection));
}

SelectionMapping::SelectionMapping(RECT canvas,RECT source,const Affine& m) {
    const double a=m[0],b=m[1],c=m[2],d=m[3],x=m[4],y=m[5],det=a*d-b*c;
    if(!std::isfinite(det)||std::abs(det)<1.e-9) throw std::invalid_argument("Selection transform must be invertible");
    inverse_={d/det,-b/det,-c/det,a/det,(c*y-d*x)/det,(b*x-a*y)/det};
    double loX=canvas.right,loY=canvas.bottom,hiX=canvas.left,hiY=canvas.top;
    for(const auto px:{source.left,source.right}) for(const auto py:{source.top,source.bottom}) {
        const double u=std::clamp(a*px+c*py+x,double(canvas.left),double(canvas.right));
        const double v=std::clamp(b*px+d*py+y,double(canvas.top),double(canvas.bottom));
        loX=std::min(loX,u);hiX=std::max(hiX,u);
        loY=std::min(loY,v);hiY=std::max(hiY,v);
    }
    bounds={LONG(std::floor(loX)),LONG(std::floor(loY)),LONG(std::ceil(hiX)),LONG(std::ceil(hiY))};
}

POINT SelectionMapping::source_at(int x,int y) const {
    const auto pixel=[](double value){return LONG(std::clamp(std::floor(value),-1.e9,1.e9));};
    double sx,sy;
    source_position(x,y,sx,sy);
    return {pixel(sx),pixel(sy)};
}

void SelectionMapping::source_position(int x,int y,double& sx,double& sy) const {
    const auto& m=inverse_;
    sx=(x+.5)*m[0]+(y+.5)*m[2]+m[4];
    sy=(x+.5)*m[1]+(y+.5)*m[3]+m[5];
}

SelectionPtr map_selection(const Selection& previous,const SelectionMapping& mapping,std::stop_token stop) {
    const auto area=mapping.bounds;
    if(IsRectEmpty(&area)) return {};
    auto result=masked(area);
    for(int y=area.top;y<area.bottom;++y) {
        if(stop.stop_requested()) return {};
        auto line=row(result,y);
        for(int x=area.left;x<area.right;++x) {
            const auto src=mapping.source_at(x,y);
            line[x-area.left]=previous.contains(src.x,src.y);
        }
    }
    finish_mask(result);
    if(IsRectEmpty(&result.bounds)) return {};
    return std::make_shared<Selection>(std::move(result));
}

SelectionOp parse_selection(std::wstring_view text) {
    const auto fields=split(text,L':');
    if(fields.empty() || !fields[0].starts_with(L"select-")) throw std::invalid_argument("Invalid selection command");
    const auto name=fields[0].substr(7);
    const auto shape=std::find(std::begin(shapes),std::end(shapes),name);
    if(shape==std::end(shapes)) throw std::invalid_argument("Unknown selection command");
    SelectionOp op;
    op.shape=Shape(shape-std::begin(shapes));
    if(selection_uses_distance(op.shape)) {
        if(fields.size()!=2) throw std::invalid_argument(
            "Use select-grow:RADIUS, select-shrink:RADIUS, select-border:WIDTH or select-round:RADIUS");
        op.radius=number(fields[1],1,selectionRadiusLimit);
        return op;
    }
    if(op.shape>=Shape::all&&op.shape!=Shape::alpha&&op.shape!=Shape::luma) {
        if(fields.size()!=1) throw std::invalid_argument("Unexpected selection argument");
        return op;
    }
    if(fields.size()!=3) throw std::invalid_argument("Use select-SHAPE:MODE:ARGS");
    const auto mode=std::find(std::begin(modes),std::end(modes),fields[1]);
    if(mode==std::end(modes)) throw std::invalid_argument("Unknown selection combine mode");
    op.combine=Combine(mode-std::begin(modes));
    if(op.shape==Shape::alpha) {
        const auto values=split(fields[2],L',');
        if(values.size()!=1&&values.size()!=3) throw std::invalid_argument("Use select-alpha:MODE:MIN[,X,Y]");
        op.minimumAlpha=number(values[0],1,255);
        if(values.size()==3) op.points.push_back({number(values[1],0,maxSide-1),number(values[2],0,maxSide-1)});
        return op;
    }
    if(op.shape==Shape::luma) {
        const auto values=split(fields[2],L',');
        if(values.size()!=3) throw std::invalid_argument("Use select-luma:MODE:MIN,MAX,MERGED");
        op.minimumLuma=number(values[0],0,255);
        op.maximumLuma=number(values[1],op.minimumLuma,255);
        op.merged=number(values[2],0,1)!=0;
        return op;
    }
    const auto coord=[](std::wstring_view arg){return number(arg,-maxSide,maxSide*2);};
    if(op.shape==Shape::lasso) {
        const auto points=split(fields[2],L';');
        if(points.size()<3 || points.size()>8192) throw std::invalid_argument("Lasso needs 3 to 8192 points");
        for(const auto p : points) {
            const auto xy=split(p,L',');
            if(xy.size()!=2) throw std::invalid_argument("Use lasso X,Y points");
            op.points.push_back({coord(xy[0]),coord(xy[1])});
        }
    } else {
        const auto args=split(fields[2],L',');
        if(op.shape==Shape::wand) {
            if(args.size()!=5) throw std::invalid_argument("Wand needs X,Y,TOLERANCE,GLOBAL,MERGED");
            op.points.push_back({coord(args[0]),coord(args[1])});
            op.tolerance=number(args[2],0,100);
            op.global=number(args[3],0,1)!=0;
            op.merged=number(args[4],0,1)!=0;
        } else {
            if(args.size()!=4) throw std::invalid_argument("Shape needs X,Y,WIDTH,HEIGHT");
            const int x=coord(args[0]),y=coord(args[1]);
            // Both endpoints may lie on opposite sides of the canvas.
            constexpr int span=maxSide*3+1;
            op.area={x,y,x+number(args[2],1,span),y+number(args[3],1,span)};
        }
    }
    return op;
}

std::wstring describe_selection(const SelectionOp& op) {
    auto result=L"select-"+std::wstring(shapes[unsigned(op.shape)]);
    if(selection_uses_distance(op.shape)) return result+L":"+std::to_wstring(op.radius);
    if(op.shape>=Shape::all&&op.shape!=Shape::alpha&&op.shape!=Shape::luma) return result;
    result+=L":"+std::wstring(modes[unsigned(op.combine)])+L":";
    if(op.shape==Shape::alpha) {
        result+=std::to_wstring(op.minimumAlpha);
        if(!op.points.empty()) result+=L","+std::to_wstring(op.points.front().x)+L","+std::to_wstring(op.points.front().y);
        return result;
    }
    if(op.shape==Shape::luma)
        return result+std::to_wstring(op.minimumLuma)+L","+std::to_wstring(op.maximumLuma)+L","+std::to_wstring(op.merged);
    if(op.shape==Shape::lasso || op.shape==Shape::wand) {
        for(size_t i=0;i<op.points.size();++i) {
            if(i) result+=L";";
            result+=std::to_wstring(op.points[i].x)+L","+std::to_wstring(op.points[i].y);
        }
        if(op.shape==Shape::wand) result+=L","+std::to_wstring(op.tolerance)+L","+
            std::to_wstring(op.global)+L","+std::to_wstring(op.merged);
    } else result+=std::to_wstring(op.area.left)+L","+std::to_wstring(op.area.top)+L","+
        std::to_wstring(op.area.right-op.area.left)+L","+std::to_wstring(op.area.bottom-op.area.top);
    return result;
}

void clear_pixels(Image& image,const Selection& selection,RECT area,Patch* patch) {
    if(patch) patch->remember(image,area);
    for(int y=area.top;y<area.bottom;++y) {
        auto pixels=image.row(y);
        if(selection.mask.empty()) std::fill(pixels+area.left,pixels+area.right,0);
        else {
            const auto mask=selection.mask_row(area.left,y);
            for(int x=area.left;x<area.right;++x) if(mask[x-area.left]) pixels[x]=0;
        }
    }
}
}
