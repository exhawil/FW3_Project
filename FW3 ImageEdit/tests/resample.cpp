#include "../document.hpp"
#include "../raster_simd.hpp"
#include "../workflow.hpp"
#include <fstream>
#include <objbase.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <thread>

using namespace edit;
using Clock=std::chrono::steady_clock;

static void check_soft_over() {
    // Sweep all strengths and coverage bytes, then every pair of source
    // and destination alphas. Include transparent pixels with hidden RGB.
    unsigned cases=0;
    const auto check=[&](unsigned strength,unsigned color,unsigned base,unsigned start){
        const unsigned samples=start*0x01010101u+0x03020100u;
        Pixel input[4],output[4];
        for(unsigned i=0;i<4;++i) input[i]=(base<<24)|((0x1245abu*(start+i+1))&0xffffffu);
        const auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(input));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output),soft_over_four(v,color,strength,samples));
        for(unsigned i=0;i<4;++i) {
            const unsigned weight=((start+i)*strength+127)/255;
            const unsigned alpha=((color>>24)*weight+128)/256;
            const unsigned front=alpha*255,back=base*(255-alpha),sum=front+back;
            Pixel expected=sum?((sum+127)/255)<<24:input[i];
            if(sum) for(unsigned bit=0;bit<24;bit+=8)
                expected|=((((color>>bit)&255)*front+((input[i]>>bit)&255)*back+sum/2)/sum)<<bit;
            if(output[i]!=expected) throw std::runtime_error("Soft brush blend rounding mismatch");
            ++cases;
        }
    };
    for(unsigned s=1;s<=256;++s) for(unsigned x=0;x<256;x+=4)
        check(s,0xffef2088u,(s+x)&255,x);
    for(unsigned a=0;a<256;++a) for(unsigned b=0;b<256;++b)
        check(256,(a<<24)|0x2355aau,b,252);
    std::printf("%u soft brush blends matched integer rounding.\n",cases);
}

static void check_faint_edge() {
    // This clipped row is 64.5px from the centre of a 130px stroke.
    // Its fade rounds to coverage 1, which has zero weight below 50%.
    constexpr int width=131;
    Operation op;
    op.kind=Kind::stroke;
    op.color=0xffffffffu;
    op.brush=130;
    op.smoothStroke=true;
    op.hardness=0;
    const RECT row{0,65,width,66};
    for(int percent=1;percent<=100;++percent) {
        auto image=create(width,66,0xff000000u);
        StrokeCoverage coverage;
        Patch undo(op.brush);
        op.strength=percent;
        const auto dirty=stroke(*image,{-1,0},{width,0},op,row,&undo,nullptr,{.coverage=&coverage});
        const bool visible=percent>=50;
        if((visible?!EqualRect(&dirty,&row):!IsRectEmpty(&dirty))||bool(undo.bytes())!=visible)
            throw std::runtime_error("Soft edge changed undo or damage at wrong opacity");
        for(int x=0;x<width;++x) {
            constexpr int side=StrokeCoverage::side;
            const auto amount=coverage.tile(x,65).amount[(65%side)*side+x%side];
            if(amount!=int(visible)||image->row(65)[x]!=(visible?0xff010101u:0xff000000u))
                throw std::runtime_error("Soft edge pixel or coverage mismatch");
        }
    }
    std::puts("100 faint edge opacities matched pixels, coverage, damage and undo presence.");
}

static void check_coverage_spans() {
    constexpr int side=StrokeCoverage::side;
    auto image=create(side,side,0);
    Operation op;
    op.kind=Kind::stroke;
    op.brush=32;
    op.smoothStroke=true;
    op.color=0xff2468acu;
    // Finish on the very last tile byte. Try every alignment, both full
    // and with a single almost-covered pixel at each possible position.
    int cases=0;
    for(int left=0;left<side;++left) for(int hole=left;hole<=side;++hole) {
        StrokeCoverage coverage;
        auto* amounts=coverage.tile(0,side-1).amount+(side-1)*side;
        auto* row=image->row(side-1);
        std::fill_n(amounts,side,uint8_t{255});
        std::fill_n(row,side,op.color);
        if(hole<side) {
            amounts[hole]=254;
            row[hole]=0;
        }
        const auto dirty=stroke(*image,{0,side-1},{side-1,side-1},op,
                                {left,side-1,side,side},nullptr,nullptr,{.coverage=&coverage});
        if((IsRectEmpty(&dirty)!=FALSE)!=(hole==side))
            throw std::runtime_error("Covered span damage mismatch");
        for(int x=0;x<side;++x)
            if(row[x]!=op.color||amounts[x]!=255) throw std::runtime_error("Skipped coverage gap");
        ++cases;
    }
    std::printf("%d coverage spans passed including single-byte gaps.\n",cases);
}

static void check_long_patterns() {
    constexpr int w=4320,h=405;
    auto actual=create(w,h,0),ref=create(w,h,0);
    auto mask=select_region(actual->bounds(),{},parse_selection(L"select-ellipse:replace:5,0,4311,404"),nullptr);
    int count=0;
    for(int diameter:{31,130,210}) for(bool vertical:{false,true}) {
        for(size_t i=0;i<actual->count();++i)
            actual->row(0)[i]=ref->row(0)[i]=unsigned(i*729077u);
        Operation op;
        op.kind=Kind::stroke;
        op.color=0xb2633941;
        op.brush=diameter;
        op.hardness=31;
        op.smoothStroke=true;
        op.strength=diameter==31?1:70;
        auto direct=op;
        direct.diameters={uint16_t(diameter)};
        Patch a(diameter),b(diameter);
        StrokeCoverage ca,cb;
        for(int i=0;i<18;++i) {
            const int offset=i*13;
            POINT from=vertical?POINT{110+offset,-3}:POINT{-4,78+offset};
            POINT to=vertical?POINT{113+offset,h+3}:POINT{w+4,95+offset};
            if(i%2) std::swap(from,to);
            const auto* selection=vertical?nullptr:mask.get();
            const auto r=stroke(*actual,from,to,op,actual->bounds(),&a,selection,{.coverage=&ca});
            const auto s=stroke(*ref,from,to,direct,selection?selection->bounds:ref->bounds(),&b,selection,{.coverage=&cb});
            if(!EqualRect(&r,&s)||a.bytes()!=b.bytes()||
               !std::equal(actual->row(0),actual->row(0)+actual->count(),ref->row(0)))
                throw std::runtime_error("Long soft stamp mismatch");
            ++count;
        }
        for(int y=0;y<h;y+=64) for(int x=0;x<w;x+=64)
            if(std::memcmp(ca.tile(x,y).amount,cb.tile(x,y).amount,64*64))
                throw std::runtime_error("Long soft coverage mismatch");
    }
    std::printf("%d horizontal and vertical segments matched uncached coverage and pixels.\n",count);
}

static void check_soft_patterns() {
    check_long_patterns();
    constexpr int w=353,h=293;
    auto actual=create(w,h,0),ref=create(w,h,0);
    auto mask=select_region(actual->bounds(),{},parse_selection(L"select-ellipse:replace:3,0,350,289"),nullptr);
    int count=0;
    for(int diameter:{16,17,24,31,64,129,130,207,224})
    for(int strength:{1,49,70,100}) for(bool smooth:{false,true}) {
        for(size_t i=0;i<actual->count();++i)
            actual->row(0)[i]=ref->row(0)[i]=unsigned(i*820017u);
        Operation op;
        op.kind=Kind::stroke;
        op.color=0xac396870;
        op.brush=diameter;
        op.hardness=strength==100?99:30;
        op.smoothStroke=smooth;
        op.strength=strength;
        auto direct=op;
        // An explicit width uses the uncached sample calculation.
        direct.diameters={uint16_t(diameter)};
        Patch a(diameter),b(diameter);
        StrokeCoverage ca,cb;
        const auto* selection=strength==49||strength==100?mask.get():nullptr;
        for(int n=0;n<12;++n) {
            const int dx=n%2?-(n+1):n,dy=n%3?11-n:0;
            for(POINT from:{POINT{-3,1},POINT{w-2,h-1},POINT{130,95},POINT{172,208}}) {
                POINT to{from.x+dx,from.y+dy};
                const auto r=stroke(*actual,from,to,op,actual->bounds(),&a,selection,{.coverage=&ca});
                const auto s=stroke(*ref,from,to,direct,selection?selection->bounds:ref->bounds(),&b,selection,{.coverage=&cb});
                if(!EqualRect(&r,&s)||a.bytes()!=b.bytes()||
                   !std::equal(actual->row(0),actual->row(0)+actual->count(),ref->row(0)))
                    throw std::runtime_error("Translated soft pattern mismatch");
                ++count;
            }
        }
        for(int y=0;y<h;y+=64) for(int x=0;x<w;x+=64)
            if(std::memcmp(ca.tile(x,y).amount,cb.tile(x,y).amount,64*64))
                throw std::runtime_error("Translated coverage mismatch");
    }
    std::printf("%d soft pattern segments matched uncached pixels, bounds, coverage and undo sizes.\n",count);
}

static void check_brush_columns() {
    check_soft_patterns();
    for(int w:{65,129,4320,maxSide-1,maxSide}) {
        auto base=create(w,135,0),paint=create(w,135,0),ref=create(w,135,0);
        for(size_t i=0;i<base->count();++i)
            base->row(0)[i]=paint->row(0)[i]=ref->row(0)[i]=unsigned(i*387713u);
        Operation op;
        op.kind=Kind::stroke;
        op.color=0xac396870;
        op.brush=130;
        op.hardness=30;
        op.smoothStroke=true;
        Patch patch(op.brush);
        StrokeCoverage live,direct;
        POINT from{-2,12};
        for(POINT to:{POINT{w+5,132},POINT{0,111},POINT{w-1,0}}) {
            stroke(*paint,from,to,op,paint->bounds(),&patch,nullptr,{.coverage=&live});
            stroke(*ref,from,to,op,ref->bounds(),nullptr,nullptr,
                   {.coverage=&direct,.originalDestination=base.get()});
            if(!std::equal(ref->row(0),ref->row(0)+ref->count(),paint->row(0)))
                throw std::runtime_error("Stroke original column mismatch");
            from=to;
        }
        patch.swap(*paint);
        if(!std::equal(base->row(0),base->row(0)+base->count(),paint->row(0)))
            throw std::runtime_error("Stroke undo column mismatch");
    }
    std::puts("Stroke columns matched immutable input and undo through maxSide.");
}

static void check_brush_blocks() {
    check_brush_columns();
    constexpr int w=271,h=157;
    auto fast=create(w,h,0),reference=create(w,h,0);
    // Two disjoint checkerboards force per-pixel blending even when a whole
    // tile lies inside the selection. Share the original undo snapshot.
    Selection selected,even,odd;
    for(auto* mask:{&selected,&even,&odd}) {
        mask->bounds=mask->storage=fast->bounds();
        mask->mask.resize(fast->count());
    }
    unsigned seed=137;
    const auto next=[&]{return seed=seed*1664525u+1013904223u;};
    int samples=0;
    for(const int diameter:{15,16,17,23,24,25,32,63,64,65,128,255})
    for(const auto tip:{Operation::Tip::round,Operation::Tip::ink,Operation::Tip::flat})
    for(int mode=0;mode<24;++mode) {
        const bool blank=mode==16||mode==17||mode>=22;
        const bool soft=(mode>=8&&mode<14)||mode>=16;
        if(soft&&tip!=Operation::Tip::round) continue;
        for(size_t i=0;i<fast->count();++i)
            fast->row(0)[i]=reference->row(0)[i]=mode==0?0:mode==1?0xffaacceeu:next();
        Operation op;
        op.kind=Kind::stroke;
        op.brush=diameter;
        op.smoothStroke=true;
        op.tip=tip;
        op.strength=mode==5?1:mode==3?37:100;
        op.color=mode==2?0xffaacc11u:next();
        op.points={{0,0},{270,156},{3,155},{160,2},{161,2},{161,2},{-30,71},{302,71}};
        // Exercise shallow fixed-width strokes at the full-span cutoff,
        // in both directions, including the first and last clipped tiles.
        if(soft) {
            constexpr int strength[]{49,50,51,70,99,100};
            constexpr int hardness[]{0,1,30,53,80,99};
            constexpr int light[]{1,2,12,25,1,12};
            op.strength=mode>=18?light[mode-18]:blank?50:strength[mode-8];
            op.hardness=mode>=16?17:hardness[mode-8];
            op.points={{0,2},{270,33},{8,26},{266,62},{268,139},{13,110},{270,82},{0,67}};
            for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
                const Pixel base=blank?0:y<48?0:y<96?0x80345612u:x<150?0xffabcd01u:next();
                fast->row(y)[x]=reference->row(y)[x]=base;
            }
            if(blank) {
                op.points={{270,43},{2,52},{269,54},{1,55},{270,56},{0,53},{267,55},{4,50}};
                if(mode%2) std::reverse(op.points.begin(),op.points.end());
            }
        } else if(mode>=6) {
            op.points={{-32768,18},{32768,41},{-32767,55},{32770,112},
                       {270,144},{1,141},{273,122},{4,86}};
            if(mode==7||mode==15) std::reverse(op.points.begin(),op.points.end());
            if(mode>=14) {
                const auto d=uint16_t(diameter);
                op.diameters={d,2,d,3,d,7,d,1};
                op.strength=61;
            }
        } else if(mode%2) op.diameters={1,uint16_t(diameter),3,uint16_t(diameter),1,8,7,uint16_t(diameter)};
        const bool masked=mode%2!=0;
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            const auto index=y*w+x;
            const bool allowed=!masked||((x<64||x>=128||y%7==0)&&x!=(y*31)%w);
            selected.mask[index]=uint8_t(allowed);
            even.mask[index]=uint8_t(allowed&&!(x%2));
            odd.mask[index]=uint8_t(allowed&&x%2);
        }
        Patch a(diameter),b(diameter);
        StrokeCoverage ca,cb,cc;
        auto from=op.points.front();
        for(size_t i=0;i<op.points.size();++i) {
            const auto to=op.points[i];
            const auto dirty=stroke(*fast,from,to,op,fast->bounds(),blank?nullptr:&a,masked?&selected:nullptr,{.coverage=&ca,.sampleIndex=i});
            const auto left=stroke(*reference,from,to,op,reference->bounds(),blank?nullptr:&b,&even,{.coverage=&cb,.sampleIndex=i});
            const auto right=stroke(*reference,from,to,op,reference->bounds(),blank?nullptr:&b,&odd,{.coverage=&cc,.sampleIndex=i});
            RECT expected{};
            UnionRect(&expected,&left,&right);
            if(!EqualRect(&dirty,&expected)||a.bytes()!=b.bytes()||
               !std::equal(fast->row(0),fast->row(0)+fast->count(),reference->row(0)))
                throw std::runtime_error("Brush block differs from scalar coverage");
            if(soft) for(int y=0;y<h;y+=StrokeCoverage::side)
                for(int x=0;x<w;x+=StrokeCoverage::side) {
                    const auto& actual=ca.tile(x,y).amount;
                    const auto& first=cb.tile(x,y).amount;
                    const auto& second=cc.tile(x,y).amount;
                    for(size_t j=0;j<std::size(actual);++j)
                        if(actual[j]!=(first[j]|second[j]))
                            throw std::runtime_error("Overlapping soft coverage differs from scalar");
                }
            from=to;
            ++samples;
        }
    }
    std::printf("%d brush segments matched scalar pixels, bounds and undo sizes.\n",samples);
}

static void check_components() {
    constexpr int w=1031,h=773;
    auto doc=make_document(w,h,0);
    change_layer(doc,{LayerAction::add,L"Islands"});
    auto& layer=doc.current();
    layer.content=doc.bounds();
    layer.image=allocate(w,h);
    auto verify=[&](POINT seed) {
        // Compare with an independent full-canvas eight-neighbour search.
        std::vector<uint8_t> seen(w*h);
        std::vector<POINT> queue;
        const auto visible=[&](int x,int y) {
            const auto alpha=layer.image->row(y)[x]>>24;
            const auto coverage=layer.effective_mask()?layer.mask_alpha(layer.mask->row(y)[x]):255;
            return ((alpha*coverage+127)/255)*layer.opacity>=50;
        };
        const auto add=[&](int x,int y) {
            if(unsigned(x)>=w||unsigned(y)>=h||seen[y*w+x]||!visible(x,y)) return;
            seen[y*w+x]=1;
            queue.push_back({x,y});
        };
        add(seed.x,seed.y);
        for(size_t i=0;i<queue.size();++i) {
            const auto p=queue[i];
            for(int j=-1;j<=1;++j) for(int k=-1;k<=1;++k) add(p.x+k,p.y+j);
        }
        const auto result=select_raster_object(doc,seed);
        bool other=false;
        for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
            if((result&&result->contains(x,y))!=bool(seen[y*w+x])) throw std::runtime_error("Incorrect component");
            if(!seen[y*w+x]&&visible(x,y)) other=true;
        }
        if(result&&!result->mask.empty()&&result->mask.size()!=size_t(result->bounds.right-result->bounds.left)*
            (result->bounds.bottom-result->bounds.top)) throw std::runtime_error("Oversized component history");
        if(result&&bool(select_raster_object(doc,{}))==other) throw std::runtime_error("Incorrect automatic selection");
    };
    for(int y=0;y<h;++y) layer.image->row(y)[y]=0xff000000;
    verify({0,0});
    verify({h-1,h-1});
    for(int x=0;x<w;++x) layer.image->row(h-1)[x]=0xffffffff;
    layer.image->row(3)[w-2]=0xff000000;
    verify({500,500});
    verify({w-2,3});
    verify({0,h-1});
    layer.image=create(w,h,0xff000000);
    verify({w/2,h/2});
    layer.opacity=37;
    layer.mask=create(w,h,0xffffffff);
    for(int y=0;y<h;++y) layer.mask->row(y)[452]=0x01000000;
    verify({0,0});
    verify({452,0});
    verify({w-1,h-1});
    std::puts("Connected selection, automatic detection, mask and compact history checks passed.");
}

static void check_half() {
    auto source=allocate(2050,1026);
    unsigned seed=17;
    for(size_t i=0;i<source->count();++i)
        source->row(0)[i]=(seed=seed*1664525u+1013904223u);
    for(int x=0;x<512;++x) {
        source->row(0)[x]=Pixel(x/2)<<24|0x112233;
        source->row(1)[x]=Pixel(x%2)<<24|0xaabbcc;
    }
    auto result=transform(source,parse_operation(L"resize:1025x513:quality"));
    for(int y=0;y<513;++y) for(int x=0;x<1025;++x) {
        double alpha=0,colors[3]{};
        for(int j=0;j<2;++j) for(int i=0;i<2;++i) {
            const Pixel p=source->row(2*y+j)[2*x+i];
            alpha+=p>>24;
            for(int k=0;k<3;++k) colors[k]+=((p>>(8*k))&255)*(p>>24);
        }
        Pixel expected=Pixel(std::lround(alpha/4))<<24;
        if(expected) for(int k=0;k<3;++k) expected|=Pixel(std::lround(colors[k]/alpha))<<(8*k);
        if(result->row(y)[x]!=expected) throw std::runtime_error("Half-size alpha or channel mismatch");
    }
    std::puts("525825 half-size pixels match floating point reference.");
}

static void check_boxes() {
    unsigned seed=1521,tests=0;
    for(int w:{1,2,3,4,5,12,17,128,255,256,257,512}) for(int h:{1,2,3,7,16,128,256}) {
        if(w==1&&h==1) continue;
        auto src=allocate(5*w,3*h);
        for(int y=0;y<src->height;++y) for(int x=0;x<src->width;++x) {
            Pixel pixel=(seed=seed*1664525u+1013904223u);
            switch(x/w) {
            case 0:pixel=0xffffffff;break;
            case 1:pixel&=0xffffff;break;
            case 2:pixel|=0xff000000;break;
            case 3:pixel&=0x01ffffff;break;
            }
            src->row(y)[x]=pixel;
        }
        auto out=transform(src,parse_operation(L"resize:5x3:quality"));
        for(int y=0;y<3;++y) for(int x=0;x<5;++x) {
            double alpha=0,channels[3]{};
            for(int j=y*h;j<(y+1)*h;++j) for(int i=x*w;i<(x+1)*w;++i) {
                const Pixel p=src->row(j)[i];
                alpha+=p>>24;
                for(int k=0;k<3;++k) channels[k]+=((p>>(8*k))&255)*(p>>24);
            }
            Pixel expected=Pixel(std::lround(alpha/(w*h)))<<24;
            if(expected) for(int k=0;k<3;++k) expected|=Pixel(std::lround(channels[k]/alpha))<<(8*k);
            if(out->row(y)[x]!=expected) throw std::runtime_error("Box alpha or channel mismatch");
        }
        ++tests;
    }
    std::printf("%u integer reduction ratios matched, including overflow boundaries.\n",tests);
}

static void check_fractional() {
    constexpr int width=137,height=89;
    auto input=allocate(width,height);
    unsigned seed=91,count=0;
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        Pixel p=seed=seed*1664525u+1013904223u;
        if(x<20) p&=0xffffff;
        else if(x<50) p&=0x01ffffff;
        else if(x<80) p|=0xff000000;
        input->row(y)[x]=p;
    }
    for(SIZE size:{SIZE{7,9},SIZE{33,48},SIZE{136,88},SIZE{176,125},SIZE{1,121},SIZE{229,1},
                   SIZE{137,43},SIZE{76,89},SIZE{17,255},SIZE{270,45}}) {
        const auto actual=resize_export(input,size);
        const auto interval=[](int index,int source,int target) {
            const double scale=double(source)/target;
            const double first=scale>1?index*scale:std::clamp((index+.5)*scale-.5,0.,source-1.);
            return std::pair{first,std::min(double(source),scale>1?(index+1)*scale:first+1)};
        };
        for(int y=0;y<size.cy;++y) for(int x=0;x<size.cx;++x) {
            const auto [left,right]=interval(x,width,size.cx);
            const auto [top,bottom]=interval(y,height,size.cy);
            double weight=0,alpha=0,channels[3]{};
            for(int j=int(top);j<bottom;++j) for(int i=int(left);i<right;++i) {
                const auto p=input->row(j)[i];
                const double w=(std::min(right,i+1.)-std::max(left,double(i)))*
                               (std::min(bottom,j+1.)-std::max(top,double(j)));
                const double a=w*(p>>24);
                weight+=w;
                alpha+=a;
                for(int k=0;k<3;++k) channels[k]+=a*((p>>(8*k))&255);
            }
            Pixel expected=Pixel(std::lround(alpha/weight))<<24;
            if(expected) for(int k=0;k<3;++k) expected|=Pixel(std::lround(channels[k]/alpha))<<(8*k);
            if(actual->row(y)[x]!=expected) throw std::runtime_error("Fractional sample mismatch");
            ++count;
        }
    }
    std::printf("%u fractional samples matched scalar reference.\n",count);
}

static void check_scanlines() {
    constexpr int width=3150,height=2220;
    auto input=allocate(width,height);
    unsigned seed=731;
    for(size_t i=0;i<input->count();++i)
        input->row(0)[i]=(seed=seed*1664525u+1013904223u);
    for(SIZE target: {SIZE{1575,1110},SIZE{1050,740},SIZE{640,427},SIZE{317,159},SIZE{1,2},
                      SIZE{3150,61},SIZE{9,997},SIZE{2231,1110},SIZE{1,1},SIZE{13,3},SIZE{3150,1},SIZE{5,2},SIZE{173,1}}) {
        Operation op;
        op.kind=Kind::resize;
        op.width=target.cx;op.height=target.cy;op.quality=true;
        auto expected=transform(input,op);
        int next=0;
        auto read=[&](int first,int count,Pixel* dest) {
            if(first!=next||count<1||first+count>height||count>2*1024*1024/width+3) throw std::runtime_error("Nonsequential decoder request");
            std::copy_n(input->row(first),size_t(count)*width,dest);
            next+=count;
        };
        auto actual=reduce_scanlines(width,height,target,read);
        if(next!=height||!std::equal(expected->row(0),expected->row(target.cy),actual->row(0)))
            throw std::runtime_error("Scanline reduction differs");
        next=0;
        actual=reduce_scanlines(width,height,target,read,{},false);
        if(next!=height) throw std::runtime_error("Incomplete nearest decode");
        for(int y=0;y<target.cy;++y) for(int x=0;x<target.cx;++x)
            if(actual->row(y)[x]!=input->row(int((2LL*y+1)*height/(2LL*target.cy)))[(2LL*x+1)*width/(2LL*target.cx)])
                throw std::runtime_error("Nearest sample differs");
    }
    for(SIZE size:{SIZE{240,180},SIZE{1,1}}) for(bool quality:{true,false}) {
        std::stop_source cancel;
        int calls=0;
        const auto cancelled=reduce_scanlines(width,height,size,[&](int first,int count,Pixel* dest){
            ++calls;
            std::copy_n(input->row(first),size_t(count)*width,dest);
            cancel.request_stop();
        },cancel.get_token(),quality);
        if(cancelled||calls!=1) throw std::runtime_error("Cancelled preview continued decoding");
    }
    // Fail after a previous stripe was dispatched. Pending work must finish
    // before the input or output can be released, even on exception unwinding.
    for(int failAt:{2,3}) for(bool throwing:{false,true}) {
        std::stop_source cancel;
        int calls=0;
        struct DecodeError {};
        try {
            auto result=reduce_scanlines(width,height,{401,711},[&](int first,int count,Pixel* dest) {
                if(++calls==failAt) {
                    if(throwing) throw DecodeError{};
                    cancel.request_stop();
                    return;
                }
                std::copy_n(input->row(first),size_t(count)*width,dest);
            },cancel.get_token());
            if(throwing||result) throw std::runtime_error("Failed stripe returned an image");
        } catch(const DecodeError&) {
            if(!throwing) throw;
        }
        if(calls!=failAt) throw std::runtime_error("Read past failed stripe");
    }
    // At the document limit, a full-width row covers 16K pixels. The top half
    // is white, the bottom half transparent red. Alpha must round 127.5 up.
    int consumed=0;
    auto limit=reduce_scanlines(16384,4096,{1,1},[&](int first,int count,Pixel* dest) {
        if(first!=consumed||count>128) throw std::runtime_error("Oversized or out-of-order limit read");
        for(int row=0;row<count;++row)
            std::fill_n(dest+row*16384,16384,first+row<2048?0xffffffffu:0x00ff0000u);
        consumed+=count;
    });
    if(consumed!=4096||limit->row(0)[0]!=0x80ffffffu)
        throw std::runtime_error("Maximum footprint overflow or premature alpha rounding");
    std::puts("Streamed quality and nearest reductions matched and cancellation stopped at the first stripe.");
}

static void check_display_source() {
    auto doc=make_document(201,129,0xff334455);
    auto image=doc.current().image;
    image->row(0)[0]=0x00123456;
    doc.layers.push_back({L"top",create(doc.width,doc.height,0x80445566),doc.bounds()});
    auto& top=doc.layers.back();
    auto& base=doc.layers.front();
    if(display_source(doc)) throw std::runtime_error("Ignored a visible layer");
    top.visible=false;
    const auto check=[&](const std::shared_ptr<Image>& expected) {
        const auto source=display_source(doc);
        if(source!=expected) throw std::runtime_error("Invalid display alias");
        if(source) {
            const auto composed=composite(doc);
            if(composed==source||!std::equal(source->row(0),source->row(0)+source->count(),composed->row(0)))
                throw std::runtime_error("Borrowed layer differs from private composite");
        }
    };
    check(image);
    base.opacity=99;
    check({});
    base.opacity=100;
    base.mask=create(doc.width,doc.height,0x80000000);
    check({});
    base.maskEnabled=false;
    check(image);
    base.content.left=1;
    check({});
    base.visible=false;
    check({});
    top.visible=true;
    check(top.image);
    std::puts("Single visible layer, transparent RGB, mask and bounds matched.");
}

static void check_visibility() {
    auto doc=make_document(259,131,0xff526477);
    doc.layers.push_back({L"mark",create(259,131,0x99dd33cc),{3,2,259,131},78});
    doc.active=1;
    auto& layer=doc.current();
    layer.mask=create(259,131,0x00ffffff);
    auto area=visibility_bounds(doc);
    if(!IsRectEmpty(&area)) throw std::runtime_error("Zero mask affects pixels");
    for(int width=1;width<=256;++width) {
        layer.content.right=3+width;
        for(int x:{3,3+width/2,2+width}) {
            layer.mask->row(97)[x]=0x01000000;
            const RECT pixel{x,97,x+1,98};
            area=visibility_bounds(doc);
            if(!EqualRect(&area,&pixel)) throw std::runtime_error("Missed single low-alpha pixel");
            layer.mask->row(97)[x]=0x00ffffff;
        }
    }
    layer.mask->row(0)[0]=0xffffffff;
    layer.mask->row(5)[7]=0x01ffffff;
    layer.mask->row(130)[258]=0xffffffff;
    const RECT expected{7,5,259,131};
    area=visibility_bounds(doc);
    if(!EqualRect(&area,&expected)) throw std::runtime_error("Clipped mask bounds differ");
    for(unsigned mode=0;mode<unsigned(Blend::count);++mode) {
        layer.blend=Blend(mode);
        const auto patched=composite(doc);
        for(bool visible:{false,true}) {
            layer.visible=visible;
            compose_region(doc,*patched,visibility_bounds(doc));
            const auto full=composite(doc);
            if(!std::equal(full->row(0),full->row(doc.height),patched->row(0)))
                throw std::runtime_error("Visibility changed pixels outside the patch");
        }
    }
    layer.maskDensity=99;
    area=visibility_bounds(doc);
    if(!EqualRect(&area,&layer.content)) throw std::runtime_error("Partial density clipped");
    layer.maskDensity=100;
    layer.maskEnabled=false;
    area=visibility_bounds(doc);
    if(!EqualRect(&area,&layer.content)) throw std::runtime_error("Disabled mask clipped");
    doc.active=0;
    doc.current().content={0,0,2,2};
    area=visibility_bounds(doc);
    const auto canvas=doc.bounds();
    if(!EqualRect(&area,&canvas)) throw std::runtime_error("First contributor not protected");
    std::puts("Visibility bounds, mask density, edges and blend modes passed.");
}

static void check_backdrop() {
    auto doc=make_document(137,57,0xff334455);
    const auto base=doc.current().image;
    doc.layers.push_back({L"hidden",base,doc.bounds()});
    doc.layers.back().visible=false;
    doc.layers.push_back({L"top",allocate(doc.width,doc.height),doc.bounds()});
    doc.layers.push_back({L"detail",create(doc.width,doc.height,0x45227799),{12,2,54,17}});
    auto& layer=doc.layers[2];
    layer.mask=allocate(doc.width,doc.height);
    unsigned seed=2026;
    const auto random=[&]{return seed=seed*1664525u+1013904223u;};
    for(size_t i=0;i<base->count();++i) {
        const auto a=i%32;
        base->row(0)[i]=a<8?0x00112233:a<16?0xff112233:random();
        layer.image->row(0)[i]=a<4?0xff887766:a<12?0x00aabbcc:random();
        layer.mask->row(0)[i]=a<6?0:a<14?0xffffffff:random();
    }
    auto expected=allocate(doc.width,doc.height);
    const RECT area{3,1,134,55};
    auto scratch=create(131,54,0xffabcdef);
    for(unsigned mode=0;mode<unsigned(Blend::count);++mode)
        for(int opacity:{100,71,1}) for(int density:{0,55,100}) {
            layer.blend=Blend(mode);
            layer.opacity=opacity;
            layer.maskEnabled=density!=0;
            layer.maskDensity=density;
            std::copy_n(base->row(0),base->count(),expected->row(0));
            composite_layer_at(layer,*expected,{});
            composite_layer_at(doc.layers.back(),*expected,{});
            const auto full=composite(doc);
            if(!std::equal(full->row(0),full->row(doc.height),expected->row(0)))
                throw std::runtime_error("Direct backdrop differs from staged layers");
            scratch=composite_area(doc,area,{},&scratch);
            for(int y=0;y<scratch->height;++y)
                if(!std::equal(scratch->row(y),scratch->row(y)+scratch->width,expected->row(y+1)+3))
                    throw std::runtime_error("Direct backdrop offset differs");
        }
    doc.layers.back().visible=false;
    layer.maskEnabled=false;
    layer.blend=Blend::normal;
    for(int y=0;y<doc.height;++y) for(int x=0;x<doc.width;++x) {
        base->row(y)[x]=y%2?0xff123456:random()|0xff000000;
        layer.image->row(y)[x]=(y%2?0x112233:random()&0xffffff)|(unsigned(y*47%256)<<24);
    }
    for(int opacity:{1,37,100}) {
        layer.opacity=opacity;
        for(int odd:{-1,0,1,63,64,135,136}) {
            if(odd>=0) layer.image->row(12)[odd]^=0x01000000;
            const auto full=composite(doc);
            // Strips narrower than a SIMD group use scalar source-over.
            for(int x=0;x<doc.width;x+=3)
                compose_region(doc,*expected,{x,0,std::min(x+3,doc.width),doc.height});
            if(!std::equal(full->row(0),full->row(doc.height),expected->row(0)))
                throw std::runtime_error("Constant-alpha row differs from scalar blend");
            if(odd>=0) layer.image->row(12)[odd]^=0x01000000;
        }
    }
    for(int x=0;x<doc.width;++x) {
        base->row(4)[x]=0xff0088aa;
        layer.image->row(6)[x]=0x94662211;
    }
    for(int x=0;x<doc.width;++x) {
        base->row(9)[x]=0xff112233;
        layer.image->row(9)[x]=(Pixel((x*17)%256)<<24)|0x654321;
    }
    LayerPreviewRows preview;
    const auto verify=[&](RECT bounds) {
        for(int opacity:{37,10,100,0,78}) {
            layer.opacity=opacity;
            auto direct=composite_area(doc,bounds);
            for(int x=bounds.left;x<bounds.right;x+=3)
                compose_region(doc,*expected,{x,bounds.top,std::min<LONG>(x+3,bounds.right),bounds.bottom});
            for(int y=bounds.top;y<bounds.bottom;++y)
                if(!std::equal(expected->row(y)+bounds.left,expected->row(y)+bounds.right,direct->row(y-bounds.top)))
                    throw std::runtime_error("Preview differs from scalar blend");
            scratch=composite_area(doc,bounds,{},&scratch,&preview);
            if(!std::equal(direct->row(0),direct->row(0)+direct->count(),scratch->row(0)))
                throw std::runtime_error("Cached preview row differs");
        }
    };
    verify(area);
    if(preview.rows.size()!=54||preview.rows[0]!=LayerPreviewRows::Kind::flat||
       preview.rows[1]!=LayerPreviewRows::Kind::constantAlpha||
       preview.rows[3]!=LayerPreviewRows::Kind::flatBackdrop||
       preview.rows[5]!=LayerPreviewRows::Kind::flatSource||
       preview.rows[8]!=LayerPreviewRows::Kind::varyingOverSolid)
        throw std::runtime_error("Missing cached row classifications");
    verify(doc.bounds());
    layer.maskEnabled=true;
    verify(area);
    layer.maskEnabled=false;
    layer.blend=Blend::multiply;
    verify(doc.bounds());
    layer.blend=Blend::normal;
    layer.image=create(doc.width,doc.height,0x80223344);
    layer.image->row(1)[65]=0x01112233;
    verify(doc.bounds());
    if(preview.rows[1]!=LayerPreviewRows::Kind::varyingOverSolid)
        throw std::runtime_error("Changed source retained previous row");
    verify({66,0,137,57});
    if(preview.rows[1]!=LayerPreviewRows::Kind::flat)
        throw std::runtime_error("Changed extent retained previous row");
    doc.layers.front().image=create(doc.width,doc.height,0xffc0ffff);
    doc.layers.front().image->row(1)[98]=0x00000000;
    verify({66,0,137,57});
    if(preview.rows[1]!=LayerPreviewRows::Kind::variable)
        throw std::runtime_error("Changed backdrop retained previous row");
    std::puts("Layer preview opacity, mask, blend, area, source and backdrop checks passed.");
    std::puts("Direct backdrop matched staged layers and constant-alpha rows matched scalar blending.");
}

static void check_composition() {
    auto doc=make_document(2051,1111,0x67334455);
    doc.layers.push_back({L"masked",allocate(doc.width,doc.height),{15,68,2040,1093},79});
    auto& layer=doc.layers.back();
    layer.mask=allocate(doc.width,doc.height);
    layer.maskDensity=68;
    unsigned seed=31;
    for(size_t i=0;i<layer.image->count();++i) {
        layer.image->row(0)[i]=(seed=seed*1664525u+1013904223u);
        layer.mask->row(0)[i]=(seed=seed*1664525u+1013904223u)|0xffffff;
    }
    std::stop_source stop;
    for(unsigned mode=0;mode<unsigned(Blend::count);++mode) {
        layer.blend=Blend(mode);
        const auto expected=allocate(doc.width,doc.height),actual=composite(doc,stop.get_token());
        compose_region(doc,*expected,doc.bounds());
        if(!actual||!std::equal(expected->row(0),expected->row(doc.height),actual->row(0)))
            throw std::runtime_error("Cancellable composite differs");
        // This odd-width, offset patch is large enough to use multiple bands.
        const RECT area{7,9,2048,1108};
        auto part=composite_area(doc,area,stop.get_token());
        if(!part||part->width!=2041||part->height!=1099)
            throw std::runtime_error("Composite patch dimensions changed");
        for(int y=0;y<part->height;++y)
            if(!std::equal(part->row(y),part->row(y)+part->width,expected->row(y+area.top)+area.left))
                throw std::runtime_error("Composite patch differs from full image");
        auto* buffer=part.get();
        std::fill_n(part->row(0),part->count(),0xff123456);
        part=composite_area(doc,area,stop.get_token(),&part);
        if(part.get()!=buffer) throw std::runtime_error("Private patch not reused");
        for(int y=0;y<part->height;++y)
            if(!std::equal(part->row(y),part->row(y)+part->width,expected->row(y+area.top)+area.left))
                throw std::runtime_error("Recycled patch differs");
    }
    auto dirty=create(doc.width,doc.height,0xff123456);
    const auto owner=dirty;
    const auto shared=composite_area(doc,doc.bounds(),{},&dirty);
    if(shared==dirty||owner!=dirty||dirty->row(0)[0]!=0xff123456) throw std::runtime_error("Shared buffer overwritten");
    std::stop_source interrupt;
    auto spare=create(doc.width,doc.height,0x10999999);
    std::jthread cancel([&]{
        const auto deadline=Clock::now()+std::chrono::microseconds(300);
        while(Clock::now()<deadline) std::this_thread::yield();
        interrupt.request_stop();
    });
    auto interrupted=composite_area(doc,doc.bounds(),interrupt.get_token(),&spare);
    cancel.join();
    if(interrupted||!spare) throw std::runtime_error("Expected interrupted render and private scratch");
    const auto* storage=spare.get();
    auto resumed=composite_area(doc,doc.bounds(),{},&spare);
    if(spare||resumed.get()!=storage||
       !std::equal(shared->row(0),shared->row(doc.height),resumed->row(0)))
        throw std::runtime_error("Cancelled frame leaked into next preview");
    doc.layers.front().visible=false;
    dirty=create(doc.width,doc.height,0xff123456);
    auto reused=composite_area(doc,doc.bounds(),{},&dirty);
    const auto fresh=composite(doc);
    if(!std::equal(fresh->row(0),fresh->row(doc.height),reused->row(0)))
        throw std::runtime_error("Stale pixels under transparent layer");
    reused=composite_area(doc,{0,0,12,31},{},&reused);
    if(reused->width!=12||reused->height!=31) throw std::runtime_error("Wrong size reused");
    stop.request_stop();
    if(composite(doc,stop.get_token())) throw std::runtime_error("Cancelled composite published");
    if(composite_area(doc,{8,13,2049,1102},stop.get_token()))
        throw std::runtime_error("Cancelled composite patch published");
    std::puts("All masked blend modes matched with cancellation enabled.");
}

static void check_memory_png() {
    Apartment com(COINIT_MULTITHREADED);
    // One BGRA pixel, with the optional profile omitted.
    constexpr BYTE bytes[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,
        31,21,196,137,0,0,0,13,73,68,65,84,24,87,99,112,77,239,252,15,0,4,95,2,53,112,205,148,241,
        0,0,0,0,73,69,78,68,174,66,96,130};
    auto image=load_memory(bytes,sizeof(bytes));
    if(image->count()!=1||image->row(0)[0]!=0xff456789) throw std::runtime_error("Memory PNG mismatch");
    for(UINT size=8;size<sizeof(bytes);++size) {
        try {load_memory(bytes,size);}
        catch(const std::runtime_error&) {continue;}
        throw std::runtime_error("Truncated memory PNG accepted");
    }
    std::puts("Memory PNG decoded, all truncated lengths after signature rejected.");
}

static void measure_thumbnail(const wchar_t* path) {
    Apartment com(COINIT_MULTITHREADED);
    const auto original=load(path);
    for(SIZE target:{SIZE{401,711},SIZE{320,200},SIZE{1024,640}}) {
        std::vector<double> decode,resize,stream,buffered,copy;
        const auto ms=[](auto start){return std::chrono::duration<double,std::milli>(Clock::now()-start).count();};
        for(int i=0;i<=15;++i) {
            auto t=Clock::now();
            auto full=load(path);
            const double d=ms(t);
            t=Clock::now();
            auto expected=resize_export(full,target);
            const double r=ms(t);
            t=Clock::now();
            auto scaled=load_scaled(path,target,ScaleMode::exact);
            const double s=ms(t);
            t=Clock::now();
            double copied=0;
            auto stripes=reduce_scanlines(original->width,original->height,target,[&](int first,int count,Pixel* dest) {
                auto begin=Clock::now();
                std::copy_n(original->row(first),size_t(count)*original->width,dest);
                copied+=ms(begin);
            });
            const double b=ms(t);
            for(const auto& result:{scaled,stripes})
                if(!std::equal(expected->row(0),expected->row(target.cy),result->row(0)))
                    throw std::runtime_error("Preview does not match full decode");
            if(i) {
                decode.push_back(d);resize.push_back(r);stream.push_back(s);
                buffered.push_back(b-copied);copy.push_back(copied);
            }
        }
        const auto median=[](auto& v){std::sort(v.begin(),v.end());return v[v.size()/2];};
        std::printf("%ldx%ld ms: full decode %.3f, resize %.3f, streamed decode+resize %.3f, stripe wall minus copy %.3f, stripe copy %.3f\n",
            target.cx,target.cy,median(decode),median(resize),median(stream),median(buffered),median(copy));
    }
}

static void check_project(const wchar_t* path) {
    Apartment com(COINIT_MULTITHREADED);
    {
        const auto doc=open_document(path);
        const auto expected=allocate(doc.width,doc.height);
        compose_region(doc,*expected,doc.bounds());
        const auto actual=project_composite(path);
        if(expected->width!=actual->width||expected->height!=actual->height||
           !std::equal(expected->row(0),expected->row(0)+expected->count(),actual->row(0)))
            throw std::runtime_error("Project composite RGBA mismatch");
        std::vector<double> timings[2];
        std::stop_source stop;
        for(int i=0;i<=7;++i) for(int j:{i%2,1-i%2}) {
            const auto start=Clock::now();
            auto image=j?composite(doc,stop.get_token()):allocate(doc.width,doc.height);
            if(!j) compose_region(doc,*image,doc.bounds());
            const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(!std::equal(expected->row(0),expected->row(0)+expected->count(),image->row(0)))
                throw std::runtime_error("Parallel composition mismatch");
            if(i) timings[j].push_back(ms);
        }
        for(auto& group:timings) std::sort(group.begin(),group.end());
        std::printf("Composition median serial %.3f ms, parallel %.3f ms\n",timings[0][3],timings[1][3]);
        std::jthread timer([&]{
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            stop.request_stop();
        });
        if(composite(doc,stop.get_token())) throw std::runtime_error("Partial composite returned after cancellation");
        timer.join();
        const auto retry=composite(doc);
        if(!std::equal(expected->row(0),expected->row(0)+expected->count(),retry->row(0)))
            throw std::runtime_error("Cancellation changed the source document");
        std::puts("Parallel composition cancelled and retry matched.");
    }
    for(int delay:{5,15,40}) {
        std::stop_source cancel;
        Clock::time_point requested;
        std::jthread timer([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(delay));
            requested=Clock::now();
            cancel.request_stop();
        });
        bool returned=false;
        try {returned=bool(open_preview(path,{416,180},cancel.get_token()));}
        catch(const std::runtime_error&) {if(!cancel.stop_requested()) throw;}
        const auto done=Clock::now();
        timer.join();
        if(returned||done<requested) throw std::runtime_error("Cancelled preview completed");
        std::printf("Cancel after %d ms, returned in %.3f ms\n",delay,
            std::chrono::duration<double,std::milli>(done-requested).count());
    }
}

static void check_decode(const wchar_t* path) {
    Apartment com(COINIT_MULTITHREADED);
    const auto expected=load(path);
    std::stop_source stop;
    std::vector<double> timings[2];
    for(int i=0;i<=7;++i) for(int j:{i%2,1-i%2}) {
        const auto start=Clock::now();
        const auto result=load(path,nullptr,j?stop.get_token():std::stop_token{});
        const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        if(expected->width!=result->width||expected->height!=result->height||
           !std::equal(expected->row(0),expected->row(0)+expected->count(),result->row(0)))
            throw std::runtime_error("Decode mismatch");
        if(i) timings[j].push_back(ms);
    }
    for(auto& group:timings) std::sort(group.begin(),group.end());
    std::printf("Decode median whole %.3f ms, cancellable %.3f ms\n",timings[0][3],timings[1][3]);
}

static void check_save_cancel(Document& doc,const std::shared_ptr<Image>& mask) {
    namespace fs=std::filesystem;
    const auto dir=fs::temp_directory_path()/(L"fw3-cancel-save-"+std::to_wstring(GetCurrentProcessId()));
    if(!fs::create_directory(dir)) throw std::runtime_error("Cannot create test directory");
    const auto check=[&](const char* file,auto write) {
        const auto path=dir/file;
        std::ofstream(path,std::ios::binary)<<"original";
        std::stop_source source;
        std::jthread timer([&]{Sleep(10);source.request_stop();});
        bool aborted=false;
        try {write(path,source.get_token());}
        catch(const HResultError& error) {
            if(error.result!=E_ABORT||!source.stop_requested()) throw;
            aborted=true;
        }
        timer.join();
        std::string value;
        if(!aborted||fs::file_size(path)!=8||!(std::ifstream(path)>>value)||value!="original")
            throw std::runtime_error("Cancelled write changed destination");
        fs::remove(path);
        if(!fs::is_empty(dir)) throw std::runtime_error("Temporary output survived cancellation");
        std::printf("Cancelled %s preserved destination.\n",file);
    };
    Selection area{{1,2,doc.width-1,doc.height-1}};
    auto layer=doc.current();
    layer.mask=mask;
    const auto& image=*layer.image;
    check("mask.png",[&](auto path,auto stop){save_mask_image(*mask,path,Format::png,true,stop);});
    check("selection.png",[&](auto path,auto stop){
        save(PixelExtraction{image,&area},path,Format::png,true,{},stop);
    });
    check("masked-layer.png",[&](auto path,auto stop){
        save(PixelExtraction{image,&area,&layer},path,Format::png,true,{},stop);
    });
    check("image.jpg",[&](auto path,auto stop){save(image,path,Format::jpeg,true,{},stop);});
    DrawingShow show{doc.width,doc.height,0xff123456};
    show.commands.assign(4,L"gradient:linear:FF123456:FF778899:0,0,4319,7679");
    check("show.fw3show",[&](auto path,auto stop){save_show(path,show,true,stop);});
    fs::remove(dir);
}

static void check_samples(const wchar_t* path) {
    Apartment com(COINIT_MULTITHREADED);
    const auto image=load(path);
    int count=0;
    const LONG w=image->width,h=image->height;
    for(const POINT point:{POINT{0,0},POINT{w-1,0},POINT{0,h-1},POINT{w-1,h-1},
                           POINT{w/2,h/2},POINT{w/3,h/7},POINT{w/7,h/3}})
        for(int radius:{0,1,2,25}) {
            const auto expected=sample(image.get(),point,radius);
            const auto actual=sample_file(path,point,radius,count%2);
            if(expected!=actual) {
                std::fprintf(stderr,"(%ld,%ld) radius %d expected %08X got %08X\n",
                    point.x,point.y,radius,expected,actual);
                throw std::runtime_error("File sample mismatch");
            }
            ++count;
        }
    for(const POINT point:{POINT{w,0},POINT{0,h},POINT{-1,0}}) {
        try {sample_file(path,point,0,0);}
        catch(const std::invalid_argument&) {continue;}
        throw std::runtime_error("Accepted invalid sample point");
    }
    std::printf("%ldx%ld %d file samples matched full decode.\n",w,h,count);
}

static void stress_stripes() {
    constexpr int w=3150,h=2220;
    const auto input=allocate(w,h);
    unsigned seed=419;
    for(size_t i=0;i<input->count();++i) input->row(0)[i]=(seed=seed*1664525u+1013904223u);
    const SIZE target{401,711};
    const auto reference=resize_export(input,target);
    const auto caller=GetCurrentThreadId();
    struct ReadFailure {};
    for(int i=0;i<132;++i) {
        std::stop_source cancel;
        int reads=0,next=0;
        const int mode=i%3,failAt=2+(i/3)%2;
        try {
            auto result=reduce_scanlines(w,h,target,[&](int first,int count,Pixel* dest) {
                if(first!=next||first+count>h||GetCurrentThreadId()!=caller)
                    throw std::runtime_error("Decoder thread or read order changed");
                next+=count;
                if(++reads==failAt) {
                    if(mode==1) throw ReadFailure{};
                    if(mode==2) {cancel.request_stop();return;}
                }
                std::copy_n(input->row(first),size_t(count)*w,dest);
            },cancel.get_token());
            if(mode==1||(mode==2&&(result||reads!=failAt)))
                throw std::runtime_error("Stripe failure or cancellation lost");
            if(!mode&&(!result||next!=h||!std::equal(reference->row(0),reference->row(target.cy),result->row(0))))
                throw std::runtime_error("Stripe stress pixels changed");
        } catch(const ReadFailure&) {
            if(mode!=1||reads!=failAt) throw;
        }
        if(i==11||i==71||i==131) {
            DWORD handles{};
            if(!GetProcessHandleCount(GetCurrentProcess(),&handles)) throw std::runtime_error("Handle count failed");
            std::printf("After %d reductions including cancellation and failure: %lu handles.\n",i+1,handles);
        }
    }
}

// Measure the resampler without WIC, PNG encoding, or process startup.
static void measure_area() {
    auto input=allocate(4320,7680);
    unsigned seed=931;
    for(size_t i=0;i<input->count();++i) input->row(0)[i]=(seed=seed*1664525u+1013904223u);
    const auto cpu=[] {
        FILETIME created,ended,kernel,user;
        if(!GetProcessTimes(GetCurrentProcess(),&created,&ended,&kernel,&user))
            throw std::runtime_error("Process timing failed");
        const auto ticks=[](FILETIME t){return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        return ticks(kernel)+ticks(user);
    };
    for(SIZE target:{SIZE{401,711},SIZE{320,200},SIZE{1024,640},SIZE{2573,4079},SIZE{1080,1920}}) {
        auto expected=resize_export(input,target);
        std::vector<double> times;
        uint64_t ticks=0;
        for(int i=0;i<15;++i) {
            const auto before=cpu();
            const auto start=Clock::now();
            auto actual=resize_export(input,target);
            times.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
            ticks+=cpu()-before;
            if(!std::equal(expected->row(0),expected->row(target.cy),actual->row(0)))
                throw std::runtime_error("Unstable resize");
        }
        std::sort(times.begin(),times.end());
        unsigned hash=2166136261u;
        for(size_t i=0;i<expected->count();++i) hash=(hash^expected->row(0)[i])*16777619u;
        std::printf("%ldx%ld %08x wall %.3f CPU %.3f ms\n",target.cx,target.cy,hash,times[7],ticks/150000.);
    }
}

static void measure_layer_rows() {
    for(int pattern=0;pattern<5;++pattern) {
        auto doc=make_document(4320,7680,0xff334455);
        doc.layers.push_back({L"top",create(doc.width,doc.height,0x80ee3366),doc.bounds()});
        auto& layer=doc.layers.back();
        if(pattern) {
            unsigned seed=432;
            for(size_t i=0;i<layer.image->count();++i) {
                seed=seed*1664525u+1013904223u;
                if(pattern==4) {
                    const auto group=(i/4)%5;
                    doc.layers[0].image->row(0)[i]=group==0?0u:group==1?seed:0xff998877u;
                    layer.image->row(0)[i]=group==2?0u:group==3?0xff669933u:seed;
                    continue;
                }
                if(pattern==3) {
                    doc.layers[0].image->row(0)[i]=0xff000000u|(seed>>8);
                    if((i/doc.width)%2) continue;
                }
                layer.image->row(0)[i]=pattern!=2?(seed&0xffffffu)|0x80000000u:seed;
            }
        }
        LayerPreviewRows cache;
        std::shared_ptr<Image> out[2];
        std::vector<double> times[2];
        for(int i=0;i<=16;++i) {
            layer.opacity=i==16?100:1+(i*37)%99;
            for(int path:{i%2,1-i%2}) {
                const auto start=Clock::now();
                out[path]=composite_area(doc,doc.bounds(),{},&out[path],path?&cache:nullptr);
                const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                if(i) times[path].push_back(ms);
            }
            if(!std::equal(out[0]->row(0),out[0]->row(0)+out[0]->count(),out[1]->row(0)))
                throw std::runtime_error("Large cached preview differs");
        }
        for(auto& values:times) std::sort(values.begin(),values.end());
        std::printf("8K %s uncached %.3f cached %.3f ms\n",pattern==0?"flat":pattern==1?"RGB":pattern==2?"ARGB":pattern==3?"mixed":"coverage",
                    (times[0][7]+times[0][8])/2,(times[1][7]+times[1][8])/2);
    }
}

// Isolate the two synchronous pixel operations used by Window::paint_stroke_point.
// No input queue, texture uploads or presentation are included in these timings.
static void measure_stroke_stages(bool shortMoves=false,bool fresh=false,bool direct=false,bool startup=false) {
    auto doc=make_document(4320,7680,0xff334455);
    doc.layers.push_back({L"paint",allocate(doc.width,doc.height),doc.bounds()});
    doc.active=1;
    auto& paint=*doc.current().image;
    for(int x=0;x<doc.width;++x)
        paint.row(0)[x]=(unsigned(128+112*x/(doc.width-1))<<24)|(0x306090u+unsigned(x*160/(doc.width-1))*65536u);
    for(int y=1;y<doc.height;++y) std::copy_n(paint.row(0),doc.width,paint.row(y));
    auto merged=composite(doc);
    auto mask=select_region(doc.bounds(),{},parse_selection(L"select-ellipse:replace:287,598,3745,6483"),nullptr);
    if(!mask||mask->edges.empty()) throw std::runtime_error("Missing benchmark selection");
    Operation op;
    op.kind=Kind::stroke;
    op.brush=130;
    op.hardness=30;
    op.strength=70;
    op.color=0xff19a38b;
    op.smoothStroke=true;
    if(shortMoves) {
        mask.reset();
        for(int i=0;i<=1010;++i) {
            const int step=i%220;
            op.points.push_back({int(220+(step<110?step:219-step)*35.5),(fresh?180+i*7:3840)+(i%2?27:-27)});
        }
    } else if(startup) {
        for(int i=0;i<=32;++i) op.points.push_back({i%2?4280:40,3520+i*18});
    } else for(int i=0;i<=310;++i) op.points.push_back({i%2?4280:40,1050+i*18});
    if(direct) op.diameters.assign(op.points.size(),uint16_t(op.brush));
    const auto cycles=[] {
        ULONG64 count{};
        if(!QueryThreadCycleTime(GetCurrentThread(),&count)) throw std::runtime_error("Thread cycles");
        return count;
    };
    std::vector<double> times[3];
    std::vector<ULONG64> work;
    int empty=0;
    std::vector<double> phases[4];
    for(int run=0;run<(startup?24:4);++run) {
        Patch patch(op.brush);
        StrokeCoverage coverage;
        for(size_t i=1;i<op.points.size();++i) {
            const auto before=cycles();
            const auto start=Clock::now();
            const auto area=draw_segment(doc,op,op.points[i-1],op.points[i],mask.get(),&patch,
                                         {.coverage=&coverage,.sampleIndex=i});
            const auto drawn=Clock::now();
            const auto used=cycles()-before;
            if(!IsRectEmpty(&area)) compose_region(doc,*merged,area);
            else if(!shortMoves) throw std::runtime_error("Unexpected empty benchmark stroke");
            else if(i>10) ++empty;
            const auto done=Clock::now();
            if(startup)
                phases[i<=2?0:i<=4?1:i<=16?2:3].push_back(std::chrono::duration<double,std::milli>(drawn-start).count());
            if(startup||i>10) {
                work.push_back(used);
                times[0].push_back(std::chrono::duration<double,std::milli>(drawn-start).count());
                times[1].push_back(std::chrono::duration<double,std::milli>(done-drawn).count());
                times[2].push_back(std::chrono::duration<double,std::milli>(done-start).count());
            }
        }
        const auto check=composite(doc);
        if(!std::equal(check->row(0),check->row(0)+check->count(),merged->row(0)))
            throw std::runtime_error("Live stroke composite mismatch");
        compose_region(doc,*merged,patch.swap(paint));
    }
    if(startup) {
        const char* names[]{"first","second","third-eighth","ninth-sixteenth"};
        for(int i=0;i<4;++i) {
            auto& t=phases[i];
            std::sort(t.begin(),t.end());
            const auto n=t.size();
            std::printf("%s %zu samples median %.4f p95 %.4f max %.4f ms\n",names[i],n,
                        (t[n/2-1]+t[n/2])/2,t[(n*95+99)/100-1],t.back());
        }
    }
    const auto slow=std::max_element(times[0].begin(),times[0].end())-times[0].begin();
    const auto worstWork=work[slow];
    std::sort(work.begin(),work.end());
    std::printf("Draw cycles median %llu p95 %llu p99 %llu at slowest %llu empty %d\n",
                work[work.size()/2],work[work.size()*95/100-1],work[work.size()*99/100-1],worstWork,empty);
    const char* labels[]{"draw","compose","combined"};
    for(int j=0;j<3;++j) {
        auto& t=times[j];
        std::sort(t.begin(),t.end());
        const auto n=t.size();
        std::printf("%s %zu samples median %.4f p95 %.4f p99 %.4f max %.4f ms\n",
            labels[j],n,(t[n/2-1]+t[n/2])/2,t[n*95/100-1],t[n*99/100-1],t.back());
    }
}

int wmain(int argc,wchar_t** argv) try {
    if(argc==2&&std::wstring_view(argv[1])==L"--stamp-start") {measure_stroke_stages(false,false,false,true);return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--fresh-direct") {measure_stroke_stages(true,true,true);return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--fresh-stages") {measure_stroke_stages(true,true);return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--short-stages") {measure_stroke_stages(true);return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--stroke-stages") {measure_stroke_stages();return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--layer-bench") {measure_layer_rows();return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--area-bench") {measure_area();return 0;}
    if(argc==2&&std::wstring_view(argv[1])==L"--stripe-stress") {stress_stripes();return 0;}
    if(argc==4&&std::wstring_view(argv[1])==L"--batch-preview") {
        Apartment com(COINIT_MULTITHREADED);
        std::stop_source stop;
        const auto start=Clock::now();
        const auto result=batch_recipe(argv[2],BatchOutput{},{},true,stop.get_token());
        const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::ofstream output(std::filesystem::path(argv[3]),std::ios::binary);
        output<<result.completed<<' '<<result.failed<<'\n';
        for(const auto& image:result.previews) {
            output<<image->width<<' '<<image->height<<'\n';
            output.write(reinterpret_cast<const char*>(image->row(0)),image->count()*sizeof(Pixel));
        }
        output.close();
        if(!output) throw std::runtime_error("Preview test dump failed");
        std::printf("%.3f %u %u\n",ms,result.completed,result.failed);
        return 0;
    }
    if(argc==3&&std::wstring_view(argv[1])==L"--visibility") {
        Apartment com(COINIT_MULTITHREADED);
        auto doc=open_document(argv[2]);
        const auto start=Clock::now();
        const auto r=visibility_bounds(doc);
        std::printf("Layer %zu, bounds %ld,%ld to %ld,%ld in %.3f ms\n",doc.active+1,
            r.left,r.top,r.right,r.bottom,std::chrono::duration<double,std::milli>(Clock::now()-start).count());
        const auto& layer=doc.current();
        if(layer.mask&&layer.maskEnabled&&layer.maskDensity==100&&doc.active==1&&doc.layers[0].image) {
            std::vector<double> times[2];
            for(int i=0;i<=7;++i) for(int j:{i%2,1-i%2}) {
                const auto begin=Clock::now();
                RECT result{};
                if(j) result=visibility_bounds(doc);
                else for(int y=layer.content.top;y<layer.content.bottom;++y) {
                    const auto row=layer.mask->row(y);
                    int left=layer.content.left,right=layer.content.right;
                    while(left<right&&!(row[left]>>24)) ++left;
                    if(left==right) continue;
                    while(right>left&&!(row[right-1]>>24)) --right;
                    if(IsRectEmpty(&result)) result={left,y,right,y+1};
                    result.left=std::min(result.left,LONG(left));
                    result.right=std::max(result.right,LONG(right));
                    result.bottom=y+1;
                }
                const auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
                if(!EqualRect(&result,&r)) throw std::runtime_error("Visibility bounds mismatch");
                if(i) times[j].push_back(elapsed);
            }
            for(auto& group:times) std::sort(group.begin(),group.end());
            std::printf("Resident scalar %.3f ms, optimized %.3f ms\n",times[0][3],times[1][3]);
        }
        return 0;
    }
    if(argc==3&&std::wstring_view(argv[1])==L"--pick-bench") {
        Apartment com(COINIT_MULTITHREADED);
        const auto info=inspect_project(argv[2]);
        const POINT point{info.width/2,info.height/2};
        std::vector<double> times[2];
        for(int i=0;i<=7;++i) {
            size_t hits[2]{};
            for(int j:{i%2,1-i%2}) {
                const auto start=Clock::now();
                if(j) hits[j]=pick_object_file(argv[2],point,0);
                else {
                    const auto doc=open_document(argv[2]);
                    const auto hit=pick_object_layer(doc,point,0);
                    hits[j]=hit==doc.layers.size()?0:hit+1;
                }
                const auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                if(i) times[j].push_back(elapsed);
            }
            if(hits[0]!=hits[1]) throw std::runtime_error("Benchmark pick mismatch");
        }
        for(auto& group:times) std::sort(group.begin(),group.end());
        std::printf("Median full %.2f ms, row query %.2f ms\n",times[0][3],times[1][3]);
        return 0;
    }
    if(argc>=3&&std::wstring_view(argv[1])==L"--picks") {
        Apartment com(COINIT_MULTITHREADED);
        for(int i=2;i<argc;++i) {
            const auto doc=open_document(argv[i]);
            int count=0;
            for(int y=0;y<=8;++y) for(int x=0;x<=8;++x) for(int radius:{0,1,5,25}) {
                const POINT point{x*(doc.width-1)/8,y*(doc.height-1)/8};
                const auto hit=pick_object_layer(doc,point,radius);
                const auto expected=hit==doc.layers.size()?0:hit+1;
                if(pick_object_file(argv[i],point,radius)!=expected)
                    throw std::runtime_error("Object pick mismatch");
                ++count;
            }
            std::printf("%dx%d %d object picks matched full decode.\n",doc.width,doc.height,count);
        }
        return 0;
    }
    if(argc>=3&&std::wstring_view(argv[1])==L"--samples") {
        for(int i=2;i<argc;++i) check_samples(argv[i]);
        return 0;
    }
    if(argc==3&&std::wstring_view(argv[1])==L"--decode") {check_decode(argv[2]);return 0;}
    if(argc==3&&std::wstring_view(argv[1])==L"--project") {check_project(argv[2]);return 0;}
    if(argc==2) {measure_thumbnail(argv[1]);return 0;}
    check_memory_png();
    check_components();
    check_soft_over();
    check_faint_edge();
    check_coverage_spans();
    check_brush_blocks();
    check_half();
    check_boxes();
    check_fractional();
    check_scanlines();
    check_backdrop();
    check_composition();
    check_display_source();
    check_visibility();
    auto doc=make_document(4320,7680,0xff436297);
    const auto image=doc.current().image;
    auto mask=create(doc.width,doc.height,0x80ffffff);
    for(size_t i=1;i<image->count();i+=2) {
        image->row(0)[i]=0x73528327;
        mask->row(0)[i]=0x34ffffff;
    }
    {
        Apartment com(COINIT_MULTITHREADED);
        check_save_cancel(doc,mask);
        for(int width:{4320,3611}) {
            std::stop_source stop;
            Clock::time_point requested;
            std::jthread cancel([&]{
                Sleep(12);
                requested=Clock::now();
                stop.request_stop();
            });
            const auto result=jpeg_preview(image,{width,7680,92,Format::jpeg},{416,180},stop.get_token());
            const auto returned=Clock::now();
            cancel.join();
            if(returned<requested||result.image||result.bytes)
                throw std::runtime_error("Cancelled JPEG preview published");
            std::printf("JPEG preview width %d cancelled in %.3f ms.\n",width,
                std::chrono::duration<double,std::milli>(returned-requested).count());
        }
    }
    double worst=0;
    unsigned count=0;
    for(auto command:{L"resize:3611x6501:quality",L"rotate:-17.1:clip:quality"}) {
        const auto op=parse_operation(command);
        for(bool masked:{false,true}) {
            doc.current().mask=masked?mask:nullptr;
            for(int delay:{5,10,20}) {
                std::stop_source stop;
                Clock::time_point requested;
                std::jthread cancel([&]{
                    Sleep(delay);
                    requested=Clock::now();
                    stop.request_stop();
                });
                const bool changed=transform_document(doc,op,nullptr,nullptr,stop.get_token());
                const auto returned=Clock::now();
                cancel.join();
                if(changed||returned<requested||doc.width!=4320||doc.height!=7680||
                    doc.current().image!=image||doc.current().mask!=(masked?mask:nullptr))
                    throw std::runtime_error("Partial transform published or cancellation missed");
                worst=std::max(worst,std::chrono::duration<double,std::milli>(returned-requested).count());
                ++count;
            }
        }
    }
    for(size_t i=0;i<image->count();++i)
        if(image->row(0)[i]!=(i%2?0x73528327u:0xff436297u)||
           mask->row(0)[i]!=(i%2?0x34ffffffu:0x80ffffffu))
            throw std::runtime_error("Source pixels changed");
    std::printf("%u cancellations, worst request-to-return %.3f ms, original image and mask intact.\n",count,worst);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
